#include "app/prefs/PreferencesDialog.h"

#include "app/ActionManager.h"
#include "app/CommandRegistry.h"
#include "app/Preferences.h"
#include "app/Theme.h"
#include "app/prefs/SettingsCatalog.h"
#include "app/prefs/ShortcutsPage.h"
#include "widgets/kit/Kit.h"
#include "widgets/kit/Panel.h"
#include "app/pen/PenPressureDialog.h"
#include "app/pen/PressureCalibration.h"
#include "widgets/ResponseCurveEditor.h"
#include "widgets/OptionsForm.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QScrollArea>
#include <QPushButton>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

QWidget *pageWrapper(QWidget *content, const QString &title)
{
    auto *w = new QWidget;
    auto *l = new QVBoxLayout(w);
    l->setContentsMargins(kit::px(18), kit::px(12), kit::px(8), kit::px(6));
    auto *t = new QLabel(title, w);
    QFont f = t->font();
    f.setPointSizeF(f.pointSizeF() * 1.3);
    f.setBold(true);
    t->setFont(f);
    l->addWidget(t);
    l->addWidget(content, 1);
    return w;
}

// One setting: its control, a short line under it where one is needed, and a
// mark behind both when the search finds it.
class SettingRow : public QWidget {
public:
    SettingRow(const Setting &s, QWidget *control, QWidget *parent)
        : QWidget(parent)
        , setting(s)
    {
        setObjectName(QStringLiteral("setting:") + s.id);
        auto *v = new QVBoxLayout(this);
        v->setContentsMargins(kit::px(2), kit::px(2), kit::px(6), kit::px(2));
        v->setSpacing(0);
        v->addWidget(control);
        if (!s.hint.isEmpty()) {
            auto *hint = new QLabel(s.hint, this);
            hint->setProperty("dim", true);
            hint->setWordWrap(true);
            hint->setContentsMargins(kit::px(8), 0, 0, kit::px(4));
            v->addWidget(hint);
        }
    }

    void setHit(bool on)
    {
        if (m_hit == on)
            return;
        m_hit = on;
        setProperty("hit", on);
        update();
    }

    const Setting setting;

protected:
    void paintEvent(QPaintEvent *) override
    {
        if (!m_hit)
            return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QColor c = Theme::colors().accent;
        c.setAlpha(50);
        p.setPen(QPen(Theme::colors().accent, 1));
        p.setBrush(c);
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), kit::px(6), kit::px(6));
    }

private:
    bool m_hit = false;
};

QWidget *settingControl(const Setting &s, QWidget *parent)
{
    switch (s.type) {
    case Setting::Type::Toggle: {
        auto *t = new kit::Toggle(s.label, parent);
        t->setChecked(s.get().toBool());
        QObject::connect(t, &QCheckBox::toggled, t, [s](bool on) { s.set(on); });
        return t;
    }
    case Setting::Type::Choice: {
        auto *c = new kit::Choice(s.label, parent);
        c->addItems(s.choices);
        c->setCurrentIndex(s.get().toInt());
        QObject::connect(c, &QComboBox::activated, c, [s](int i) { s.set(i); });
        return c;
    }
    case Setting::Type::Slider: {
        auto *b = new kit::SliderBar(s.label, s.min, s.max, s.get().toDouble(), s.decimals, parent);
        b->setSuffix(s.suffix);
        b->setDefaultValue(s.def.toDouble());
        QObject::connect(b, &kit::SliderBar::valueChanged, b, [s](double v) { s.set(v); });
        return b;
    }
    case Setting::Type::Colour: {
        auto *form = new OptionsForm(parent);
        form->addColor(s.label, s.get().value<QColor>(), [s](const QColor &c) { s.set(c); });
        return form;
    }
    case Setting::Type::Widget: return s.make(parent);
    }
    return new QWidget(parent);
}

