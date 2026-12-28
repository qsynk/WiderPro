#include "app/prefs/PreferencesDialog.h"

#include "app/ActionManager.h"
#include "app/ShortcutPresets.h"
#include "app/CommandRegistry.h"
#include "app/Preferences.h"
#include "app/Theme.h"
#include "app/pen/PenPressureDialog.h"
#include "app/pen/PressureCalibration.h"
#include "widgets/ResponseCurveEditor.h"
#include "widgets/OptionsForm.h"

#include <QCoreApplication>
#include <QMainWindow>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

const int kAutosaveValues[] = { 0, 1, 2, 5, 10, 15 };
const double kScaleValues[] = { 0.75, 1.0, 1.25, 1.5, 2.0 };

struct ScenePreset {
    const char *name;
    int w, h;
};
const ScenePreset kScenePresets[] = {
    { QT_TRANSLATE_NOOP("wp::PreferencesDialog", "HD 1920 x 1080"), 1920, 1080 },
    { QT_TRANSLATE_NOOP("wp::PreferencesDialog", "4K UHD 3840 x 2160"), 3840, 2160 },
    { QT_TRANSLATE_NOOP("wp::PreferencesDialog", "HD 720 1280 x 720"), 1280, 720 },
    { QT_TRANSLATE_NOOP("wp::PreferencesDialog", "Square 1080 x 1080"), 1080, 1080 },
    { QT_TRANSLATE_NOOP("wp::PreferencesDialog", "Vertical 1080 x 1920"), 1080, 1920 },
};
constexpr int kScenePresetCount = int(sizeof(kScenePresets) / sizeof(kScenePresets[0]));

QWidget *pageWrapper(QWidget *content, const QString &title)
{
    auto *w = new QWidget;
    auto *l = new QVBoxLayout(w);
    l->setContentsMargins(20, 16, 20, 8);
    auto *t = new QLabel(title, w);
    QFont f = t->font();
    f.setPointSizeF(f.pointSizeF() * 1.3);
    f.setBold(true);
    t->setFont(f);
    l->addWidget(t);
    l->addWidget(content, 1);
    return w;
}

QString plainText(QString s)
{
    s.remove(QLatin1Char('&'));
    if (s.endsWith(QStringLiteral("...")))
        s.chop(3);
    return s.trimmed();
}

int presetIndexFor(int w, int h)
{
    for (int i = 0; i < kScenePresetCount; ++i)
        if (kScenePresets[i].w == w && kScenePresets[i].h == h)
            return i;
    return kScenePresetCount;
}

} // namespace

PreferencesDialog::PreferencesDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Preferences"));
    resize(820, 580);

    m_list = new QListWidget(this);
    m_list->setFixedWidth(170);
    m_list->setIconSize(QSize(18, 18));
    const struct {
        const char *text;
        const char *icon;
    } entries[PageCount] = {
        { QT_TR_NOOP("General"), "actions/settings" },
        { QT_TR_NOOP("Pen & Tablet"), "tools/brush" },
        { QT_TR_NOOP("Scene Defaults"), "actions/camera" },
        { QT_TR_NOOP("Onion Skin"), "actions/onion-skin" },
        { QT_TR_NOOP("Export"), "actions/export" },
        { QT_TR_NOOP("Keyboard Shortcuts"), "actions/keyframe" },
        { QT_TR_NOOP("GPU & Performance"), "actions/camera" },
    };
    for (const auto &e : entries) {
        auto *item = new QListWidgetItem(icon(QString::fromLatin1(e.icon)), tr(e.text), m_list);
        item->setSizeHint(QSize(150, 32));
        item->setData(Qt::UserRole, QString::fromLatin1(e.icon));
    }
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, m_list, [this]() {
        for (int i = 0; i < m_list->count(); ++i)
            m_list->item(i)->setIcon(icon(m_list->item(i)->data(Qt::UserRole).toString()));
    });

    m_stack = new QStackedWidget(this);
    for (int i = 0; i < PageCount; ++i)
        m_stack->addWidget(buildPage(Page(i)));

    auto *reset = new QPushButton(tr("Reset Defaults"), this);
    connect(reset, &QPushButton::clicked, this, [this]() { resetPage(currentPage()); });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::accept);
    auto *bottom = new QHBoxLayout;
    bottom->addWidget(reset);
    bottom->addStretch();
    bottom->addWidget(buttons);

    auto *body = new QHBoxLayout;
    body->addWidget(m_list);
    body->addWidget(m_stack, 1);
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 10);
    root->addLayout(body, 1);
    root->addLayout(bottom);

    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0)
            m_stack->setCurrentIndex(row);
    });
    m_list->setCurrentRow(0);
}

