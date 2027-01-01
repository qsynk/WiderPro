#include "panels/brushes/BrushSettingsDialog.h"

#include "widgets/kit/Kit.h"
#include "widgets/kit/Panel.h"

#include <QImageReader>
#include <QShowEvent>

#include "app/CommandRegistry.h"
#include "app/Theme.h"
#include "core/BrushLibrary.h"
#include "render/brush/BrushPreview.h"
#include "tools/ToolManager.h"
#include "widgets/OptionsForm.h"
#include "widgets/ResponseCurveEditor.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QIcon>
#include <QToolButton>
#include <QPainterPath>
#include <QPainter>
#include <QScrollArea>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

namespace {

    constexpr int kMaxImageSide = 512;
    constexpr int kPreviewHeight = 96;

    // Any image to a grayscale tile/tip (white = paint). Images with
    // transparency use their alpha as the shape.
    // Loads an image file for use as a tip or texture, refusing absurd dimensions before decoding.
    QImage readImageCapped(const QString &path)
    {
        QImageReader reader(path);
        const QSize size = reader.size();
        if (size.isValid() && qint64(size.width()) * size.height() > 64LL * 1024 * 1024)
            return {};
        return reader.read();
    }

    QImage toGrayImage(const QImage &src)
    {
        if (src.isNull())
            return {};
        QImage img = src;
        if (std::max(img.width(), img.height()) > kMaxImageSide)
            img = img.scaled(kMaxImageSide, kMaxImageSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        if (img.hasAlphaChannel()) {
            const QImage argb = img.convertToFormat(QImage::Format_ARGB32);
            bool translucent = false;
            for (int y = 0; y < argb.height() && !translucent; ++y) {
                const auto *row = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
                for (int x = 0; x < argb.width(); ++x)
                    if (qAlpha(row[x]) < 255) {
                        translucent = true;
                        break;
                    }
            }
            if (translucent) {
                QImage out(argb.size(), QImage::Format_Grayscale8);
                for (int y = 0; y < argb.height(); ++y) {
                    const auto *row = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
                    uchar *o = out.scanLine(y);
                    for (int x = 0; x < argb.width(); ++x)
                        o[x] = uchar(qAlpha(row[x]));
                }
                return out;
            }
        }
        return img.convertToFormat(QImage::Format_Grayscale8);
    }

    // The distinct paper grains the built-in presets use.
    struct Grain {
        QString name;
        QImage image;
    };
    const QVector<Grain> &builtinGrains()
    {
        static const QVector<Grain> grains = [] {
            QVector<Grain> out;
            for (const BrushPreset &p : builtinBrushPresets()) {
                if (p.texture.isNull())
                    continue;
                bool known = false;
                for (const Grain &g : out)
                    known = known || g.image == p.texture.image;
                if (!known)
                    out.push_back({ QCoreApplication::translate("wp::Brush", p.name.toUtf8().constData()),
                        p.texture.image });
            }
            return out;
        }();
        return grains;
    }

    constexpr PenInput kAngleInputs[] = { PenInput::None, PenInput::StrokeDirection,
        PenInput::TiltDirection, PenInput::Rotation };

    QPointer<BrushSettingsDialog> &singleton()
    {
        static QPointer<BrushSettingsDialog> d;
        return d;
    }

} // namespace

BrushSettingsDialog::BrushSettingsDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Brush Settings"));
    setModal(false);
    resize(760, 640);
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(150);
    connect(&m_debounce, &QTimer::timeout, this, [this] { flush(); });
    build();

    auto *lib = BrushLibrary::instance();
    connect(lib, &BrushLibrary::presetChanged, this, [this](const QString &id) {
        if (id == m_preset.id && !m_selfUpdate && !m_pending)
            setPresetId(id);
    });
    connect(lib, &BrushLibrary::presetsChanged, this, [this] {
        if (m_pending)
            return;
        if (BrushLibrary::instance()->preset(m_preset.id))
            setPresetId(m_preset.id);
        else
            updateButtons();
    });
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, [this] {
        if (isVisible())
            updatePreview();
        else
            m_previewStale = true; // Re-rendered when shown
    });
}