QString pageName(int page)
{
    const char *const names[PreferencesDialog::PageCount] = {
        QT_TRANSLATE_NOOP("wp::PreferencesDialog", "General"),
        QT_TRANSLATE_NOOP("wp::PreferencesDialog", "Pen & Tablet"),
        QT_TRANSLATE_NOOP("wp::PreferencesDialog", "New Scenes"),
        QT_TRANSLATE_NOOP("wp::PreferencesDialog", "Onion Skin"),
        QT_TRANSLATE_NOOP("wp::PreferencesDialog", "Export"),
        QT_TRANSLATE_NOOP("wp::PreferencesDialog", "Keyboard Shortcuts"),
        QT_TRANSLATE_NOOP("wp::PreferencesDialog", "GPU & Performance"),
    };
    return QCoreApplication::translate("wp::PreferencesDialog", names[page]);
}

// Words that find the pages that are not made from the settings list.
QString pageKeywords(int page)
{
    if (page == PreferencesDialog::Performance)
        return QCoreApplication::translate("wp::PreferencesDialog",
            "gpu graphics hardware acceleration backend device video encoder cache memory threads");
    if (page == PreferencesDialog::Shortcuts)
        return QCoreApplication::translate("wp::PreferencesDialog", "keys keyboard shortcuts preset");
    return {};
}


} // namespace

PreferencesDialog::PreferencesDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Settings"));
    resize(kit::px(860), kit::px(620));

    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("settingsSearch"));
    m_search->setPlaceholderText(tr("Search all settings"));
    m_search->setClearButtonEnabled(true);

    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("settingsPages"));
    kit::makeFlat(m_list);
    m_list->setItemDelegate(new kit::RowDelegate(m_list));
    m_list->setIconSize(QSize(kit::px(18), kit::px(18)));
    const char *const icons[PageCount] = { "actions/settings", "tools/brush", "actions/camera",
        "actions/onion-skin", "actions/export", "actions/keyframe", "actions/effects" };
    for (int i = 0; i < PageCount; ++i) {
        auto *item = new QListWidgetItem(icon(QString::fromLatin1(icons[i])), pageName(i), m_list);
        item->setData(Qt::UserRole, QString::fromLatin1(icons[i]));
    }
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, m_list, [this]() {
        for (int i = 0; i < m_list->count(); ++i)
            m_list->item(i)->setIcon(icon(m_list->item(i)->data(Qt::UserRole).toString()));
    });

    m_stack = new QStackedWidget(this);
    for (int i = 0; i < PageCount; ++i)
        m_stack->addWidget(buildPage(Page(i)));

    auto *reset = new QPushButton(tr("Reset Defaults"), this);
    reset->setToolTip(tr("Puts the settings of this page back to how they were at the start."));
    reset->setAutoDefault(false);
    connect(reset, &QPushButton::clicked, this, [this]() { resetPage(currentPage()); });

    auto *left = new QVBoxLayout;
    left->addWidget(m_search);
    left->addWidget(m_list, 1);
    left->addWidget(reset);
    auto *leftHost = new QWidget(this);
    leftHost->setLayout(left);
    left->setContentsMargins(0, 0, 0, 0);
    leftHost->setFixedWidth(kit::px(200));

    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(kit::px(10), kit::px(10), kit::px(10), kit::px(10));
    root->addWidget(leftHost);
    root->addWidget(m_stack, 1);

    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0)
            m_stack->setCurrentIndex(row);
    });
    connect(m_search, &QLineEdit::textChanged, this, [this]() { applySearch(true); });
    m_list->setCurrentRow(0);
    m_search->setFocus();
}

void PreferencesDialog::showPage(Page page)
{
    m_list->setCurrentRow(int(page));
}

PreferencesDialog::Page PreferencesDialog::currentPage() const
{
    return Page(std::clamp(m_stack->currentIndex(), 0, int(PageCount) - 1));
}

void PreferencesDialog::search(const QString &query)
{
    m_search->setText(query);
}

bool PreferencesDialog::pageHasHits(Page page) const
{
    return m_list->item(int(page))->data(Qt::ForegroundRole).isNull();
}

