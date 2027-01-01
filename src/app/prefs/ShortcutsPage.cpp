#include "app/prefs/ShortcutsPage.h"

#include "app/ActionManager.h"
#include "app/ShortcutPresets.h"
#include "app/Theme.h"
#include "app/prefs/KeyboardView.h"
#include "app/prefs/PreferencesDialog.h"
#include "app/prefs/SettingsCatalog.h"
#include "widgets/kit/Kit.h"
#include "widgets/kit/Panel.h"

#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

namespace {

    QString plain(QString s)
    {
        s.remove(QLatin1Char('&'));
        if (s.endsWith(QStringLiteral("...")))
            s.chop(3);
        return s.trimmed();
    }

    QString textOf(const QString &id)
    {
        QAction *a = ActionManager::instance()->action(id);
        return a ? plain(a->text()) : id;
    }

    bool isTool(const QString &id) { return id.startsWith(QLatin1String("tool.")); }

    QStringList holders(const QKeySequence &key, const QString &except)
    {
        QStringList out;
        for (const ActionManager::Info &info : ActionManager::instance()->all())
            if (info.id != except && info.action && info.action->shortcuts().contains(key))
                out << info.id;
        return out;
    }

} // namespace

ShortcutList::ShortcutList(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("shortcutList"));
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    reload();
}

void ShortcutList::setFilter(const QString &text)
{
    if (text.trimmed() == m_filter)
        return;
    m_filter = text.trimmed();
    reload();
}

void ShortcutList::reload()
{
    QVector<ActionManager::Info> all;
    for (const ActionManager::Info &info : ActionManager::instance()->all()) {
        if (!info.action)
            continue;
        const QString keys = QKeySequence::listToString(
            ActionManager::instance()->shortcuts(info.id), QKeySequence::NativeText);
        if (wordsMatch(m_filter, textOf(info.id) + QLatin1Char(' ') + info.category + QLatin1Char(' ') + keys))
            all.append(info);
    }
    std::stable_sort(all.begin(), all.end(),
        [](const ActionManager::Info &a, const ActionManager::Info &b) { return a.category < b.category; });
    m_rows.clear();
    QString group;
    for (const ActionManager::Info &info : all) {
        if (info.category != group) {
            group = info.category;
            m_rows.append({ QString(), group });
        }
        m_rows.append({ info.id, textOf(info.id) });
    }
    m_hover = -1;
    setMinimumHeight(sizeHint().height());
    updateGeometry();
    update();
}

QStringList ShortcutList::visibleIds() const
{
    QStringList out;
    for (const Row &r : m_rows)
        if (!r.id.isEmpty())
            out << r.id;
    return out;
}

int ShortcutList::rowHeightPx() const
{
    return kit::rowHeight() + kit::px(2);
}

int ShortcutList::rowAt(int y) const
{
    const int row = y / rowHeightPx();
    return y >= 0 && row < m_rows.size() ? row : -1;
}

QRect ShortcutList::rowRect(const QString &id) const
{
    for (int i = 0; i < m_rows.size(); ++i)
        if (m_rows[i].id == id)
            return QRect(0, i * rowHeightPx(), width(), rowHeightPx());
    return {};
}

QSize ShortcutList::sizeHint() const
{
    return QSize(kit::px(420), int(m_rows.size()) * rowHeightPx());
}

// From the right: reset (when changed), add, then the caps.
QVector<ShortcutList::Hit> ShortcutList::parts(int row) const
{
    QVector<Hit> out;
    if (row < 0 || row >= m_rows.size() || m_rows[row].id.isEmpty())
        return out;
    const QString id = m_rows[row].id;
    ActionManager *am = ActionManager::instance();
    const double h = rowHeightPx() - kit::px(8);
    const double y = row * rowHeightPx() + kit::px(4);
    double right = width() - kit::px(6);
    auto put = [&](Hit::Part part, double w, const QKeySequence &key) {
        right -= w;
        out.append({ part, key, QRectF(right, y, w, h) });
        right -= kit::px(5);
    };
    if (am->shortcuts(id) != am->defaultShortcuts(id))
        put(Hit::Reset, h, {});
    else
        right -= h + kit::px(5);
    put(Hit::Add, h, {});
    const QList<QKeySequence> keys = am->shortcuts(id);
    const QFontMetrics fm(font());
    for (int i = int(keys.size()) - 1; i >= 0; --i)
        put(Hit::Cap, std::max<double>(h, fm.horizontalAdvance(keys[i].toString(QKeySequence::NativeText)) + kit::px(14)),
            keys[i]);
    return out;
}