void PreferencesDialog::showPage(Page page)
{
    m_list->setCurrentRow(int(page));
}

PreferencesDialog::Page PreferencesDialog::currentPage() const
{
    return Page(std::clamp(m_stack->currentIndex(), 0, int(PageCount) - 1));
}

QWidget *PreferencesDialog::buildPage(Page page)
{
    switch (page) {
    case General: return buildGeneral();
    case PenTablet: return buildPen();
    case SceneDefaults: return buildSceneDefaults();
    case OnionSkin: return buildOnion();
    case Export: return buildExport();
    case Shortcuts: return buildShortcuts();
    case Performance: return buildPerformance();
    default: break;
    }
    return new QWidget;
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
    switch (page) {
    case General:
        p->setTheme(QStringLiteral("dark"));
        Theme::apply(QStringLiteral("dark"));
        p->setUiScale(1.0);
        kit::setTouch(false);
        kit::setAnimated(true);
        p->setAutosaveMinutes(5);
        p->setUndoLimit(500);
        p->setOverwriteCells(true);
        p->setFlipHoldKey(QStringLiteral("\\"));
        p->setLibraryFolder({});
        break;
    case PenTablet:
        p->setPressureCurve(ResponseCurve::linear());
        p->setStabilizer(1, 0.3);
        p->setUseWintab(false);
        break;
    case SceneDefaults: p->setSceneDefaults(1920, 1080, 24.0, 48); break;
    case OnionSkin: p->setOnionColors(QColor(230, 60, 60), QColor(40, 170, 80)); break;
    case Export: p->setValue(QStringLiteral("export/ffmpegPath"), QString()); break;
    case Shortcuts: ActionManager::instance()->resetAll(); break;
    case Performance: p->settings().remove("performance"); break;
    default: break;
    }
    replacePage(page);
}

// ---- General ---------------------------------------------------------------