BrushSettingsDialog::~BrushSettingsDialog()
{
    // Pending edits are still written out, but nothing may call back into this half
    // destroyed dialog (library signals, theme changes) while that happens.
    disconnect(BrushLibrary::instance(), nullptr, this, nullptr);
    disconnect(ThemeNotifier::instance(), nullptr, this, nullptr);
    m_debounce.stop();
    flush();
}

void BrushSettingsDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    // The preview spans the window, whose width is only known now.
    if (layout())
        layout()->activate();
    updatePreview();
}

OptionsForm *BrushSettingsDialog::addPage(const QString &title)
{
    auto *form = new OptionsForm;
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(form);
    m_categories->addItem(title);
    m_pages->addWidget(scroll);
    return form;
}

SliderSpin *BrushSettingsDialog::addNumber(OptionsForm *form, const QString &name,
    const QString &label, double min, double max, int decimals, const QString &suffix, Getter get,
    Setter set)
{
    SliderSpin *s = form->addSlider(
        label, min, max, get(m_preset), decimals,
        [this, set](double v) {
            if (m_loading)
                return;
            set(m_preset, v);
            edited();
        },
        suffix);
    s->setObjectName(name);
    m_loaders.push_back([this, s, get] { s->setValue(get(m_preset)); });
    return s;
}

void BrushSettingsDialog::addCheckRow(OptionsForm *form, const QString &name, const QString &label,
    std::function<bool(const BrushPreset &)> get, std::function<void(BrushPreset &, bool)> set)
{
    QCheckBox *c = form->addCheck(label, get(m_preset), [this, set](bool v) {
        if (m_loading)
            return;
        set(m_preset, v);
        edited();
    });
    c->setObjectName(name);
    m_loaders.push_back([this, c, get] {
        QSignalBlocker b(c);
        c->setChecked(get(m_preset));
    });
}

void BrushSettingsDialog::addComboRow(OptionsForm *form, const QString &name, const QString &label,
    const QStringList &items, std::function<int(const BrushPreset &)> get,
    std::function<void(BrushPreset &, int)> set)
{
    QComboBox *c = form->addCombo(label, items, get(m_preset), [this, set](int v) {
        if (m_loading)
            return;
        set(m_preset, v);
        edited();
    });
    c->setObjectName(name);
    m_loaders.push_back([this, c, get] {
        QSignalBlocker b(c);
        c->setCurrentIndex(get(m_preset));
    });
}

// A small picture of a response curve, for the button that opens it.
static QIcon curveIcon(const ResponseCurve &curve, bool on)
{
    const int side = kit::px(18);
    QPixmap pm(side * 2, side * 2);
    pm.setDevicePixelRatio(2);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPainterPath path;
    for (int i = 0; i <= 16; ++i) {
        const double x = i / 16.0;
        const QPointF at(2 + x * (side - 4), side - 2 - std::clamp(curve.map(x), 0.0, 1.0) * (side - 4));
        if (i == 0)
            path.moveTo(at);
        else
            path.lineTo(at);
    }
    p.setPen(QPen(on ? Theme::colors().accent : Theme::colors().textDim, 1.6));
    p.drawPath(path);
    return QIcon(pm);
}