void ShortcutList::record(const QString &id)
{
    m_recording = id;
    setFocus(Qt::OtherFocusReason);
    update();
    emit recordingChanged();
}

void ShortcutList::cancelRecording()
{
    if (m_recording.isEmpty())
        return;
    m_recording.clear();
    update();
    emit recordingChanged();
}

void ShortcutList::reveal(const QString &id)
{
    const QRect r = rowRect(id);
    if (r.isNull())
        return;
    for (QWidget *w = parentWidget(); w; w = w->parentWidget())
        if (auto *scroll = qobject_cast<QScrollArea *>(w)) {
            scroll->verticalScrollBar()->setValue(r.center().y() - scroll->viewport()->height() / 2);
            break;
        }
    m_hover = int(r.top() / rowHeightPx());
    update();
}

bool ShortcutList::event(QEvent *event)
{
    // While a key is awaited, every key is ours, Esc included.
    if (event->type() == QEvent::ShortcutOverride && !m_recording.isEmpty()) {
        event->accept();
        return true;
    }
    if (event->type() == QEvent::KeyPress && !m_recording.isEmpty()) {
        keyPressEvent(static_cast<QKeyEvent *>(event));
        return true;
    }
    return QWidget::event(event);
}

void ShortcutList::keyPressEvent(QKeyEvent *event)
{
    if (m_recording.isEmpty()) {
        QWidget::keyPressEvent(event);
        return;
    }
    const int key = event->key();
    if (key == Qt::Key_Control || key == Qt::Key_Shift || key == Qt::Key_Alt || key == Qt::Key_Meta
        || key == Qt::Key_AltGr || key == Qt::Key_unknown || key == 0)
        return;
    const Qt::KeyboardModifiers mods = event->modifiers()
        & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);
    if (key == Qt::Key_Escape && mods == Qt::NoModifier) {
        cancelRecording();
        return;
    }
    const QString id = m_recording;
    m_recording.clear();
    update();
    emit recordingChanged();
    emit recorded(id, QKeySequence(QKeyCombination(mods, Qt::Key(key))));
}

void ShortcutList::focusOutEvent(QFocusEvent *event)
{
    cancelRecording();
    QWidget::focusOutEvent(event);
}

void ShortcutList::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;
    const int row = rowAt(int(event->position().y()));
    for (const Hit &hit : parts(row)) {
        if (!hit.rect.contains(event->position()))
            continue;
        const QString id = m_rows[row].id;
        if (hit.part == Hit::Add)
            record(id);
        else if (hit.part == Hit::Cap)
            emit removeRequested(id, hit.key);
        else if (hit.part == Hit::Reset)
            emit resetRequested(id);
        return;
    }
    cancelRecording();
}

void ShortcutList::mouseMoveEvent(QMouseEvent *event)
{
    m_mouse = event->position().toPoint();
    m_hover = rowAt(m_mouse.y());
    QString tip;
    bool clickable = false;
    for (const Hit &hit : parts(m_hover)) {
        if (!hit.rect.contains(event->position()))
            continue;
        clickable = true;
        tip = hit.part == Hit::Add ? tr("Add a key")
            : hit.part == Hit::Cap ? tr("Remove this key")
                                   : tr("Back to the usual keys");
    }
    setCursor(clickable ? Qt::PointingHandCursor : Qt::ArrowCursor);
    setToolTip(tip);
    update();
}

void ShortcutList::leaveEvent(QEvent *)
{
    m_hover = -1;
    update();
}