QWidget *PreferencesDialog::buildGeneral()
{
    Preferences *p = Preferences::instance();
    auto *f = new OptionsForm;
    f->addSection(tr("Appearance"));
    QStringList names;
    const QStringList themes = Theme::available();
    for (const QString &t : themes)
        names << Theme::displayName(t);
    f->addCombo(tr("Theme"), names, std::max(0, int(themes.indexOf(p->theme()))), [themes](int i) {
        if (i < 0 || i >= themes.size())
            return;
        Preferences::instance()->setTheme(themes[i]);
        Theme::apply(themes[i]);
    });
    int scaleIdx = 1;
    for (int i = 0; i < 5; ++i)
        if (std::abs(kScaleValues[i] - p->uiScale()) < 0.01)
            scaleIdx = i;
    f->addCombo(tr("Tool bar icon size"),
        { tr("Small (75%)"), tr("Normal (100%)"), tr("Large (125%)"), tr("Larger (150%)"),
            tr("Huge (200%)") },
        scaleIdx,
        [](int i) { Preferences::instance()->setUiScale(kScaleValues[std::clamp(i, 0, 4)]); });
    f->addCheck(tr("Larger controls for pen and finger"), kit::touch(),
        [](bool on) { kit::setTouch(on); });
    f->addCheck(tr("Animate the interface"), kit::animated(),
        [](bool on) { kit::setAnimated(on); });

    f->addSection(tr("Editing"));
    int autoIdx = 3;
    for (int i = 0; i < 6; ++i)
        if (kAutosaveValues[i] == p->autosaveMinutes())
            autoIdx = i;
    f->addCombo(tr("Autosave"),
        { tr("Off"), tr("Every minute"), tr("Every 2 minutes"), tr("Every 5 minutes"),
            tr("Every 10 minutes"), tr("Every 15 minutes") },
        autoIdx, [](int i) {
            Preferences::instance()->setAutosaveMinutes(kAutosaveValues[std::clamp(i, 0, 5)]);
        });
    auto *undo = new QSpinBox;
    undo->setRange(10, 5000);
    undo->setValue(std::clamp(p->undoLimit(), 10, 5000));
    connect(undo, &QSpinBox::valueChanged, undo,
        [](int v) { Preferences::instance()->setUndoLimit(v); });
    f->addWidget(tr("Undo limit"), undo);
    f->addNote(tr("The undo limit applies to the next scene you open."));
    f->addCheck(tr("New drawings overwrite the following cells"), p->overwriteCells(),
        [](bool on) { Preferences::instance()->setOverwriteCells(on); });
    auto *holdKey = new QKeySequenceEdit(QKeySequence(p->flipHoldKey()));
    holdKey->setMaximumSequenceLength(1);
    holdKey->setClearButtonEnabled(true);
    connect(holdKey, &QKeySequenceEdit::keySequenceChanged, holdKey, [](const QKeySequence &seq) {
        Preferences::instance()->setFlipHoldKey(seq.toString(QKeySequence::PortableText));
    });
    f->addWidget(tr("Hold to flip drawings"), holdKey);

    f->addSection(tr("Library"));
    auto *row = new QWidget;
    auto *rl = new QHBoxLayout(row);
    rl->setContentsMargins(0, 0, 0, 0);
    auto *path = new QLineEdit(p->libraryFolder(), row);
    path->setReadOnly(true);
    auto *browse = new QPushButton(tr("Browse..."), row);
    rl->addWidget(path, 1);
    rl->addWidget(browse);
    connect(browse, &QPushButton::clicked, path, [path]() {
        const QString dir = QFileDialog::getExistingDirectory(
            path->window(), tr("Library Folder"), path->text());
        if (dir.isEmpty())
            return;
        path->setText(dir);
        Preferences::instance()->setLibraryFolder(dir);
    });
    f->addWidget(tr("Library folder"), row);
    f->addStretch();
    return pageWrapper(f, tr("General"));
}

// ---- Pen & tablet ----------------------------------------------------------

QWidget *PreferencesDialog::buildPen()
{
    Preferences *p = Preferences::instance();
    auto *host = new QWidget;
    auto *v = new QVBoxLayout(host);
    v->setContentsMargins(0, 0, 0, 0);

    auto *f = new OptionsForm(host);
    f->addSection(tr("Pressure curve"));
    v->addWidget(f);

    // A read-only preview of the curve; the dialog edits it.
    auto *preview = new ResponseCurveEditor(host);
    preview->setCurve(p->pressureCurve());
    preview->setEnabled(false);
    preview->setMinimumSize(180, 150);
    preview->setMaximumWidth(260);
    auto *curveName = new QLabel(host);
    auto refresh = [preview, curveName]() {
        const ResponseCurve c = Preferences::instance()->pressureCurve();
        preview->setCurve(c);
        curveName->setText(PreferencesDialog::tr("Current curve: %1").arg(pressureCurveName(c)));
    };
    refresh();
    auto *open = new QPushButton(tr("Pen Pressure Settings..."), host);
    connect(open, &QPushButton::clicked, host, [host, refresh]() {
        PenPressureDialog::run(host->window());
        refresh();
    });
    auto *hint = new QLabel(tr("Choose a preset, edit the curve, or let it adjust itself to "
                               "how you draw. Brushes read pen pressure after this curve."),
        host);
    hint->setWordWrap(true);
    hint->setProperty("dim", true);
    auto *side = new QVBoxLayout;
    side->addWidget(curveName);
    side->addWidget(hint);
    side->addWidget(open, 0, Qt::AlignLeft);
    side->addStretch();
    auto *both = new QHBoxLayout;
    both->addWidget(preview);
    both->addSpacing(8);
    both->addLayout(side, 1);
    v->addLayout(both);

    auto *f2 = new OptionsForm(host);
    f2->addSection(tr("Stabilizer"));
    f2->addCombo(tr("Default mode"), { tr("None"), tr("Average"), tr("Pull string") },
        std::clamp(p->stabilizerMode(), 0, 2), [](int i) {
            Preferences::instance()->setStabilizer(i, Preferences::instance()->stabilizerAmount());
        });
    f2->addSlider(tr("Default amount"), 0, 1, p->stabilizerAmount(), 2, [](double a) {
        Preferences::instance()->setStabilizer(Preferences::instance()->stabilizerMode(), a);
    });
#ifdef Q_OS_WIN
    f2->addSection(tr("Tablet input"));
    f2->addCombo(tr("Tablet input: Windows Ink / Wintab (restart needed)"),
        { tr("Windows Ink"), tr("Wintab") }, p->useWintab() ? 1 : 0,
        [](int i) { Preferences::instance()->setUseWintab(i == 1); });
    f2->addNote(tr("Use Wintab if your tablet driver gives no pressure through Windows Ink. "
                   "The change takes effect after restarting WiderPro."));
#endif
    v->addWidget(f2);
    v->addStretch();
    return pageWrapper(host, tr("Pen & Tablet"));
}

