#include "app/dialogs/SceneSettingsDialog.h"

#include "app/CommandRegistry.h"
#include "core/Document.h"

#include <QCoreApplication>
#include <QMainWindow>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

struct Preset {
    const char *name;
    int w, h;
};
const Preset kPresets[] = {
    { QT_TRANSLATE_NOOP("wp::SceneSettings", "HD 1920 x 1080"), 1920, 1080 },
    { QT_TRANSLATE_NOOP("wp::SceneSettings", "4K UHD 3840 x 2160"), 3840, 2160 },
    { QT_TRANSLATE_NOOP("wp::SceneSettings", "HD 720 1280 x 720"), 1280, 720 },
    { QT_TRANSLATE_NOOP("wp::SceneSettings", "Square 1080 x 1080"), 1080, 1080 },
    { QT_TRANSLATE_NOOP("wp::SceneSettings", "Vertical 1080 x 1920"), 1080, 1920 },
};
constexpr int kPresetCount = int(sizeof(kPresets) / sizeof(kPresets[0]));
constexpr double kRates[] = { 12, 15, 23.976, 24, 25, 29.97, 30, 48, 50, 60 };

} // namespace

QString SceneSettingsDialog::presetName(int index)
{
    if (index >= 0 && index < kPresetCount)
        return QCoreApplication::translate("wp::SceneSettings", kPresets[index].name);
    return QCoreApplication::translate("wp::SceneSettings", "Custom");
}

