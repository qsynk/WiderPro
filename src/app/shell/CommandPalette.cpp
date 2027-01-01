#include "app/shell/CommandPalette.h"

#include "app/Preferences.h"
#include "app/Theme.h"
#include "app/prefs/SettingsCatalog.h"

#include <QApplication>
#include <QCoreApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QPainter>
#include <QPainterPath>
#include <QRegion>
#include <QScreen>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

namespace {

    bool isWordStart(const QString &text, int pos)
    {
        if (pos <= 0)
            return true;
        const QChar prev = text.at(pos - 1);
        return !prev.isLetterOrNumber();
    }

    constexpr int kRowHeight = 34;
    constexpr int kMaxRows = 9;
    constexpr int kSearchHeight = 46;
    constexpr int kPaletteWidth = 580;
    constexpr int kHeaderHeight = 22;
    constexpr int kHintHeight = 24;

    enum Roles {
        CategoryRole = Qt::UserRole + 1,
        ShortcutRole,
        EnabledRole,
        CheckedRole,
        HeaderRole,
    };

    const QString kUsesKey = QStringLiteral("shell/useCounts");

    QString groupName(PaletteEntry::Kind kind)
    {
        const char *const names[] = { QT_TRANSLATE_NOOP("wp::CommandPalette", "Commands"),
            QT_TRANSLATE_NOOP("wp::CommandPalette", "Tools"), QT_TRANSLATE_NOOP("wp::CommandPalette", "Panels"),
            QT_TRANSLATE_NOOP("wp::CommandPalette", "Pages"), QT_TRANSLATE_NOOP("wp::CommandPalette", "Settings"),
            QT_TRANSLATE_NOOP("wp::CommandPalette", "Brushes"), QT_TRANSLATE_NOOP("wp::CommandPalette", "Layers"),
            QT_TRANSLATE_NOOP("wp::CommandPalette", "Recent files") };
        return QCoreApplication::translate("wp::CommandPalette", names[int(kind)]);
    }

    class PaletteDelegate : public QStyledItemDelegate {
    public:
        using QStyledItemDelegate::QStyledItemDelegate;

        QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &index) const override
        {
            return QSize(0, index.data(HeaderRole).toBool() ? kHeaderHeight : kRowHeight);
        }