void ShortcutList::paintEvent(QPaintEvent *event)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const ThemeColors &c = Theme::colors();
    const int rh = rowHeightPx();
    const int first = std::max(0, event->rect().top() / rh);
    const int last = std::min<int>(int(m_rows.size()) - 1, event->rect().bottom() / rh);
    if (m_rows.isEmpty()) {
        kit::drawLabel(p, QRectF(0, 0, width(), rh), tr("No command matches."), c.textDim, Qt::AlignCenter);
        return;
    }
    for (int i = first; i <= last; ++i) {
        const Row &row = m_rows[i];
        const QRectF r(0, i * rh, width(), rh);
        if (row.id.isEmpty()) {
            QFont bold = font();
            bold.setBold(true);
            p.setFont(bold);
            kit::drawLabel(p, r.adjusted(kit::px(6), 0, 0, 0), row.text, c.textDim);
            p.setFont(font());
            continue;
        }
        const bool recording = row.id == m_recording;
        kit::drawRow(p, r.adjusted(0, 1, 0, -1), recording, i == m_hover);
        double left = width();
        const QVector<Hit> hits = parts(i);
        for (const Hit &hit : hits) {
            left = std::min(left, hit.rect.left());
            const bool over = i == m_hover && hit.rect.contains(m_mouse);
            p.setPen(Qt::NoPen);
            p.setBrush(over ? kit::selected() : kit::track());
            const QColor ink = over ? kit::rowText(true) : c.text;
            if (hit.part == Hit::Cap) {
                p.setPen(QPen(c.textDim, 1));
                p.drawRoundedRect(hit.rect, kit::px(4), kit::px(4));
                kit::drawLabel(p, hit.rect, hit.key.toString(QKeySequence::NativeText), ink, Qt::AlignCenter);
                continue;
            }
            p.drawEllipse(hit.rect);
            p.setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            const QPointF m = hit.rect.center();
            const double a = kit::px(4);
            if (hit.part == Hit::Add) {
                p.drawLine(m - QPointF(a, 0), m + QPointF(a, 0));
                p.drawLine(m - QPointF(0, a), m + QPointF(0, a));
            } else {
                // An arrow going back round.
                p.drawArc(QRectF(m.x() - a, m.y() - a, 2 * a, 2 * a), 90 * 16, -270 * 16);
                p.drawPolyline(QPolygonF { m + QPointF(a * 0.5, -a * 1.5), m + QPointF(0, -a),
                    m + QPointF(a * 0.5, -a * 0.5) });
            }
        }
        kit::drawLabel(p, QRectF(kit::px(14), r.top(), left - kit::px(20), rh),
            recording ? tr("%1: press a key (Esc to stop)").arg(row.text) : row.text,
            recording ? kit::rowText(true) : c.text);
    }
}

ShortcutsPage::ShortcutsPage(QWidget *parent)
    : QWidget(parent)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(kit::px(6));

    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(tr("Preset"), this));
    m_preset = new QComboBox(this);
    m_preset->setObjectName(QStringLiteral("shortcutPresetCombo"));
    m_preset->addItem(tr("Custom"), QString());
    for (const ShortcutPresetInfo &info : ShortcutPresets::all())
        m_preset->addItem(info.name, info.id);
    m_preset->setCurrentIndex(std::max(0, m_preset->findData(ShortcutPresets::current())));
    top->addWidget(m_preset, 1);
    auto button = [this, top](const QString &text, const QString &tip) {
        auto *b = new QPushButton(text, this);
        b->setToolTip(tip);
        b->setAutoDefault(false);
        top->addWidget(b);
        return b;
    };
    auto *keyboard = button(tr("Keyboard"), tr("Shows what is on each key."));
    keyboard->setCheckable(true);
    keyboard->setObjectName(QStringLiteral("showKeyboard"));
    auto *imp = button(tr("Import..."), tr("Takes the keys from a file."));
    auto *exp = button(tr("Export..."), tr("Saves your keys to a file."));
    auto *all = button(tr("Reset All"), tr("Every command goes back to its usual keys."));
    v->addLayout(top);

    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("shortcutSearch"));
    m_search->setPlaceholderText(tr("Search commands or keys"));
    m_search->setClearButtonEnabled(true);
    v->addWidget(m_search);

    m_keyboard = new KeyboardView(this);
    m_keyboard->hide();
    v->addWidget(m_keyboard);

    m_list = new ShortcutList;
    m_scroll = new QScrollArea(this);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setWidget(m_list);
    v->addWidget(m_scroll, 1);

    m_bar = new QWidget(this);
    auto *bar = new QHBoxLayout(m_bar);
    bar->setContentsMargins(0, 0, 0, 0);
    m_message = new QLabel(m_bar);
    m_message->setObjectName(QStringLiteral("shortcutMessage"));
    m_message->setWordWrap(true);
    bar->addWidget(m_message, 1);
    m_take = new QPushButton(tr("Take over"), m_bar);
    m_share = new QPushButton(tr("Share"), m_bar);
    m_share->setToolTip(tr("Each press of the key goes to the next of these tools."));
    auto *close = new QPushButton(tr("Close"), m_bar);
    for (QPushButton *b : { m_take, m_share, close }) {
        b->setAutoDefault(false);
        bar->addWidget(b);
    }
    m_bar->hide();
    v->addWidget(m_bar);

    connect(m_search, &QLineEdit::textChanged, m_list, &ShortcutList::setFilter);
    connect(m_list, &ShortcutList::recorded, this, &ShortcutsPage::addKey);
    connect(m_list, &ShortcutList::removeRequested, this, [this](const QString &id, const QKeySequence &key) {
        QList<QKeySequence> keys = ActionManager::instance()->shortcuts(id);
        keys.removeAll(key);
        ActionManager::instance()->setShortcuts(id, keys);
        changed();
    });
    connect(m_list, &ShortcutList::resetRequested, this, [this](const QString &id) {
        ActionManager::instance()->resetShortcut(id);
        changed();
    });
    connect(m_take, &QPushButton::clicked, this, &ShortcutsPage::takeOver);
    connect(m_share, &QPushButton::clicked, this, &ShortcutsPage::share);
    connect(close, &QPushButton::clicked, this, &ShortcutsPage::dismiss);
    connect(keyboard, &QPushButton::toggled, this, [this](bool on) {
        m_keyboard->setVisible(on);
        if (on)
            m_keyboard->setFocus();
    });
    connect(m_keyboard, &KeyboardView::keyClicked, this, [this](const QString &id) {
        m_search->clear();
        m_list->reveal(id);
    });
    connect(m_preset, &QComboBox::activated, this, [this](int index) {
        const QString id = m_preset->itemData(index).toString();
        if (id.isEmpty())
            return;
        const ShortcutPresetReport rep = ShortcutPresets::apply(id, ActionManager::instance());
        changed();
        QStringList lines;
        for (const QString &c : rep.conflicts) {
            const QStringList part = c.split(QLatin1Char('|'));
            lines << tr("%1 (%2) now belongs to %3")
                         .arg(textOf(part.value(0)), part.value(1), textOf(part.value(2)));
        }
        if (!lines.isEmpty())
            showMessage(lines.join(QStringLiteral("; ")), false, false);
    });
    connect(all, &QPushButton::clicked, this, [this]() {
        if (QMessageBox::question(this, tr("Reset All Shortcuts"), tr("Restore every keyboard shortcut to its default?"))
            != QMessageBox::Yes)
            return;
        ActionManager::instance()->resetAll();
        changed();
    });
    connect(exp, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getSaveFileName(this, tr("Export Shortcuts"),
            QDir::home().filePath(QStringLiteral("widerpro-shortcuts.json")), tr("JSON (*.json)"));
        if (!path.isEmpty())
            showMessage(PreferencesDialog::exportShortcuts(path) ? tr("Saved.") : tr("Could not write the file."),
                false, false);
    });
    connect(imp, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(this, tr("Import Shortcuts"), QDir::homePath(), tr("JSON (*.json)"));
        if (path.isEmpty())
            return;
        const int n = PreferencesDialog::importShortcuts(path);
        changed();
        showMessage(n < 0 ? tr("Could not read the file.") : tr("%n shortcut(s) taken from the file.", nullptr, n),
            false, false);
    });
}