// ---- Scene defaults --------------------------------------------------------

QWidget *PreferencesDialog::buildSceneDefaults()
{
    Preferences *p = Preferences::instance();
    auto *f = new OptionsForm;
    f->addSection(tr("New scenes"));

    auto *preset = new QComboBox;
    for (const ScenePreset &s : kScenePresets)
        preset->addItem(QCoreApplication::translate("wp::PreferencesDialog", s.name));
    preset->addItem(tr("Custom"));
    auto *w = new QSpinBox;
    w->setRange(16, 16384);
    w->setSuffix(tr(" px"));
    w->setValue(p->defaultWidth());
    auto *h = new QSpinBox;
    h->setRange(16, 16384);
    h->setSuffix(tr(" px"));
    h->setValue(p->defaultHeight());
    auto *fps = new QDoubleSpinBox;
    fps->setRange(1, 240);
    fps->setDecimals(3);
    fps->setValue(p->defaultFps());
    auto *frames = new QSpinBox;
    frames->setRange(1, 100000);
    frames->setSuffix(tr(" frames"));
    frames->setValue(p->defaultFrameCount());
    auto *secs = new QLabel;
    secs->setProperty("dim", true);

    auto show = [=]() {
        secs->setText(tr("= %1 s").arg(QLocale().toString(frames->value() / fps->value(), 'f', 2)));
        QSignalBlocker b(preset);
        preset->setCurrentIndex(presetIndexFor(w->value(), h->value()));
    };
    auto save = [=]() {
        Preferences::instance()->setSceneDefaults(
            w->value(), h->value(), fps->value(), frames->value());
        show();
    };
    connect(preset, &QComboBox::activated, preset, [=](int i) {
        if (i < 0 || i >= kScenePresetCount)
            return;
        {
            QSignalBlocker b1(w), b2(h);
            w->setValue(kScenePresets[i].w);
            h->setValue(kScenePresets[i].h);
        }
        save();
    });
    connect(w, &QSpinBox::valueChanged, w, [=]() { save(); });
    connect(h, &QSpinBox::valueChanged, h, [=]() { save(); });
    connect(fps, &QDoubleSpinBox::valueChanged, fps, [=]() { save(); });
    connect(frames, &QSpinBox::valueChanged, frames, [=]() { save(); });

    f->addWidget(tr("Resolution"), preset);
    auto *size = new QWidget;
    auto *sl = new QHBoxLayout(size);
    sl->setContentsMargins(0, 0, 0, 0);
    sl->addWidget(w);
    sl->addWidget(new QLabel(QStringLiteral("\u00d7")));
    sl->addWidget(h);
    f->addWidget(QString(), size);
    f->addWidget(tr("Frame rate"), fps);
    auto *len = new QWidget;
    auto *ll = new QHBoxLayout(len);
    ll->setContentsMargins(0, 0, 0, 0);
    ll->addWidget(frames);
    ll->addWidget(secs, 1);
    f->addWidget(tr("Length"), len);
    f->addNote(tr("These values are used by File > New."));
    f->addStretch();
    show();
    return pageWrapper(f, tr("Scene Defaults"));
}

// ---- Onion skin ------------------------------------------------------------