        void paint(QPainter *p, const QStyleOptionViewItem &option,
            const QModelIndex &index) const override
        {
            const ThemeColors &c = Theme::colors();
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            if (index.data(HeaderRole).toBool()) {
                QFont bold = option.font;
                bold.setBold(true);
                bold.setPointSizeF(bold.pointSizeF() * 0.85);
                p->setFont(bold);
                p->setPen(c.textDim);
                p->drawText(option.rect.adjusted(16, 0, 0, -2), Qt::AlignLeft | Qt::AlignBottom,
                    index.data(Qt::DisplayRole).toString());
                p->restore();
                return;
            }
            const bool selected = option.state & QStyle::State_Selected;
            const bool enabled = index.data(EnabledRole).toBool();
            const QRect r = option.rect.adjusted(6, 1, -6, -1);
            if (selected) {
                p->setPen(Qt::NoPen);
                p->setBrush(c.accent);
                p->drawRoundedRect(r, 6, 6);
            } else if (option.state & QStyle::State_MouseOver) {
                p->setPen(Qt::NoPen);
                p->setBrush(c.panelAlt);
                p->drawRoundedRect(r, 6, 6);
            }
            const QColor main = selected ? c.accentText : (enabled ? c.text : c.textDim);
            const QColor dim = selected ? c.accentText : c.textDim;
            int x = r.left() + 10;
            const QIcon ic = qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
            if (!ic.isNull()) {
                ic.paint(p, QRect(x, r.center().y() - 9, 18, 18), Qt::AlignCenter,
                    enabled ? QIcon::Normal : QIcon::Disabled, QIcon::Off);
            }
            x += 28;

            // Shortcut pill on the right.
            int right = r.right() - 10;
            const QString shortcut = index.data(ShortcutRole).toString();
            QFont small = option.font;
            small.setPointSizeF(small.pointSizeF() * 0.92);
            if (!shortcut.isEmpty()) {
                p->setFont(small);
                const int w = QFontMetrics(small).horizontalAdvance(shortcut) + 14;
                const QRect pill(right - w, r.center().y() - 10, w, 20);
                p->setPen(Qt::NoPen);
                QColor bg = selected ? c.accentText : c.border;
                bg.setAlpha(selected ? 50 : 255);
                p->setBrush(bg);
                p->drawRoundedRect(pill, 5, 5);
                p->setPen(selected ? c.accentText : c.textDim);
                p->drawText(pill, Qt::AlignCenter, shortcut);
                right -= w + 10;
            }
            // A switch for settings that can be turned right here.
            const int checked = index.data(CheckedRole).toInt();
            if (checked >= 0) {
                const QRectF track(right - 30, r.center().y() - 8, 30, 16);
                p->setPen(QPen(selected ? c.accentText : c.textDim, 1));
                p->setBrush(checked ? QBrush(selected ? c.accentText : c.accent) : QBrush(Qt::NoBrush));
                p->drawRoundedRect(track, 8, 8);
                p->setPen(Qt::NoPen);
                p->setBrush(checked ? (selected ? c.accent : c.accentText) : (selected ? c.accentText : c.textDim));
                p->drawEllipse(QPointF(checked ? track.right() - 8 : track.left() + 8, track.center().y()), 5, 5);
                right -= 40;
            }
            // Category, dim.
            const QString category = index.data(CategoryRole).toString();
            p->setFont(small);
            const int catW = QFontMetrics(small).horizontalAdvance(category);
            p->setPen(dim);
            if (!category.isEmpty()) {
                p->setOpacity(selected ? 0.85 : 1.0);
                p->drawText(QRect(right - catW, r.top(), catW, r.height()),
                    Qt::AlignRight | Qt::AlignVCenter, category);
                p->setOpacity(1.0);
                right -= catW + 12;
            }
            // Title.
            p->setFont(option.font);
            p->setPen(main);
            const QString title = QFontMetrics(option.font)
                                      .elidedText(index.data(Qt::DisplayRole).toString(),
                                          Qt::ElideRight, std::max(20, right - x));
            p->drawText(QRect(x, r.top(), right - x, r.height()),
                Qt::AlignLeft | Qt::AlignVCenter, title);
            p->restore();
        }
    };

} // namespace

double paletteFuzzyScore(const QString &query, const QString &text)
{
    if (query.isEmpty())
        return 0;
    const QString q = query.toLower();
    const QString t = text.toLower();
    const int pos = t.indexOf(q);
    if (pos >= 0) {
        double score = 200 + 10.0 * q.size() - 0.5 * pos;
        if (pos == 0)
            score += 60;
        else if (isWordStart(t, pos))
            score += 40;
        if (q.size() == t.size())
            score += 100;
        return score;
    }
    double score = 0;
    int ti = 0;
    int prev = -2;
    for (const QChar ch : q) {
        if (ch.isSpace())
            continue;
        const int idx = t.indexOf(ch, ti);
        if (idx < 0)
            return -1;
        score += 2;
        if (idx == prev + 1)
            score += 8;
        if (isWordStart(t, idx))
            score += 10;
        if (prev >= 0)
            score -= 0.3 * (idx - prev - 1);
        prev = idx;
        ti = idx + 1;
    }
    return std::max(score, 0.5);
}

bool paletteFilter(const QString &query, PaletteEntry::Kind *kind, QString *rest)
{
    if (query.size() < 2 || query.at(1) != QLatin1Char(' '))
        return false;
    switch (query.at(0).toLower().toLatin1()) {
    case 'c': *kind = PaletteEntry::Kind::Action; break;
    case 't': *kind = PaletteEntry::Kind::Tool; break;
    case 'p': *kind = PaletteEntry::Kind::Panel; break;
    case 's': *kind = PaletteEntry::Kind::Setting; break;
    case 'b': *kind = PaletteEntry::Kind::Brush; break;
    case 'l': *kind = PaletteEntry::Kind::Layer; break;
    case 'f': *kind = PaletteEntry::Kind::File; break;
    default: return false;
    }
    *rest = query.mid(2);
    return true;
}

QStringList pushRecentKey(const QStringList &recent, const QString &key, int maxCount)
{
    QStringList list = recent;
    list.removeAll(key);
    list.prepend(key);
    while (list.size() > maxCount)
        list.removeLast();
    return list;
}