void PreferencesDialog::showSetting(const QString &id)
{
    for (const Setting &s : settingsCatalog()) {
        if (s.id != id)
            continue;
        showPage(Page(s.page));
        search(s.label);
        showPage(Page(s.page));
    }
}

void PreferencesDialog::recordShortcut(const QString &commandId)
{
    showPage(Shortcuts);
    m_shortcuts->list()->reveal(commandId);
    m_shortcuts->list()->record(commandId);
}

void PreferencesDialog::applySearch(bool jump)
{
    const QString query = m_search->text().trimmed();
    QVector<bool> hits(PageCount, false);
    for (int page = 0; page < PageCount; ++page) {
        if (query.isEmpty()) {
            hits[page] = true;
        } else {
            hits[page] = wordsMatch(query, pageName(page) + QLatin1Char(' ') + pageKeywords(page));
        }
        QWidget *host = m_stack->widget(page);
        for (QWidget *w : host->findChildren<QWidget *>()) {
            auto *row = dynamic_cast<SettingRow *>(w);
            if (!row)
                continue;
            const bool hit = !query.isEmpty() && settingMatches(row->setting, query);
            row->setHit(hit);
            if (!hit)
                continue;
            hits[page] = true;
            // A folded section opens to show what was found.
            for (QWidget *w : host->findChildren<QWidget *>())
                if (auto *section = qobject_cast<kit::Section *>(w);
                    section && section->body() && section->body()->isAncestorOf(row))
                    section->setFolded(false);
        }
    }
    // Commands are found by their names and keys too.
    if (m_shortcuts) {
        m_shortcuts->setFilter(query);
        if (!query.isEmpty() && !m_shortcuts->list()->visibleIds().isEmpty())
            hits[Shortcuts] = true;
        else
            m_shortcuts->setFilter(QString());
    }

    for (int page = 0; page < PageCount; ++page) {
        QListWidgetItem *item = m_list->item(page);
        item->setData(Qt::ForegroundRole,
            hits[page] ? QVariant() : QVariant(QBrush(Theme::colors().textDim)));
        const QString name = item->data(Qt::UserRole).toString();
        item->setIcon(hits[page] ? icon(name)
                                   : QIcon(icon(name).pixmap(m_list->iconSize(), QIcon::Disabled)));
    }
    if (!jump || query.isEmpty())
        return;
    if (!hits[currentPage()])
        for (int page = 0; page < PageCount; ++page)
            if (hits[page]) {
                showPage(Page(page));
                break;
            }
    // Bring the first hit of the page into view.
    for (QWidget *w : m_stack->currentWidget()->findChildren<QWidget *>()) {
        auto *row = dynamic_cast<SettingRow *>(w);
        if (!row || !row->property("hit").toBool())
            continue;
        if (auto *scroll = m_stack->currentWidget()->findChild<QScrollArea *>())
            scroll->ensureWidgetVisible(row);
        break;
    }
}

QWidget *PreferencesDialog::buildPage(Page page)
{
    switch (page) {
    case Shortcuts: return buildShortcuts();
    case Performance: return buildPerformance();
    default: break;
    }
    return buildSettings(page);
}

QWidget *PreferencesDialog::buildSettings(Page page)
{
    auto *content = new QWidget;
    auto *v = new QVBoxLayout(content);
    v->setContentsMargins(0, 0, kit::px(8), 0);
    v->setSpacing(kit::px(4));
    QString current;
    QVBoxLayout *rows = v;
    for (const Setting &s : settingsCatalog()) {
        if (s.page != int(page))
            continue;
        if (s.section != current) {
            current = s.section;
            auto *section = new kit::Section(current, content);
            auto *body = new QWidget(content);
            rows = new QVBoxLayout(body);
            rows->setContentsMargins(0, 0, 0, kit::px(8));
            rows->setSpacing(kit::px(2));
            section->setBody(body);
            const QString key = QStringLiteral("settings/folded/") + s.id;
            section->setFolded(Preferences::instance()->value(key, false).toBool());
            connect(section, &kit::Section::foldedChanged, section, [key](bool folded) {
                Preferences::instance()->setValue(key, folded);
            });
            v->addWidget(section);
            v->addWidget(body);
        }
        rows->addWidget(new SettingRow(s, settingControl(s, content), content));
    }
    v->addStretch();
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(content);
    return pageWrapper(scroll, pageName(page));
}