QWidget *PreferencesDialog::buildOnion()
{
    Preferences *p = Preferences::instance();
    auto *f = new OptionsForm;
    f->addSection(tr("Default colours"));
    f->addColor(tr("Previous frames"), p->onionPreviousColor(), [](const QColor &c) {
        Preferences::instance()->setOnionColors(c, Preferences::instance()->onionNextColor());
    });
    f->addColor(tr("Next frames"), p->onionNextColor(), [](const QColor &c) {
        Preferences::instance()->setOnionColors(Preferences::instance()->onionPreviousColor(), c);
    });
    f->addNote(tr("Used as the starting colours for onion skin."));
    f->addStretch();
    return pageWrapper(f, tr("Onion Skin"));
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

QWidget *PreferencesDialog::buildExport()
{
    auto *f = new OptionsForm;
    f->addSection(tr("Movie export"));
    auto *row = new QWidget;
    auto *rl = new QHBoxLayout(row);
    rl->setContentsMargins(0, 0, 0, 0);
    auto *path = new QLineEdit(
        Preferences::instance()->value(QStringLiteral("export/ffmpegPath")).toString(), row);
    path->setPlaceholderText(tr("Path to ffmpeg"));
    auto *browse = new QPushButton(tr("Browse..."), row);
    auto *detect = new QPushButton(tr("Detect"), row);
    rl->addWidget(path, 1);
    rl->addWidget(browse);
    rl->addWidget(detect);
    auto *status = new QLabel;
    status->setWordWrap(true);
    status->setProperty("dim", true);
    auto refresh = [path, status]() {
        const QString t = path->text().trimmed();
        if (t.isEmpty())
            status->setText(tr("Not set. MP4, MOV and WebM export need FFmpeg."));
        else if (QFileInfo(t).isFile())
            status->setText(tr("FFmpeg found."));
        else
            status->setText(tr("File not found."));
    };
    connect(path, &QLineEdit::textChanged, path, [refresh](const QString &t) {
        Preferences::instance()->setValue(QStringLiteral("export/ffmpegPath"), t.trimmed());
        refresh();
    });
    connect(browse, &QPushButton::clicked, path, [path]() {
        const QString file = QFileDialog::getOpenFileName(path->window(), tr("Select FFmpeg"),
            path->text().isEmpty() ? QDir::homePath() : QFileInfo(path->text()).absolutePath());
        if (!file.isEmpty())
            path->setText(file);
    });
    connect(detect, &QPushButton::clicked, path, [path, status]() {
        const QString found = detectFfmpeg();
        if (found.isEmpty())
            status->setText(tr("FFmpeg was not found on this computer."));
        else
            path->setText(found);
    });
    f->addWidget(tr("FFmpeg"), row);
    f->addFullWidthWidget(status);
    refresh();
    f->addStretch();
    return pageWrapper(f, tr("Export"));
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
        obj.insert(i.id, i.action->shortcut().toString(QKeySequence::PortableText));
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
        am->setShortcut(
            it.key(), QKeySequence(it.value().toString(), QKeySequence::PortableText));
        ++n;
    }
    return n;
}