QVector<PaletteMatch> rankPaletteEntries(const QVector<PaletteEntry> &entries,
    const QString &query, const QStringList &recentKeys, int limit)
{
    QVector<PaletteMatch> out;
    const QStringList words = query.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);

    if (words.isEmpty()) {
        QVector<bool> used(entries.size(), false);
        for (const QString &key : recentKeys)
            for (int i = 0; i < entries.size(); ++i)
                if (!used[i] && entries.at(i).key == key) {
                    used[i] = true;
                    out.push_back({ i, 1000.0 - out.size() });
                    break;
                }
        QVector<int> rest;
        for (int i = 0; i < entries.size(); ++i)
            if (!used[i])
                rest.push_back(i);
        std::stable_sort(rest.begin(), rest.end(), [&](int a, int b) {
            const PaletteEntry &ea = entries.at(a);
            const PaletteEntry &eb = entries.at(b);
            if (ea.enabled != eb.enabled)
                return ea.enabled;
            if (ea.category != eb.category)
                return ea.category.compare(eb.category, Qt::CaseInsensitive) < 0;
            return ea.title.compare(eb.title, Qt::CaseInsensitive) < 0;
        });
        for (int i : rest)
            out.push_back({ i, 0.0 });
        if (limit > 0 && out.size() > limit)
            out.resize(limit);
        return out;
    }

    for (int i = 0; i < entries.size(); ++i) {
        const PaletteEntry &e = entries.at(i);
        const QString withCategory = e.category + QLatin1Char(' ') + e.title;
        double total = 0;
        bool ok = true;
        for (const QString &w : words) {
            double best = paletteFuzzyScore(w, e.title);
            best = std::max(best, 0.9 * paletteFuzzyScore(w, withCategory));
            if (!e.shortcut.isEmpty())
                best = std::max(best, 0.6 * paletteFuzzyScore(w, e.shortcut));
            if (best < 0) {
                ok = false;
                break;
            }
            total += best;
        }
        if (!ok)
            continue;
        const int recentIndex = int(recentKeys.indexOf(e.key));
        if (recentIndex >= 0)
            total += std::max(5.0, 30.0 - 2.0 * recentIndex);
        total += std::min(e.uses, 10) * 2.0;
        if (!e.enabled)
            total -= 15;
        out.push_back({ i, total });
    }
    std::stable_sort(out.begin(), out.end(), [&](const PaletteMatch &a, const PaletteMatch &b) {
        if (a.score != b.score)
            return a.score > b.score;
        return entries.at(a.index).title.compare(entries.at(b.index).title, Qt::CaseInsensitive)
            < 0;
    });
    if (limit > 0 && out.size() > limit)
        out.resize(limit);
    return out;
}

// ---------------------------------------------------------------------------

CommandPalette::CommandPalette(QWidget *parent)
    : QFrame(parent, Qt::Popup | Qt::FramelessWindowHint)
    , m_edit(new QLineEdit(this))
    , m_list(new QListView(this))
    , m_model(new QStandardItemModel(this))
{
    setObjectName(QStringLiteral("commandPalette"));
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(1, 1, 1, 1);
    v->setSpacing(0);

    m_edit->setObjectName(QStringLiteral("paletteEdit"));
    m_edit->setPlaceholderText(tr("Search commands, tools, settings, brushes, layers, files..."));
    m_edit->setFixedHeight(kSearchHeight);
    m_edit->setClearButtonEnabled(false);
    m_edit->installEventFilter(this);
    QFont f = m_edit->font();
    f.setPointSizeF(f.pointSizeF() * 1.2);
    m_edit->setFont(f);
    v->addWidget(m_edit);

    m_list->setObjectName(QStringLiteral("paletteList"));
    m_list->setModel(m_model);
    m_list->setItemDelegate(new PaletteDelegate(m_list));
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setMouseTracking(true);
    m_list->setFocusPolicy(Qt::NoFocus);
    m_list->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_list->viewport()->setAutoFillBackground(false);
    v->addWidget(m_list);

    m_hint = new QLabel(tr("Narrow with a letter and a space:  c commands · t tools · p panels · "
                           "s settings · b brushes · l layers · f files"),
        this);
    m_hint->setObjectName(QStringLiteral("paletteHint"));
    m_hint->setProperty("dim", true);
    m_hint->setAlignment(Qt::AlignCenter);
    m_hint->setFixedHeight(kHintHeight);
    QFont hintFont = m_hint->font();
    hintFont.setPointSizeF(hintFont.pointSizeF() * 0.85);
    m_hint->setFont(hintFont);
    v->addWidget(m_hint);

    setFixedWidth(kPaletteWidth);
    connect(m_edit, &QLineEdit::textChanged, this, &CommandPalette::refresh);
    connect(m_list, &QListView::clicked, this, [this]() { activateCurrent(); });
}