SceneSettingsDialog::SceneSettingsDialog(Document *doc, QWidget *parent)
    : QDialog(parent)
    , m_doc(doc)
{
    setWindowTitle(tr("Scene Settings"));
    setMinimumWidth(380);

    m_name = new QLineEdit(this);
    m_preset = new QComboBox(this);
    for (int i = 0; i <= kPresetCount; ++i)
        m_preset->addItem(presetName(i));
    m_width = new QSpinBox(this);
    m_width->setRange(16, 16384);
    m_width->setSuffix(tr(" px"));
    m_height = new QSpinBox(this);
    m_height->setRange(16, 16384);
    m_height->setSuffix(tr(" px"));
    m_lock = new QCheckBox(tr("Lock aspect ratio"), this);
    m_fps = new QComboBox(this);
    m_fps->setEditable(true);
    for (double r : kRates)
        m_fps->addItem(QLocale().toString(r, 'g', 5), r);
    m_frames = new QSpinBox(this);
    m_frames->setRange(1, 100000);
    m_frames->setSuffix(tr(" frames"));
    m_seconds = new QLabel(this);
    m_seconds->setProperty("dim", true);
    m_bgButton = new QPushButton(this);
    m_bgButton->setFixedWidth(90);

    auto *form = new QFormLayout;
    form->setHorizontalSpacing(12);
    form->addRow(tr("Name"), m_name);
    form->addRow(tr("Resolution"), m_preset);
    auto *sizeRow = new QHBoxLayout;
    sizeRow->addWidget(m_width);
    sizeRow->addWidget(new QLabel(QStringLiteral("×"), this));
    sizeRow->addWidget(m_height);
    form->addRow(QString(), sizeRow);
    form->addRow(QString(), m_lock);
    form->addRow(tr("Frame rate"), m_fps);
    auto *lenRow = new QHBoxLayout;
    lenRow->addWidget(m_frames);
    lenRow->addWidget(m_seconds, 1);
    form->addRow(tr("Length"), lenRow);
    m_lengthLock = new QCheckBox(tr("Lock the length"), this);
    m_lengthLock->setToolTip(
        tr("For a cut whose length is fixed: nothing makes it longer or shorter."));
    form->addRow(QString(), m_lengthLock);
    connect(m_lengthLock, &QCheckBox::toggled, m_frames, &QWidget::setDisabled);
    form->addRow(tr("Background"), m_bgButton);

    // What does not move has no rate and no length.
    if (doc->scene().kind != ProjectKind::Animation) {
        form->setRowVisible(m_fps, false);
        form->setRowVisible(lenRow, false);
    }

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, [this]() {
        apply();
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(16, 16, 16, 12);
    root->addLayout(form);
    root->addStretch();
    root->addWidget(buttons);

    connect(m_preset, &QComboBox::activated, this, [this](int i) { presetChanged(i); });
    connect(m_width, &QSpinBox::valueChanged, this, [this]() { sizeEdited(true); });
    connect(m_height, &QSpinBox::valueChanged, this, [this]() { sizeEdited(false); });
    connect(m_frames, &QSpinBox::valueChanged, this, [this]() { updateSeconds(); });
    connect(m_fps, &QComboBox::editTextChanged, this, [this]() { updateSeconds(); });
    connect(m_bgButton, &QPushButton::clicked, this, [this]() {
        const QColor c = QColorDialog::getColor(m_background, this, tr("Background Colour"));
        if (c.isValid())
            setBackground(c);
    });
    load();
}

void SceneSettingsDialog::load()
{
    const Scene &s = m_doc->scene();
    setValues(s.name, s.width, s.height, s.fps, s.frameCount, s.backgroundColor);
    m_lengthLock->setChecked(s.cut.lengthLocked);
}

void SceneSettingsDialog::setValues(const QString &name, int width, int height, double fps,
    int frames, const QColor &background)
{
    m_updating = true;
    m_name->setText(name);
    m_width->setValue(width);
    m_height->setValue(height);
    m_aspect = height > 0 ? double(width) / height : 1.0;
    m_frames->setValue(frames);
    setFpsText(fps);
    m_updating = false;
    setBackground(background);
    updatePresetFromSize();
    updateSeconds();
}

void SceneSettingsDialog::setFpsText(double fps)
{
    m_fps->setEditText(QLocale().toString(fps, 'g', 6));
}

void SceneSettingsDialog::setBackground(const QColor &c)
{
    m_background = c;
    const QColor text = c.lightness() > 128 ? Qt::black : Qt::white;
    m_bgButton->setText(c.name().toUpper());
    m_bgButton->setStyleSheet(QStringLiteral("background:%1;color:%2;").arg(c.name(), text.name()));
}

int SceneSettingsDialog::widthValue() const { return m_width->value(); }
int SceneSettingsDialog::heightValue() const { return m_height->value(); }
int SceneSettingsDialog::frameCountValue() const { return m_frames->value(); }

double SceneSettingsDialog::fpsValue() const
{
    bool ok = false;
    double v = QLocale().toDouble(m_fps->currentText().trimmed(), &ok);
    if (!ok)
        v = m_fps->currentText().trimmed().toDouble(&ok);
    if (!ok || v <= 0)
        return m_doc->scene().fps;
    return std::clamp(v, 1.0, 240.0);
}

void SceneSettingsDialog::setAspectLocked(bool locked)
{
    m_lock->setChecked(locked);
}

void SceneSettingsDialog::presetChanged(int index)
{
    if (index < 0 || index >= kPresetCount)
        return;
    m_updating = true;
    m_width->setValue(kPresets[index].w);
    m_height->setValue(kPresets[index].h);
    m_aspect = double(kPresets[index].w) / kPresets[index].h;
    m_updating = false;
}

void SceneSettingsDialog::sizeEdited(bool widthChanged)
{
    if (m_updating)
        return;
    if (m_lock->isChecked() && m_aspect > 0) {
        m_updating = true;
        if (widthChanged)
            m_height->setValue(std::max(16, int(std::lround(m_width->value() / m_aspect))));
        else
            m_width->setValue(std::max(16, int(std::lround(m_height->value() * m_aspect))));
        m_updating = false;
    } else if (m_height->value() > 0) {
        m_aspect = double(m_width->value()) / m_height->value();
    }
    updatePresetFromSize();
}

void SceneSettingsDialog::updatePresetFromSize()
{
    int idx = kPresetCount; // Custom
    for (int i = 0; i < kPresetCount; ++i)
        if (kPresets[i].w == m_width->value() && kPresets[i].h == m_height->value())
            idx = i;
    m_preset->setCurrentIndex(idx);
}

void SceneSettingsDialog::updateSeconds()
{
    const double secs = m_frames->value() / fpsValue();
    m_seconds->setText(tr("= %1 s").arg(QLocale().toString(secs, 'f', 2)));
}

void SceneSettingsDialog::apply()
{
    Scene &s = m_doc->scene();
    const QString name = m_name->text().trimmed();
    const bool nameChanged = name != s.name;
    const bool settingsChanged = s.width != m_width->value() || s.height != m_height->value()
        || std::abs(s.fps - fpsValue()) > 1e-9 || s.frameCount != m_frames->value()
        || s.backgroundColor != m_background;
    const bool locked = m_lengthLock->isChecked();
    const auto setLock = [this](bool on) {
        CutInfo cut = m_doc->scene().cut;
        cut.lengthLocked = on;
        m_doc->setCutInfo(cut);
    };
    // Unlocked before the change, locked after it.
    if (!locked && s.cut.lengthLocked)
        setLock(false);
    if (settingsChanged)
        m_doc->setSceneSettings(
            m_width->value(), m_height->value(), fpsValue(), m_frames->value(), m_background);
    if (locked && !m_doc->scene().cut.lengthLocked)
        setLock(true);
    if (nameChanged) {
        s.name = name;
        m_doc->notifySceneSettingsChanged();
    }
}

} // namespace wp

// ---- Commands ----------------------------------------------------------------

WP_REGISTER_COMMAND({ "scene.settings",
    QT_TRANSLATE_NOOP("wp::Commands", "Scene &Settings..."), "Scene", 100, "Ctrl+Shift+U",
    [](const wp::AppContext &ctx) {
        wp::SceneSettingsDialog dlg(ctx.doc, ctx.window);
        dlg.exec();
    },
    {}, {}, "actions/settings" })

WP_REGISTER_COMMAND({ "scene.resetCamera", QT_TRANSLATE_NOOP("wp::Commands", "Reset &Camera"),
    "Scene", 200, {},
    [](const wp::AppContext &ctx) {
        ctx.doc->modifyCamera(QObject::tr("Reset Camera"),
            [](wp::LayerTransform &t) { t = wp::LayerTransform(); });
    },
    {}, {}, "actions/camera" })

WP_REGISTER_COMMAND({ "scene.cameraKey",
    QT_TRANSLATE_NOOP("wp::Commands", "Insert Camera &Keyframe"), "Scene", 210, {},
    [](const wp::AppContext &ctx) {
        const int frame = ctx.doc->currentFrame();
        ctx.doc->modifyCamera(
            QObject::tr("Camera Keyframe"), [frame](wp::LayerTransform &t) { t.keyAll(frame); });
    },
    {}, {}, "actions/keyframe" })