void PreferencesDialog::replacePage(Page page)
{
    QWidget *old = m_stack->widget(int(page));
    QWidget *fresh = buildPage(page);
    m_stack->removeWidget(old);
    old->deleteLater();
    m_stack->insertWidget(int(page), fresh);
    m_stack->setCurrentIndex(int(page));
}

void PreferencesDialog::resetPage(Page page)
{
    Preferences *p = Preferences::instance();
    for (const Setting &s : settingsCatalog())
        if (s.page == int(page) && s.set && s.def.isValid())
            s.set(s.def);
    switch (page) {
    case General:
        Theme::setAccentHue(-1);
        p->setFlipHoldKey(QStringLiteral("\\"));
        p->setLibraryFolder({});
        break;
    case PenTablet: p->setPressureCurve(ResponseCurve::linear()); break;
    case Export: p->setValue(QStringLiteral("export/ffmpegPath"), QString()); break;
    case Shortcuts: ActionManager::instance()->resetAll(); break;
    case Performance: p->settings().remove("performance"); break;
    default: break;
    }
    replacePage(page);
    applySearch(false);
}

// ---- Export ----------------------------------------------------------------

QString PreferencesDialog::detectFfmpeg()
{
    const QString found = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (!found.isEmpty())
        return found;
    const QStringList extra = { QStringLiteral("/usr/local/bin"),
        QStringLiteral("/opt/homebrew/bin"), QStringLiteral("/opt/local/bin"),
        QStringLiteral("C:/ffmpeg/bin"), QStringLiteral("C:/Program Files/ffmpeg/bin") };
    return QStandardPaths::findExecutable(QStringLiteral("ffmpeg"), extra);
}

// ---- Keyboard shortcuts ----------------------------------------------------

bool PreferencesDialog::assignShortcut(const QString &id, const QKeySequence &seq, bool reassign)
{
    ActionManager *am = ActionManager::instance();
    if (!am->action(id))
        return false;
    const QString other = am->conflict(seq, id);
    if (!other.isEmpty()) {
        if (!reassign)
            return false;
        am->setShortcut(other, QKeySequence());
    }
    am->setShortcut(id, seq);
    return true;
}

bool PreferencesDialog::exportShortcuts(const QString &path)
{
    QJsonObject obj;
    for (const ActionManager::Info &i : ActionManager::instance()->all())
        obj.insert(i.id, QKeySequence::listToString(i.action->shortcuts(), QKeySequence::PortableText));
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    return true;
}

int PreferencesDialog::importShortcuts(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return -1;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject())
        return -1;
    ActionManager *am = ActionManager::instance();
    int n = 0;
    const QJsonObject obj = doc.object();
    // Clear first so swapping two shortcuts does not trip over conflicts.
    for (auto it = obj.begin(); it != obj.end(); ++it)
        if (am->action(it.key()) && it.value().isString())
            am->setShortcut(it.key(), QKeySequence());
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        if (!am->action(it.key()) || !it.value().isString())
            continue;
        am->setShortcuts(
            it.key(), QKeySequence::listFromString(it.value().toString(), QKeySequence::PortableText));
        ++n;
    }
    return n;
}

QWidget *PreferencesDialog::buildShortcuts()
{
    m_shortcuts = new ShortcutsPage;
    return pageWrapper(m_shortcuts, pageName(Shortcuts));
}

} // namespace wp

WP_REGISTER_COMMAND({ "edit.preferences", QT_TRANSLATE_NOOP("wp::Commands", "&Preferences..."),
    "Edit", 900, "Ctrl+U",
    [](const wp::AppContext &ctx) {
        wp::PreferencesDialog dlg(ctx.window);
        dlg.exec();
    },
    {}, {}, "actions/settings" })