void CommandPalette::setEntries(const QVector<PaletteEntry> &entries, const QStringList &recentKeys)
{
    m_entries = entries;
    m_recent = recentKeys;
    const QVariantMap uses = Preferences::instance()->value(kUsesKey).toMap();
    for (PaletteEntry &e : m_entries)
        e.uses = uses.value(e.key).toInt();
    refresh();
}

QString CommandPalette::query() const
{
    return m_edit->text();
}

void CommandPalette::setQuery(const QString &query)
{
    m_edit->setText(query);
}

QStringList CommandPalette::listedKeys() const
{
    QStringList keys;
    for (const PaletteMatch &m : m_matches)
        if (m.index >= 0)
            keys << m_entries.at(m.index).key;
    return keys;
}

void CommandPalette::refresh()
{
    QString query = m_edit->text();
    PaletteEntry::Kind wanted = PaletteEntry::Kind::Action;
    const bool filtered = paletteFilter(query, &wanted, &query);
    const bool browsing = !filtered && query.trimmed().isEmpty();

    // What takes part: the chosen kind (panels with pages), or everything; with
    // nothing typed, brushes, layers and the like wait unless used lately.
    QVector<PaletteEntry> pool;
    QVector<int> from;
    for (int i = 0; i < m_entries.size(); ++i) {
        const PaletteEntry &e = m_entries.at(i);
        if (filtered && e.kind != wanted
            && !(wanted == PaletteEntry::Kind::Panel && e.kind == PaletteEntry::Kind::Page))
            continue;
        if (browsing && e.kind > PaletteEntry::Kind::Page && !m_recent.contains(e.key))
            continue;
        pool << e;
        from << i;
    }
    QVector<PaletteMatch> ranked = rankPaletteEntries(pool, query, m_recent, 80);
    for (PaletteMatch &m : ranked)
        m.index = from.at(m.index);

    // Grouped: the group of the best match first. With nothing typed, the
    // recent ones and then the rest.
    m_matches.clear();
    QStringList titles;
    if (browsing) {
        const int recent = int(std::count_if(ranked.begin(), ranked.end(),
            [this](const PaletteMatch &m) { return m_recent.contains(m_entries.at(m.index).key); }));
        for (int i = 0; i < ranked.size(); ++i) {
            if (recent > 0 && (i == 0 || i == recent)) {
                m_matches << PaletteMatch();
                titles << (i == 0 ? tr("Recent") : tr("All"));
            }
            m_matches << ranked.at(i);
            titles << QString();
        }
    } else {
        QVector<PaletteEntry::Kind> order;
        for (const PaletteMatch &m : std::as_const(ranked))
            if (!order.contains(m_entries.at(m.index).kind))
                order << m_entries.at(m.index).kind;
        for (PaletteEntry::Kind kind : std::as_const(order)) {
            m_matches << PaletteMatch();
            titles << groupName(kind);
            // Without a filter letter every group gets its turn.
            int room = filtered || order.size() == 1 ? int(ranked.size()) : 5;
            for (const PaletteMatch &m : std::as_const(ranked))
                if (m_entries.at(m.index).kind == kind && room-- > 0) {
                    m_matches << m;
                    titles << QString();
                }
        }
    }

    m_model->clear();
    for (int row = 0; row < m_matches.size(); ++row) {
        const int index = m_matches.at(row).index;
        auto *item = new QStandardItem;
        if (index < 0) {
            item->setText(titles.at(row));
            item->setData(true, HeaderRole);
            item->setSelectable(false);
        } else {
            const PaletteEntry &e = m_entries.at(index);
            item->setText(e.title);
            item->setData(e.category, CategoryRole);
            item->setData(e.shortcut, ShortcutRole);
            item->setData(e.enabled, EnabledRole);
            item->setData(e.checked, CheckedRole);
            if (!e.icon.isNull())
                item->setData(e.icon, Qt::DecorationRole);
        }
        m_model->appendRow(item);
    }
    int height = 0;
    for (int row = 0; row < m_matches.size() && height < kMaxRows * kRowHeight; ++row)
        height += m_matches.at(row).index < 0 ? kHeaderHeight : kRowHeight;
    m_list->setFixedHeight(std::clamp(height, kRowHeight, kMaxRows * kRowHeight) + 8);
    for (int row = 0; row < m_matches.size(); ++row)
        if (m_matches.at(row).index >= 0) {
            m_list->setCurrentIndex(m_model->index(row, 0));
            break;
        }
    m_list->scrollToTop();
    setFixedHeight(kSearchHeight + m_list->height() + kHintHeight + 2);
    layout()->activate();
    setMask(QRegion());
    QPainterPath path;
    path.addRoundedRect(QRectF(rect()), 9, 9);
    setMask(QRegion(path.toFillPolygon().toPolygon()));
}