void BrushSettingsDialog::addDynamic(
    OptionsForm *form, const QString &name, const QString &label, DynRef ref)
{
    auto *host = new QWidget;
    auto *h = new QHBoxLayout(host);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(6);
    auto *input = new kit::Choice(QString(), host);
    input->setObjectName(name + QStringLiteral("Input"));
    for (int i = 0; i <= int(PenInput::Fade); ++i)
        input->addItem(penInputName(PenInput(i)), i);
    auto *open = new QToolButton(host);
    open->setObjectName(name + QStringLiteral("Open"));
    open->setText(tr("Curve"));
    open->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    open->setToolTip(tr("How strongly the pen changes it, and the smallest value"));
    h->addWidget(input, 1);
    h->addWidget(open);
    form->addWidget(label, host);

    // The curve and the minimum live in a card beside the button.
    auto *card = new kit::Card(this);
    auto *content = new QWidget;
    auto *v = new QVBoxLayout(content);
    v->setContentsMargins(kit::px(10), kit::px(10), kit::px(10), kit::px(10));
    v->setSpacing(kit::px(6));
    v->addWidget(new QLabel(label, content));
    auto *curve = new ResponseCurveEditor(content);
    curve->setObjectName(name + QStringLiteral("Curve"));
    curve->setFixedSize(kit::px(220), kit::px(170));
    v->addWidget(curve);
    auto *min = new SliderSpin(0, 1, 0, 2, content);
    min->setObjectName(name + QStringLiteral("Min"));
    v->addWidget(new QLabel(tr("Smallest value"), content));
    v->addWidget(min);
    card->setContent(content);
    card->hide();
    connect(open, &QToolButton::clicked, card, [card, open] {
        if (card->isVisible())
            card->dismiss();
        else
            card->openAt(open, Qt::BottomEdge);
    });

    auto sync = [this, ref, curve, min, open] {
        const BrushDynamic &d = ref(m_preset);
        open->setEnabled(d.enabled());
        curve->setEnabled(d.enabled());
        min->setEnabled(d.enabled());
        open->setIcon(curveIcon(d.curve, d.enabled()));
    };
    connect(input, &QComboBox::currentIndexChanged, this, [this, ref, input, sync] {
        if (m_loading)
            return;
        ref(m_preset).input = PenInput(input->currentData().toInt());
        sync();
        edited();
    });
    connect(curve, &ResponseCurveEditor::curveChanged, this, [this, ref, open](const ResponseCurve &c) {
        if (m_loading)
            return;
        ref(m_preset).curve = c;
        open->setIcon(curveIcon(c, true));
        edited();
    });
    connect(min, &SliderSpin::valueChanged, this, [this, ref](double v) {
        if (m_loading)
            return;
        ref(m_preset).minimum = v;
        edited();
    });
    m_loaders.push_back([this, ref, input, curve, min, sync] {
        const BrushDynamic &d = ref(m_preset);
        QSignalBlocker b(input);
        input->setCurrentIndex(input->findData(int(d.input)));
        curve->setCurve(d.curve);
        min->setValue(d.minimum);
        sync();
    });
}

