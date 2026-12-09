#include "app/shell/CommandPalette.h"

#include "app/Theme.h"

#include <QApplication>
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

    enum Roles {
        CategoryRole = Qt::UserRole + 1,
        ShortcutRole,
        EnabledRole,
    };

    class PaletteDelegate : public QStyledItemDelegate {
    public:
        using QStyledItemDelegate::QStyledItemDelegate;

        QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
        {
            return QSize(0, kRowHeight);
        }

        void paint(QPainter *p, const QStyleOptionViewItem &option,
            const QModelIndex &index) const override
        {
            const ThemeColors &c = Theme::colors();
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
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
    m_edit->setPlaceholderText(tr("Type a command, tool, panel or page..."));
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

    setFixedWidth(kPaletteWidth);
    connect(m_edit, &QLineEdit::textChanged, this, &CommandPalette::refresh);
    connect(m_list, &QListView::clicked, this, [this]() { activateCurrent(); });
}

void CommandPalette::setEntries(const QVector<PaletteEntry> &entries, const QStringList &recentKeys)
{
    m_entries = entries;
    m_recent = recentKeys;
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
        keys << m_entries.at(m.index).key;
    return keys;
}

void CommandPalette::refresh()
{
    m_matches = rankPaletteEntries(m_entries, m_edit->text(), m_recent);
    m_model->clear();
    for (const PaletteMatch &m : m_matches) {
        const PaletteEntry &e = m_entries.at(m.index);
        auto *item = new QStandardItem(e.title);
        item->setData(e.category, CategoryRole);
        item->setData(e.shortcut, ShortcutRole);
        item->setData(e.enabled, EnabledRole);
        if (!e.icon.isNull())
            item->setData(e.icon, Qt::DecorationRole);
        m_model->appendRow(item);
    }
    const int rows = std::min<int>(m_matches.size(), kMaxRows);
    m_list->setFixedHeight(std::max(rows, 1) * kRowHeight + 8);
    if (m_model->rowCount() > 0)
        m_list->setCurrentIndex(m_model->index(0, 0));
    layout()->activate();
    setFixedHeight(kSearchHeight + m_list->height() + 2);
    setMask(QRegion());
    QPainterPath path;
    path.addRoundedRect(QRectF(rect()), 9, 9);
    setMask(QRegion(path.toFillPolygon().toPolygon()));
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
    if (rows == 0)
        return;
    int row = m_list->currentIndex().isValid() ? m_list->currentIndex().row() : -1;
    row = std::clamp(row + delta, 0, rows - 1);
    m_list->setCurrentIndex(m_model->index(row, 0));
    m_list->scrollTo(m_list->currentIndex());
}

void CommandPalette::activateCurrent()
{
    const QModelIndex idx = m_list->currentIndex();
    if (!idx.isValid() || idx.row() >= m_matches.size())
        return;
    const PaletteEntry entry = m_entries.at(m_matches.at(idx.row()).index);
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