int CommandPalette::entryAt(int row) const
{
    return row >= 0 && row < m_matches.size() ? m_matches.at(row).index : -1;
}

void CommandPalette::toggleSetting(int entry)
{
    PaletteEntry &e = m_entries[entry];
    const QString id = e.key.section(QLatin1Char(':'), 1);
    for (const Setting &s : settingsCatalog())
        if (s.id == id && s.set) {
            s.set(!s.get().toBool());
            e.checked = s.get().toBool() ? 1 : 0;
        }
    for (int row = 0; row < m_matches.size(); ++row)
        if (entryAt(row) == entry)
            m_model->item(row)->setData(e.checked, CheckedRole);
    update();
}

void CommandPalette::popup(QWidget *anchor)
{
    m_edit->clear();
    refresh();
    QPoint top(0, 0);
    int width = QApplication::primaryScreen() ? QApplication::primaryScreen()->size().width() : 1200;
    if (anchor) {
        top = anchor->mapToGlobal(QPoint(0, 0));
        width = anchor->width();
    }
    move(top.x() + (width - kPaletteWidth) / 2, top.y() + 56);
    show();
    raise();
    m_edit->setFocus(Qt::PopupFocusReason);
}

void CommandPalette::moveSelection(int delta)
{
    const int rows = m_model->rowCount();
    int row = m_list->currentIndex().isValid() ? m_list->currentIndex().row() : -1;
    const int step = delta > 0 ? 1 : -1;
    for (int left = std::abs(delta); left > 0; --left) {
        int next = row + step;
        while (next >= 0 && next < rows && entryAt(next) < 0)
            next += step;
        if (next < 0 || next >= rows)
            break;
        row = next;
    }
    if (entryAt(row) < 0)
        return;
    m_list->setCurrentIndex(m_model->index(row, 0));
    m_list->scrollTo(m_list->currentIndex());
    // Keep the group title above the first row in view.
    if (row == 1 && entryAt(0) < 0)
        m_list->scrollToTop();
}

void CommandPalette::activateCurrent()
{
    const QModelIndex idx = m_list->currentIndex();
    const int at = idx.isValid() ? entryAt(idx.row()) : -1;
    if (at < 0)
        return;
    const PaletteEntry entry = m_entries.at(at);
    QVariantMap uses = Preferences::instance()->value(kUsesKey).toMap();
    uses.insert(entry.key, uses.value(entry.key).toInt() + 1);
    Preferences::instance()->setValue(kUsesKey, uses);
    if (entry.checked >= 0) {
        toggleSetting(at); // Stays open: there may be more to switch
        return;
    }
    close();
    emit entryActivated(entry);
}

bool CommandPalette::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_edit && event->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(event);
        switch (ke->key()) {
        case Qt::Key_Down:
            moveSelection(1);
            return true;
        case Qt::Key_Up:
            moveSelection(-1);
            return true;
        case Qt::Key_PageDown:
            moveSelection(kMaxRows - 1);
            return true;
        case Qt::Key_PageUp:
            moveSelection(-(kMaxRows - 1));
            return true;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            activateCurrent();
            return true;
        case Qt::Key_Escape:
            close();
            return true;
        default:
            break;
        }
    }
    return QFrame::eventFilter(watched, event);
}

void CommandPalette::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const ThemeColors &c = Theme::colors();
    p.fillRect(rect(), c.border);
    p.fillRect(rect().adjusted(1, 1, -1, -1), c.panel);
    // Divider under the search field.
    p.setPen(c.border);
    p.drawLine(1, kSearchHeight + 1, width() - 2, kSearchHeight + 1);
}

} // namespace wp