QWidget *PreferencesDialog::buildShortcuts()
{
    auto *host = new QWidget;
    auto *v = new QVBoxLayout(host);
    v->setContentsMargins(0, 0, 0, 0);

    auto *presetRow = new QHBoxLayout;
    presetRow->addWidget(new QLabel(tr("Preset:"), host));
    auto *preset = new QComboBox(host);
    preset->setObjectName(QStringLiteral("shortcutPresetCombo"));
    const QString currentPreset = ShortcutPresets::current();
    preset->addItem(tr("Custom"), QString());
    for (const ShortcutPresetInfo &info : ShortcutPresets::all())
        preset->addItem(info.name, info.id);
    preset->setCurrentIndex(std::max(0, preset->findData(currentPreset)));
    presetRow->addWidget(preset, 1);
    v->addLayout(presetRow);
    connect(preset, &QComboBox::activated, host, [this, preset](int index) {
        const QString id = preset->itemData(index).toString();
        if (id.isEmpty())
            return;
        const ShortcutPresetReport rep = ShortcutPresets::apply(id, ActionManager::instance());
        fillShortcutTable();
        if (!rep.conflicts.isEmpty()) {
            QStringList lines;
            for (const QString &c : rep.conflicts) {
                const QStringList parts = c.split(QLatin1Char('|'));
                QAction *lost = ActionManager::instance()->action(parts.value(0));
                QAction *won = ActionManager::instance()->action(parts.value(2));
                lines << tr("%1 (%2) now belongs to %3")
                             .arg(lost ? lost->text().remove(QLatin1Char('&')) : parts.value(0),
                                 parts.value(1),
                                 won ? won->text().remove(QLatin1Char('&')) : parts.value(2));
            }
            QMessageBox::information(this, tr("Shortcut Preset"),
                tr("The preset took over %n shortcut(s) from other commands:", nullptr,
                    int(rep.conflicts.size()))
                    + QStringLiteral("\n\n") + lines.join(QLatin1Char('\n')));
        }
    });

    auto *search = new QLineEdit(host);
    search->setPlaceholderText(tr("Search commands or shortcuts"));
    search->setClearButtonEnabled(true);
    v->addWidget(search);

    m_table = new QTableWidget(0, 3, host);
    m_table->setHorizontalHeaderLabels({ tr("Category"), tr("Command"), tr("Shortcut") });
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_table->verticalHeader()->hide();
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setShowGrid(false);
    m_table->setAlternatingRowColors(true);
    v->addWidget(m_table, 1);

    m_keyEdit = new QKeySequenceEdit(host);
    m_keyEdit->setMaximumSequenceLength(1);
    auto *clear = new QPushButton(tr("Clear"), host);
    auto *resetSel = new QPushButton(tr("Reset Selected"), host);
    auto *resetAll = new QPushButton(tr("Reset All"), host);
    auto *exp = new QPushButton(tr("Export..."), host);
    auto *imp = new QPushButton(tr("Import..."), host);
    auto *edit = new QHBoxLayout;
    edit->addWidget(new QLabel(tr("Shortcut:"), host));
    edit->addWidget(m_keyEdit, 1);
    edit->addWidget(clear);
    edit->addWidget(resetSel);
    v->addLayout(edit);
    auto *bulk = new QHBoxLayout;
    bulk->addWidget(resetAll);
    bulk->addStretch();
    bulk->addWidget(exp);
    bulk->addWidget(imp);
    v->addLayout(bulk);

    fillShortcutTable();

    connect(search, &QLineEdit::textChanged, host, [this](const QString &t) { filterShortcuts(t); });
    connect(m_table, &QTableWidget::itemSelectionChanged, host, [this]() {
        const QString id = selectedCommandId();
        QAction *a = id.isEmpty() ? nullptr : ActionManager::instance()->action(id);
        m_loading = true;
        m_keyEdit->setKeySequence(a ? a->shortcut() : QKeySequence());
        m_keyEdit->setEnabled(a != nullptr);
        m_loading = false;
    });
    connect(m_keyEdit, &QKeySequenceEdit::editingFinished, host, [this]() { assignFromEditor(); });
    connect(clear, &QPushButton::clicked, host, [this]() {
        const QString id = selectedCommandId();
        if (id.isEmpty())
            return;
        ActionManager::instance()->setShortcut(id, QKeySequence());
        m_loading = true;
        m_keyEdit->clear();
        m_loading = false;
        refreshShortcutCell(id);
    });
    connect(resetSel, &QPushButton::clicked, host, [this]() {
        const QString id = selectedCommandId();
        if (id.isEmpty())
            return;
        ActionManager::instance()->resetShortcut(id);
        if (QAction *a = ActionManager::instance()->action(id)) {
            m_loading = true;
            m_keyEdit->setKeySequence(a->shortcut());
            m_loading = false;
        }
        refreshShortcutCell(id);
    });
    connect(resetAll, &QPushButton::clicked, host, [this]() {
        if (QMessageBox::question(this, tr("Reset All Shortcuts"),
                tr("Restore every keyboard shortcut to its default?"))
            != QMessageBox::Yes)
            return;
        ActionManager::instance()->resetAll();
        fillShortcutTable();
    });
    connect(exp, &QPushButton::clicked, host, [this]() {
        const QString path = QFileDialog::getSaveFileName(this, tr("Export Shortcuts"),
            QDir::home().filePath(QStringLiteral("widerpro-shortcuts.json")),
            tr("JSON (*.json)"));
        if (!path.isEmpty() && !exportShortcuts(path))
            QMessageBox::warning(this, tr("Export Shortcuts"), tr("Could not write the file."));
    });
    connect(imp, &QPushButton::clicked, host, [this]() {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Import Shortcuts"), QDir::homePath(), tr("JSON (*.json)"));
        if (path.isEmpty())
            return;
        if (importShortcuts(path) < 0)
            QMessageBox::warning(this, tr("Import Shortcuts"), tr("Could not read the file."));
        fillShortcutTable();
    });
    return pageWrapper(host, tr("Keyboard Shortcuts"));
}