void BrushSettingsDialog::build()
{
    auto *root = new QVBoxLayout(this);
    m_previewLabel = new QLabel(this);
    m_previewLabel->setObjectName(QStringLiteral("preview"));
    m_previewLabel->setFixedHeight(kPreviewHeight);
    m_previewLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_previewLabel->setAutoFillBackground(true);
    root->addWidget(m_previewLabel);
    m_title = new QLabel(this);
    m_title->setStyleSheet(QStringLiteral("font-weight: 600;"));
    root->addWidget(m_title);

    auto *body = new QHBoxLayout;
    m_categories = new QListWidget(this);
    m_categories->setFixedWidth(150);
    m_pages = new QStackedWidget(this);
    m_categories->setObjectName(QStringLiteral("sections"));
    m_categories->setItemDelegate(new kit::RowDelegate(m_categories));
    m_categories->setFrameShape(QFrame::NoFrame);
    body->addWidget(m_categories);
    body->addWidget(m_pages, 1);
    root->addLayout(body, 1);

    const QStringList inputsNames = [] {
        QStringList l;
        for (PenInput i : kAngleInputs)
            l << penInputName(i);
        return l;
    }();

    // Tip
    OptionsForm *f = addPage(tr("Tip"));
    f->addSection(tr("Tip shape"));
    addComboRow(f, QStringLiteral("tipShape"), tr("Shape"), { tr("Round"), tr("Image") },
        [](const BrushPreset &p) { return int(p.tip.shape); },
        [this](BrushPreset &p, int v) {
            p.tip.shape = BrushTip::Shape(v);
            if (m_tipImageRow)
                m_tipImageRow->setVisible(v == int(BrushTip::Shape::Image));
        });
    m_tipImageRow = new QWidget;
    {
        auto *h = new QHBoxLayout(m_tipImageRow);
        h->setContentsMargins(0, 0, 0, 0);
        h->addWidget(new QLabel(tr("Tip image"), m_tipImageRow));
        m_tipThumb = new QLabel(m_tipImageRow);
        m_tipThumb->setFixedSize(48, 48);
        m_tipThumb->setStyleSheet(QStringLiteral("background: #808080;"));
        auto *b = new QPushButton(tr("Import image..."), m_tipImageRow);
        b->setObjectName(QStringLiteral("importTip"));
        connect(b, &QPushButton::clicked, this, [this] { importTip(); });
        h->addWidget(m_tipThumb);
        h->addWidget(b);
        h->addStretch();
    }
    f->addFullWidthWidget(m_tipImageRow);
    addNumber(f, QStringLiteral("hardness"), tr("Hardness"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.tip.hardness; },
        [](BrushPreset &p, double v) { p.tip.hardness = v; });
    addNumber(f, QStringLiteral("roundness"), tr("Roundness"), 0.05, 1, 2, {},
        [](const BrushPreset &p) { return p.tip.roundness; },
        [](BrushPreset &p, double v) { p.tip.roundness = v; });
    addNumber(f, QStringLiteral("angle"), tr("Angle"), -180, 180, 0, QString::fromUtf8("\xC2\xB0"),
        [](const BrushPreset &p) { return p.tip.angle; },
        [](BrushPreset &p, double v) { p.tip.angle = v; });
    addComboRow(f, QStringLiteral("angleFollows"), tr("Angle follows"), inputsNames,
        [](const BrushPreset &p) {
            for (int i = 0; i < 4; ++i)
                if (kAngleInputs[i] == p.tip.angleInput)
                    return i;
            return 0;
        },
        [](BrushPreset &p, int v) { p.tip.angleInput = kAngleInputs[std::clamp(v, 0, 3)]; });
    addNumber(f, QStringLiteral("angleJitter"), tr("Angle jitter"), 0, 180, 0,
        QString::fromUtf8("\xC2\xB0"), [](const BrushPreset &p) { return p.tip.angleJitter; },
        [](BrushPreset &p, double v) { p.tip.angleJitter = v; });
    f->addSection(tr("Roundness by pen"));
    addDynamic(f, QStringLiteral("roundnessDyn"), tr("Roundness follows"),
        [](BrushPreset &p) -> BrushDynamic & { return p.tip.roundnessDynamic; });
    f->addStretch();

    // Size
    f = addPage(tr("Size"));
    addNumber(f, QStringLiteral("size"), tr("Size"), 0.5, 500, 1, tr(" px"),
        [](const BrushPreset &p) { return p.size; }, [](BrushPreset &p, double v) { p.size = v; });
    addNumber(f, QStringLiteral("taperStart"), tr("Start taper"), 0, 200, 1, tr(" px"),
        [](const BrushPreset &p) { return p.taperStart; },
        [](BrushPreset &p, double v) { p.taperStart = v; });
    addNumber(f, QStringLiteral("taperEnd"), tr("End taper"), 0, 200, 1, tr(" px"),
        [](const BrushPreset &p) { return p.taperEnd; },
        [](BrushPreset &p, double v) { p.taperEnd = v; });
    f->addSection(tr("Size by pen"));
    addDynamic(f, QStringLiteral("sizeDyn"), tr("Size follows"),
        [](BrushPreset &p) -> BrushDynamic & { return p.sizeDynamic; });
    f->addStretch();

    // Ink
    f = addPage(tr("Ink"));
    addNumber(f, QStringLiteral("opacity"), tr("Opacity"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.opacity; },
        [](BrushPreset &p, double v) { p.opacity = v; });
    addDynamic(f, QStringLiteral("opacityDyn"), tr("Opacity follows"),
        [](BrushPreset &p) -> BrushDynamic & { return p.opacityDynamic; });
    addNumber(f, QStringLiteral("flow"), tr("Flow"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.flow; }, [](BrushPreset &p, double v) { p.flow = v; });
    addDynamic(f, QStringLiteral("flowDyn"), tr("Flow follows"),
        [](BrushPreset &p) -> BrushDynamic & { return p.flowDynamic; });
    f->addSection(tr("Blending"));
    addComboRow(f, QStringLiteral("blend"), tr("Blend mode"),
        { tr("Normal"), tr("Behind"), tr("Erase"), tr("Smudge"), tr("Blur") },
        [](const BrushPreset &p) { return int(p.blend); },
        [](BrushPreset &p, int v) { p.blend = BrushBlend(v); });
    addNumber(f, QStringLiteral("mixing"), tr("Colour mixing"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.mixing; },
        [](BrushPreset &p, double v) { p.mixing = v; });
    addComboRow(f, QStringLiteral("inkMix"), tr("Mixing method"),
        { tr("Running colour"), tr("Blend"), tr("Smear") },
        [](const BrushPreset &p) { return int(p.inkMix); },
        [](BrushPreset &p, int v) { p.inkMix = InkMixMode(v); });
    addNumber(f, QStringLiteral("paintAmount"), tr("Amount of paint"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.paintAmount; },
        [](BrushPreset &p, double v) { p.paintAmount = v; });
    addNumber(f, QStringLiteral("paintDensity"), tr("Density of paint"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.paintDensity; },
        [](BrushPreset &p, double v) { p.paintDensity = v; });
    addCheckRow(f, QStringLiteral("perceptualMix"), tr("Perceptual mixing (Oklab)"),
        [](const BrushPreset &p) { return p.perceptualMix; },
        [](BrushPreset &p, bool v) { p.perceptualMix = v; });
    f->addNote(tr("Mixing controls apply to Normal brushes with Colour mixing above zero."));
    f->addSection(tr("Colour jitter"));
    addNumber(f, QStringLiteral("hueJitter"), tr("Hue"), 0, 0.5, 2, {},
        [](const BrushPreset &p) { return p.hueJitter; },
        [](BrushPreset &p, double v) { p.hueJitter = v; });
    addNumber(f, QStringLiteral("saturationJitter"), tr("Saturation"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.saturationJitter; },
        [](BrushPreset &p, double v) { p.saturationJitter = v; });
    addNumber(f, QStringLiteral("valueJitter"), tr("Value"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.valueJitter; },
        [](BrushPreset &p, double v) { p.valueJitter = v; });
    f->addStretch();

    // Texture
    f = addPage(tr("Texture"));
    m_textureCombo = new QComboBox;
    m_textureCombo->setObjectName(QStringLiteral("textureGrain"));
    f->addWidget(tr("Grain"), m_textureCombo);
    {
        auto *b = new QPushButton(tr("Import image..."));
        b->setObjectName(QStringLiteral("importTexture"));
        connect(b, &QPushButton::clicked, this, [this] { importTexture(); });
        f->addWidget(QString(), b);
    }
    connect(m_textureCombo, &QComboBox::activated, this, [this](int i) {
        if (m_loading)
            return;
        const auto &grains = builtinGrains();
        if (i == 0)
            m_preset.texture.image = QImage();
        else if (i - 1 < grains.size())
            m_preset.texture.image = grains[i - 1].image;
        else
            return; // "Custom image" label
        edited();
    });
    addNumber(f, QStringLiteral("textureScale"), tr("Scale"), 0.1, 8, 2, {},
        [](const BrushPreset &p) { return p.texture.scale; },
        [](BrushPreset &p, double v) { p.texture.scale = v; });
    addNumber(f, QStringLiteral("textureStrength"), tr("Strength"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.texture.strength; },
        [](BrushPreset &p, double v) { p.texture.strength = v; });
    addCheckRow(f, QStringLiteral("textureInvert"), tr("Invert"),
        [](const BrushPreset &p) { return p.texture.invert; },
        [](BrushPreset &p, bool v) { p.texture.invert = v; });
    f->addSection(tr("Strength by pen"));
    addDynamic(f, QStringLiteral("textureDyn"), tr("Strength follows"),
        [](BrushPreset &p) -> BrushDynamic & { return p.texture.strengthDynamic; });
    f->addStretch();

    // Spacing & scatter
    f = addPage(tr("Spacing & Scatter"));
    addNumber(f, QStringLiteral("spacing"), tr("Spacing"), 0.01, 2, 2, {},
        [](const BrushPreset &p) { return p.spacing; },
        [](BrushPreset &p, double v) { p.spacing = v; });
    addNumber(f, QStringLiteral("scatter"), tr("Scatter"), 0, 2, 2, {},
        [](const BrushPreset &p) { return p.scatter; },
        [](BrushPreset &p, double v) { p.scatter = v; });
    f->addStretch();

    // Stabilizer
    f = addPage(tr("Stabilizer"));
    addComboRow(f, QStringLiteral("stabilizerMode"), tr("Mode"),
        { tr("None"), tr("Average"), tr("Pull string") },
        [](const BrushPreset &p) { return std::clamp(p.stabilizerMode, 0, 2); },
        [](BrushPreset &p, int v) { p.stabilizerMode = v; });
    addNumber(f, QStringLiteral("stabilizerAmount"), tr("Amount"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.stabilizerAmount; },
        [](BrushPreset &p, double v) { p.stabilizerAmount = v; });
    addCheckRow(f, QStringLiteral("stabilizerCatchUp"), tr("Catch up at the end"),
        [](const BrushPreset &p) { return p.stabilizerCatchUp; },
        [](BrushPreset &p, bool v) { p.stabilizerCatchUp = v; });
    addNumber(f, QStringLiteral("smoothing"), tr("Smoothing"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.smoothing; },
        [](BrushPreset &p, double v) { p.smoothing = v; });
    f->addStretch();

    // Other
    f = addPage(tr("Other"));
    addCheckRow(f, QStringLiteral("antialias"), tr("Anti-aliasing"),
        [](const BrushPreset &p) { return p.antialias; },
        [](BrushPreset &p, bool v) { p.antialias = v; });
    addNumber(f, QStringLiteral("velocityRange"), tr("Speed range"), 100, 10000, 0, tr(" px/s"),
        [](const BrushPreset &p) { return p.velocityRange; },
        [](BrushPreset &p, double v) { p.velocityRange = v; });
    addNumber(f, QStringLiteral("fadeLength"), tr("Fade length"), 10, 5000, 0, tr(" px"),
        [](const BrushPreset &p) { return p.fadeLength; },
        [](BrushPreset &p, double v) { p.fadeLength = v; });
    f->addStretch();

    connect(m_categories, &QListWidget::currentRowChanged, m_pages, &QStackedWidget::setCurrentIndex);
    m_categories->setCurrentRow(0);

    auto *buttons = new QHBoxLayout;
    m_saveNew = new QPushButton(tr("Save as new..."), this);
    m_saveNew->setObjectName(QStringLiteral("saveAsNew"));
    m_reset = new QPushButton(tr("Reset to default"), this);
    m_reset->setObjectName(QStringLiteral("resetDefault"));
    auto *close = new QPushButton(tr("Close"), this);
    close->setDefault(true);
    buttons->addWidget(m_saveNew);
    buttons->addWidget(m_reset);
    buttons->addStretch();
    buttons->addWidget(close);
    root->addLayout(buttons);
    connect(m_saveNew, &QPushButton::clicked, this, [this] {
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("Save as new brush"), tr("Name:"),
            QLineEdit::Normal, tr("%1 copy").arg(m_preset.name), &ok);
        if (ok && !name.trimmed().isEmpty())
            saveAsNew(name.trimmed());
    });
    connect(m_reset, &QPushButton::clicked, this, [this] { resetToDefault(); });
    connect(close, &QPushButton::clicked, this, &QDialog::close);
}