void ShortcutsPage::setFilter(const QString &text)
{
    m_search->setText(text);
}

void ShortcutsPage::addKey(const QString &id, const QKeySequence &key)
{
    ActionManager *am = ActionManager::instance();
    if (!am->action(id) || key.isEmpty())
        return;
    dismiss();
    const QStringList taken = holders(key, id);
    if (taken.isEmpty()) {
        am->setShortcuts(id, am->shortcuts(id) << key);
        changed();
        return;
    }
    QStringList names;
    bool tools = isTool(id);
    for (const QString &other : taken) {
        names << textOf(other);
        tools = tools && isTool(other);
    }
    m_pendingId = id;
    m_pendingKey = key;
    showMessage(tr("%1 is already on %2.")
                    .arg(key.toString(QKeySequence::NativeText), names.join(QStringLiteral(", "))),
        true, tools);
}

void ShortcutsPage::takeOver()
{
    if (m_pendingId.isEmpty())
        return;
    ActionManager *am = ActionManager::instance();
    for (const QString &other : holders(m_pendingKey, m_pendingId)) {
        QList<QKeySequence> keys = am->shortcuts(other);
        keys.removeAll(m_pendingKey);
        am->setShortcuts(other, keys);
    }
    share();
}

void ShortcutsPage::share()
{
    if (m_pendingId.isEmpty())
        return;
    ActionManager *am = ActionManager::instance();
    am->setShortcuts(m_pendingId, am->shortcuts(m_pendingId) << m_pendingKey);
    dismiss();
    changed();
}

void ShortcutsPage::dismiss()
{
    m_pendingId.clear();
    m_bar->hide();
}

void ShortcutsPage::showMessage(const QString &text, bool question, bool canShare)
{
    m_message->setText(text);
    m_take->setVisible(question);
    m_share->setVisible(question && canShare);
    m_bar->show();
}

void ShortcutsPage::changed()
{
    const int at = m_scroll->verticalScrollBar()->value();
    m_list->reload();
    m_scroll->verticalScrollBar()->setValue(at);
    m_keyboard->update();
}

} // namespace wp