void PreferencesDialog::fillShortcutTable()
{
    const QList<ActionManager::Info> all = ActionManager::instance()->all();
    m_table->setRowCount(0);
    m_table->setRowCount(int(all.size()));
    int row = 0;
    for (const ActionManager::Info &i : all) {
        auto *name = new QTableWidgetItem(plainText(i.action->text()));
        name->setData(Qt::UserRole, i.id);
        name->setToolTip(i.id);
        m_table->setItem(row, 0, new QTableWidgetItem(i.category));
        m_table->setItem(row, 1, name);
        m_table->setItem(row, 2,
            new QTableWidgetItem(i.action->shortcut().toString(QKeySequence::NativeText)));
        ++row;
    }
    m_keyEdit->setEnabled(false);
}

void PreferencesDialog::filterShortcuts(const QString &text)
{
    const QString t = text.trimmed();
    for (int r = 0; r < m_table->rowCount(); ++r) {
        bool match = t.isEmpty();
        for (int c = 0; c < 3 && !match; ++c)
            match = m_table->item(r, c)->text().contains(t, Qt::CaseInsensitive);
        m_table->setRowHidden(r, !match);
    }
}

QString PreferencesDialog::selectedCommandId() const
{
    if (!m_table)
        return {};
    const int row = m_table->currentRow();
    if (row < 0 || !m_table->item(row, 1))
        return {};
    return m_table->item(row, 1)->data(Qt::UserRole).toString();
}

void PreferencesDialog::refreshShortcutCell(const QString &id)
{
    for (int r = 0; r < m_table->rowCount(); ++r) {
        if (m_table->item(r, 1)->data(Qt::UserRole).toString() != id)
            continue;
        if (QAction *a = ActionManager::instance()->action(id))
            m_table->item(r, 2)->setText(a->shortcut().toString(QKeySequence::NativeText));
    }
}

void PreferencesDialog::assignFromEditor()
{
    if (m_loading)
        return;
    const QString id = selectedCommandId();
    if (id.isEmpty())
        return;
    ActionManager *am = ActionManager::instance();
    const QKeySequence seq = m_keyEdit->keySequence();
    const QString other = am->conflict(seq, id);
    bool reassign = false;
    if (!other.isEmpty()) {
        const QAction *oa = am->action(other);
        const auto answer = QMessageBox::question(this, tr("Shortcut Conflict"),
            tr("\"%1\" is already used by \"%2\". Reassign it?")
                .arg(seq.toString(QKeySequence::NativeText), oa ? plainText(oa->text()) : other));
        if (answer != QMessageBox::Yes) {
            if (QAction *a = am->action(id)) {
                m_loading = true;
                m_keyEdit->setKeySequence(a->shortcut());
                m_loading = false;
            }
            return;
        }
        reassign = true;
    }
    if (assignShortcut(id, seq, reassign)) {
        refreshShortcutCell(id);
        if (!other.isEmpty())
            refreshShortcutCell(other);
    }
}

} // namespace wp

WP_REGISTER_COMMAND({ "edit.preferences", QT_TRANSLATE_NOOP("wp::Commands", "&Preferences..."),
    "Edit", 900, "Ctrl+U",
    [](const wp::AppContext &ctx) {
        wp::PreferencesDialog dlg(ctx.window);
        dlg.exec();
    },
    {}, {}, "actions/settings" })