void BrushSettingsDialog::rebuildTextureCombo()
{
    QSignalBlocker b(m_textureCombo);
    m_textureCombo->clear();
    m_textureCombo->addItem(tr("None"));
    int sel = m_preset.texture.isNull() ? 0 : -1;
    const auto &grains = builtinGrains();
    for (int i = 0; i < grains.size(); ++i) {
        m_textureCombo->addItem(tr("Paper grain: %1").arg(grains[i].name));
        if (sel < 0 && grains[i].image == m_preset.texture.image)
            sel = i + 1;
    }
    if (sel < 0) {
        m_textureCombo->addItem(tr("Custom image"));
        sel = m_textureCombo->count() - 1;
    }
    m_textureCombo->setCurrentIndex(sel);
}

void BrushSettingsDialog::setPresetId(const QString &id)
{
    if (id != m_preset.id)
        flush();
    const BrushPreset *p = BrushLibrary::instance()->preset(id);
    if (!p) {
        updateButtons();
        return;
    }
    m_preset = *p;
    loadWidgets();
}

void BrushSettingsDialog::loadWidgets()
{
    m_loading = true;
    for (auto &l : m_loaders)
        l();
    rebuildTextureCombo();
    m_tipImageRow->setVisible(m_preset.tip.shape == BrushTip::Shape::Image);
    if (m_preset.tip.image.isNull())
        m_tipThumb->setPixmap({});
    else
        m_tipThumb->setPixmap(QPixmap::fromImage(m_preset.tip.image.scaled(
            48, 48, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    m_loading = false;
    m_title->setText(m_preset.builtin
            ? QCoreApplication::translate("wp::Brush", m_preset.name.toUtf8().constData())
            : m_preset.name);
    setWindowTitle(tr("Brush Settings - %1").arg(m_title->text()));
    updatePreview();
    updateButtons();
}

void BrushSettingsDialog::updateButtons()
{
    auto *lib = BrushLibrary::instance();
    const bool has = lib->preset(m_preset.id) != nullptr;
    m_saveNew->setEnabled(has);
    m_reset->setEnabled(has && lib->isModifiedBuiltin(m_preset.id));
}

void BrushSettingsDialog::updatePreview()
{
    m_previewStale = false;
    const qreal dpr = devicePixelRatioF();
    const int w = qMax(120, m_previewLabel->width() - 8);
    m_previewImage = renderBrushPreview(m_preset, { w, kPreviewHeight - 8 }, Theme::colors().text, dpr);
    ++m_previewRenders;
    QImage shown = m_previewImage;
    shown.setDevicePixelRatio(dpr);
    QPalette pal = m_previewLabel->palette();
    pal.setColor(QPalette::Window, Theme::colors().base);
    m_previewLabel->setPalette(pal);
    m_previewLabel->setAlignment(Qt::AlignCenter);
    m_previewLabel->setPixmap(QPixmap::fromImage(shown));
}

void BrushSettingsDialog::edited()
{
    m_pending = true;
    updatePreview();
    m_debounce.start();
}

void BrushSettingsDialog::flush()
{
    m_debounce.stop();
    if (!m_pending)
        return;
    m_pending = false;
    m_selfUpdate = true;
    BrushLibrary::instance()->updatePreset(m_preset);
    m_selfUpdate = false;
    updateButtons();
}

void BrushSettingsDialog::setTipImage(const QImage &image)
{
    const QImage gray = toGrayImage(image);
    if (gray.isNull())
        return;
    m_preset.tip.image = gray;
    m_preset.tip.shape = BrushTip::Shape::Image;
    edited();
    loadWidgets();
}

void BrushSettingsDialog::setTextureImage(const QImage &image)
{
    const QImage gray = toGrayImage(image);
    if (gray.isNull())
        return;
    m_preset.texture.image = gray;
    edited();
    loadWidgets();
}

void BrushSettingsDialog::importTip()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("Import tip image"), {},
        tr("Images (*.png *.jpg *.jpeg *.bmp *.webp)"));
    if (!path.isEmpty())
        setTipImage(readImageCapped(path));
}

void BrushSettingsDialog::importTexture()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("Import texture image"), {},
        tr("Images (*.png *.jpg *.jpeg *.bmp *.webp)"));
    if (!path.isEmpty())
        setTextureImage(readImageCapped(path));
}

QString BrushSettingsDialog::saveAsNew(const QString &name)
{
    flush();
    auto *lib = BrushLibrary::instance();
    const QString id = lib->addPreset(m_preset.duplicate(name));
    if (!id.isEmpty())
        setPresetId(id);
    return id;
}

bool BrushSettingsDialog::resetToDefault()
{
    m_debounce.stop();
    m_pending = false;
    auto *lib = BrushLibrary::instance();
    if (!lib->isModifiedBuiltin(m_preset.id))
        return false;
    const bool ok = lib->resetPreset(m_preset.id);
    setPresetId(m_preset.id);
    return ok;
}

BrushSettingsDialog *openBrushSettings(QWidget *parent, const QString &presetId)
{
    auto &d = singleton();
    if (!d)
        d = new BrushSettingsDialog(parent);
    if (!presetId.isEmpty())
        d->setPresetId(presetId);
    d->show();
    d->raise();
    d->activateWindow();
    return d;
}

WP_REGISTER_COMMAND({ "brush.editSettings", QT_TRANSLATE_NOOP("wp::Commands", "Brush Settings..."),
    "Drawing", 300, {},
    [](const AppContext &c) {
        const QString toolId = c.tools && c.tools->currentTool()
                && c.tools->currentTool()->id() == QLatin1String("eraser")
            ? QStringLiteral("eraser")
            : QStringLiteral("brush");
        const QString fallback = toolId == QLatin1String("eraser")
            ? QString::fromLatin1(brushgroup::Eraser)
            : QString::fromLatin1(brushgroup::Pen);
        openBrushSettings(c.window, BrushLibrary::instance()->currentPresetId(toolId, fallback));
    },
    {}, {}, "brushes/settings" })

} // namespace wp
