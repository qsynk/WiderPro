#include "panels/brushes/BrushStudio.h"

#include "app/CommandRegistry.h"
#include "app/Theme.h"
#include "core/BrushLibrary.h"
#include "core/BrushShapes.h"
#include "core/Document.h"
#include "panels/brushes/ShapeEditor.h"
#include "panels/brushes/TestPad.h"
#include "render/brush/BrushPreview.h"
#include "render/brush/RasterBrushStroke.h"
#include "tools/ToolManager.h"
#include "widgets/OptionsForm.h"
#include "widgets/ResponseCurveEditor.h"
#include "widgets/kit/Kit.h"
#include "widgets/kit/Panel.h"

#include <QColorDialog>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QImageReader>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

    constexpr double kPi = 3.14159265358979323846;

    constexpr PenInput kAngleInputs[] = { PenInput::None, PenInput::StrokeDirection,
        PenInput::TiltDirection, PenInput::Rotation };

    QPointer<BrushStudio> &singleton()
    {
        static QPointer<BrushStudio> d;
        return d;
    }

    QString shownName(const BrushPreset &p)
    {
        return p.builtin ? QCoreApplication::translate("wp::Brush", p.name.toUtf8().constData()) : p.name;
    }

    // Grey (white = paint) as black on white, for thumbnails.
    QPixmap onPaper(const QImage &gray, int side, qreal dpr)
    {
        const int px = std::max(1, int(side * dpr));
        QImage out(px, px, QImage::Format_RGB32);
        out.fill(Qt::white);
        if (!gray.isNull()) {
            QImage g = gray.convertToFormat(QImage::Format_Grayscale8)
                           .scaled(px, px, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            g.invertPixels();
            QPainter p(&out);
            p.drawImage((px - g.width()) / 2, (px - g.height()) / 2, g);
        }
        out.setDevicePixelRatio(dpr);
        return QPixmap::fromImage(out);
    }

    // A small picture of a response curve, for the button that opens it.
    QIcon curveIcon(const ResponseCurve &curve, bool on)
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

} // namespace

BrushStudio::BrushStudio(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Brush studio"));
    setModal(false);
    resize(kit::px(960), kit::px(660));
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(150);
    connect(&m_debounce, &QTimer::timeout, this, [this] { flush(); });
    build();

    auto *lib = BrushLibrary::instance();
    connect(lib, &BrushLibrary::presetChanged, this, [this](const QString &id) {
        if (id == m_preset.id && !m_selfUpdate && !m_pending) {
            if (const BrushPreset *p = BrushLibrary::instance()->preset(id)) {
                m_preset = *p;
                loadWidgets();
            }
        }
    });
    connect(lib, &BrushLibrary::presetsChanged, this, [this] { updateButtons(); });
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, [this] {
        if (isVisible())
            updatePictures();
    });
}

BrushStudio::~BrushStudio()
{
    // Pending edits are still written out, but nothing may call back into this
    // half destroyed window while that happens.
    disconnect(BrushLibrary::instance(), nullptr, this, nullptr);
    disconnect(ThemeNotifier::instance(), nullptr, this, nullptr);
    m_debounce.stop();
    flush();
}

void BrushStudio::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    if (layout())
        layout()->activate();
    updatePictures();
}

void BrushStudio::reject()
{
    if (m_views->currentWidget() == m_editor) {
        m_views->setCurrentIndex(0); // Escape leaves the sheet first
        return;
    }
    putBack();
}

void BrushStudio::setDocument(Document *doc)
{
    m_doc = doc;
    m_editor->setDocument(doc);
}

void BrushStudio::showSection(Section section) { m_sections->setCurrentRow(int(section)); }

void BrushStudio::setPresetId(const QString &id, bool isNew)
{
    if (id != m_preset.id)
        flush();
    const BrushPreset *p = BrushLibrary::instance()->preset(id);
    if (!p) {
        updateButtons();
        return;
    }
    m_original = *p;
    m_isNew = isNew;
    m_wasModified = BrushLibrary::instance()->isModifiedBuiltin(id);
    m_shapeIndex = 0;
    m_views->setCurrentIndex(0);
    load(*p);
    if (m_pad)
        m_pad->clear();
}

void BrushStudio::load(const BrushPreset &preset)
{
    m_preset = preset;
    loadWidgets();
}

void BrushStudio::flush()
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

void BrushStudio::keep()
{
    flush();
    m_original = m_preset;
    m_isNew = false;
    m_wasModified = BrushLibrary::instance()->isModifiedBuiltin(m_preset.id);
    hide();
}

void BrushStudio::putBack()
{
    m_debounce.stop();
    m_pending = false;
    auto *lib = BrushLibrary::instance();
    const BrushPreset *now = lib->preset(m_original.id);
    if (now) {
        m_selfUpdate = true;
        if (m_isNew) {
            lib->removePreset(m_original.id);
        } else if (m_original.builtin && !m_wasModified) {
            if (lib->isModifiedBuiltin(m_original.id))
                lib->resetPreset(m_original.id);
        } else if (now->toJson() != m_original.toJson()) {
            lib->updatePreset(m_original);
        }
        m_selfUpdate = false;
    }
    if (const BrushPreset *back = lib->preset(m_original.id))
        load(*back);
    hide();
}

void BrushStudio::edited()
{
    m_pending = true;
    updatePictures();
    m_debounce.start();
}

// ---------------------------------------------------------------------------
// Rows

OptionsForm *BrushStudio::addPage(const QString &title)
{
    auto *form = new OptionsForm;
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(form);
    m_sections->addItem(title);
    m_pages->addWidget(scroll);
    auto *picture = new QLabel(form);
    picture->setObjectName(QStringLiteral("sectionPicture"));
    picture->setFixedHeight(kit::px(72));
    picture->setAlignment(Qt::AlignCenter);
    picture->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    form->addFullWidthWidget(picture);
    m_pictures.push_back(picture);
    return form;
}

SliderSpin *BrushStudio::addNumber(OptionsForm *form, const QString &name, const QString &label,
    double min, double max, int decimals, const QString &suffix, Getter get, Setter set, double curve)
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
    s->setCurve(curve);
    m_loaders.push_back([this, s, get] { s->setValue(get(m_preset)); });
    return s;
}

void BrushStudio::addCheckRow(OptionsForm *form, const QString &name, const QString &label,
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

void BrushStudio::addChoiceRow(OptionsForm *form, const QString &name, const QString &label,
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

void BrushStudio::addDynamic(OptionsForm *form, const QString &name, const QString &label, DynRef ref)
{
    auto *host = new QWidget;
    auto *h = new QHBoxLayout(host);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(kit::px(6));
    auto *input = new kit::Choice(label, host);
    input->setObjectName(name + QStringLiteral("Input"));
    for (int i = 0; i <= int(PenInput::Fade); ++i)
        input->addItem(penInputName(PenInput(i)), i);
    auto *open = new kit::IconButton(QStringLiteral("actions/curve"),
        tr("How strongly it follows, and the smallest value"), host);
    open->setObjectName(name + QStringLiteral("Open"));
    h->addWidget(input, 1);
    h->addWidget(open);
    form->addFullWidthWidget(host);

    // The curve and the smallest value live in a card beside the button.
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
    min->setLabel(tr("Smallest"));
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
    };
    connect(input, &QComboBox::currentIndexChanged, this, [this, ref, input, sync] {
        if (m_loading)
            return;
        ref(m_preset).input = PenInput(input->currentData().toInt());
        sync();
        edited();
    });
    connect(curve, &ResponseCurveEditor::curveChanged, this, [this, ref](const ResponseCurve &c) {
        if (m_loading)
            return;
        ref(m_preset).curve = c;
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

// ---------------------------------------------------------------------------

void BrushStudio::build()
{
    const QString degrees = QString::fromUtf8("\xC2\xB0");
    auto *outer = new QVBoxLayout(this);
    m_views = new QStackedWidget(this);
    outer->addWidget(m_views);

    auto *studio = new QWidget;
    auto *root = new QVBoxLayout(studio);
    root->setContentsMargins(0, 0, 0, 0);
    auto *body = new QHBoxLayout;
    body->setSpacing(kit::px(10));
    m_sections = new QListWidget(studio);
    m_sections->setObjectName(QStringLiteral("sections"));
    m_sections->setItemDelegate(new kit::RowDelegate(m_sections));
    kit::makeFlat(m_sections);
    m_sections->setFixedWidth(kit::px(150));
    m_pages = new QStackedWidget(studio);
    m_pages->setFixedWidth(kit::px(360));
    body->addWidget(m_sections);
    body->addWidget(m_pages);

    // Right: the sample stroke, the sheet to draw on and its controls.
    auto *right = new QVBoxLayout;
    m_title = new QLabel(studio);
    m_title->setStyleSheet(QStringLiteral("font-weight: 600;"));
    right->addWidget(m_title);
    m_sample = new QLabel(studio);
    m_sample->setObjectName(QStringLiteral("preview"));
    m_sample->setFixedHeight(kit::px(84));
    m_sample->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    right->addWidget(m_sample);
    m_pad = new TestPad(studio);
    m_pad->setObjectName(QStringLiteral("pad"));
    right->addWidget(m_pad, 1);
    auto *size = new SliderSpin(0.5, 2000, 8, 1, studio);
    size->setObjectName(QStringLiteral("size"));
    size->setLabel(tr("Size"));
    size->setSuffix(tr(" px"));
    size->setCurve(3);
    connect(size, &SliderSpin::valueChanged, this, [this](double v) {
        if (m_loading)
            return;
        m_preset.size = v;
        edited();
    });
    m_loaders.push_back([this, size] { size->setValue(m_preset.size); });
    right->addWidget(size);
    auto *padRow = new QHBoxLayout;
    auto *clear = new QPushButton(tr("Clear"), studio);
    clear->setObjectName(QStringLiteral("clearPad"));
    connect(clear, &QPushButton::clicked, m_pad, [this] { m_pad->clear(); });
    auto *ground = new QPushButton(tr("Dark ground"), studio);
    ground->setObjectName(QStringLiteral("darkPad"));
    ground->setCheckable(true);
    connect(ground, &QPushButton::toggled, m_pad, [this](bool on) { m_pad->setDark(on); });
    padRow->addWidget(clear);
    padRow->addWidget(ground);
    padRow->addStretch();
    right->addLayout(padRow);
    body->addLayout(right, 1);
    root->addLayout(body, 1);

    auto *buttons = new QHBoxLayout;
    m_reset = new QPushButton(tr("Reset to default"), studio);
    m_reset->setObjectName(QStringLiteral("resetDefault"));
    m_saveNew = new QPushButton(tr("Save as new..."), studio);
    m_saveNew->setObjectName(QStringLiteral("saveAsNew"));
    auto *cancel = new QPushButton(tr("Cancel"), studio);
    cancel->setObjectName(QStringLiteral("studioCancel"));
    auto *done = new QPushButton(tr("Done"), studio);
    done->setObjectName(QStringLiteral("studioDone"));
    done->setDefault(true);
    buttons->addWidget(m_reset);
    buttons->addWidget(m_saveNew);
    buttons->addStretch();
    buttons->addWidget(cancel);
    buttons->addWidget(done);
    root->addLayout(buttons);
    connect(m_reset, &QPushButton::clicked, this, [this] { resetToDefault(); });
    connect(m_saveNew, &QPushButton::clicked, this, [this] {
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("Save as new brush"), tr("Name:"),
            QLineEdit::Normal, tr("%1 copy").arg(shownName(m_preset)), &ok);
        if (ok && !name.trimmed().isEmpty())
            saveAsNew(name.trimmed());
    });
    connect(cancel, &QPushButton::clicked, this, [this] { putBack(); });
    connect(done, &QPushButton::clicked, this, [this] { keep(); });
    m_views->addWidget(studio);

    m_editor = new ShapeEditor;
    m_views->addWidget(m_editor);
    connect(m_editor, &ShapeEditor::cancelled, this, [this] { m_views->setCurrentIndex(0); });
    connect(m_editor, &ShapeEditor::accepted, this, [this] { useEditorPicture(); });

    // ---- Shape ---------------------------------------------------------------
    OptionsForm *f = addPage(tr("Shape"));
    addChoiceRow(f, QStringLiteral("tipShape"), tr("Tip"), { tr("Round"), tr("Picture") },
        [](const BrushPreset &p) { return int(p.tip.shape); },
        [this](BrushPreset &p, int v) {
            p.tip.shape = BrushTip::Shape(v);
            if (v == int(BrushTip::Shape::Image) && p.tip.image.isNull())
                p.tip.image = brushShape(QStringLiteral("leaf"));
            updateShapes();
        });
    m_shapes = new QWidget;
    m_shapeRow = new QHBoxLayout(m_shapes);
    m_shapeRow->setContentsMargins(0, 0, 0, 0);
    m_shapeRow->setSpacing(kit::px(4));
    f->addFullWidthWidget(m_shapes);
    m_pictureTools = new QWidget;
    {
        auto *h = new QHBoxLayout(m_pictureTools);
        h->setContentsMargins(0, 0, 0, 0);
        auto button = [this, h](const char *name, const QString &text, auto run) {
            auto *b = new QPushButton(text, m_pictureTools);
            b->setObjectName(QString::fromLatin1(name));
            connect(b, &QPushButton::clicked, this, run);
            h->addWidget(b);
        };
        button("editShape", tr("Edit shape..."), [this] { editShape(); });
        button("addShape", tr("Add shape"), [this] {
            addTipImage(brushShape(QStringLiteral("soft")));
            editShape();
        });
        button("removeShape", tr("Remove"), [this] { removeTipImage(m_shapeIndex); });
    }
    f->addFullWidthWidget(m_pictureTools);
    addChoiceRow(f, QStringLiteral("shapePick"), tr("Several shapes"),
        { tr("By chance"), tr("In order"), tr("By pressure") },
        [](const BrushPreset &p) { return int(p.tip.pick); },
        [](BrushPreset &p, int v) { p.tip.pick = BrushTip::Pick(v); });
    addCheckRow(f, QStringLiteral("ribbon"), tr("Runs along the stroke"),
        [](const BrushPreset &p) { return p.tip.ribbon; },
        [](BrushPreset &p, bool v) { p.tip.ribbon = v; });
    addCheckRow(f, QStringLiteral("flipX"), tr("Mirror by chance, left and right"),
        [](const BrushPreset &p) { return p.tip.flipXByChance; },
        [](BrushPreset &p, bool v) { p.tip.flipXByChance = v; });
    addCheckRow(f, QStringLiteral("flipY"), tr("Mirror by chance, up and down"),
        [](const BrushPreset &p) { return p.tip.flipYByChance; },
        [](BrushPreset &p, bool v) { p.tip.flipYByChance = v; });
    addNumber(f, QStringLiteral("hardness"), tr("Hard edge"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.tip.hardness; },
        [](BrushPreset &p, double v) { p.tip.hardness = v; });
    addNumber(f, QStringLiteral("roundness"), tr("Roundness"), 0.05, 1, 2, {},
        [](const BrushPreset &p) { return p.tip.roundness; },
        [](BrushPreset &p, double v) { p.tip.roundness = v; });
    addNumber(f, QStringLiteral("angle"), tr("Angle"), -180, 180, 0, degrees,
        [](const BrushPreset &p) { return p.tip.angle; },
        [](BrushPreset &p, double v) { p.tip.angle = v; });
    addChoiceRow(f, QStringLiteral("angleFollows"), tr("Turns with"),
        { tr("Nothing"), tr("Stroke"), tr("Tilt"), tr("Barrel") },
        [](const BrushPreset &p) {
            for (int i = 0; i < 4; ++i)
                if (kAngleInputs[i] == p.tip.angleInput)
                    return i;
            return 0;
        },
        [](BrushPreset &p, int v) { p.tip.angleInput = kAngleInputs[std::clamp(v, 0, 3)]; });
    addNumber(f, QStringLiteral("angleJitter"), tr("Turned by chance"), 0, 180, 0, degrees,
        [](const BrushPreset &p) { return p.tip.angleJitter; },
        [](BrushPreset &p, double v) { p.tip.angleJitter = v; });
    f->addStretch();

    // ---- Grain ---------------------------------------------------------------
    f = addPage(tr("Grain"));
    m_grains = new QListWidget;
    m_grains->setObjectName(QStringLiteral("grainList"));
    m_grains->setViewMode(QListView::IconMode);
    m_grains->setMovement(QListView::Static);
    m_grains->setResizeMode(QListView::Adjust);
    m_grains->setIconSize({ kit::px(54), kit::px(54) });
    m_grains->setGridSize({ kit::px(82), kit::px(78) });
    m_grains->setFixedHeight(kit::px(164));
    kit::makeFlat(m_grains);
    f->addFullWidthWidget(m_grains);
    connect(m_grains, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        const QString id = item->data(Qt::UserRole).toString();
        if (id == QLatin1String("none"))
            m_preset.texture.image = QImage();
        else if (!id.isEmpty())
            m_preset.texture.image = brushGrain(id);
        updateGrains();
        edited();
    });
    {
        auto *row = new QWidget;
        auto *h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        auto *edit = new QPushButton(tr("Draw grain..."), row);
        edit->setObjectName(QStringLiteral("editGrain"));
        connect(edit, &QPushButton::clicked, this, [this] { editGrain(); });
        auto *take = new QPushButton(tr("Picture file..."), row);
        take->setObjectName(QStringLiteral("importTexture"));
        connect(take, &QPushButton::clicked, this, [this] {
            const QImage img = pictureFromFile(tr("Take a grain"));
            if (!img.isNull())
                setTextureImage(img);
        });
        h->addWidget(edit);
        h->addWidget(take);
        f->addFullWidthWidget(row);
    }
    addNumber(f, QStringLiteral("textureScale"), tr("Scale"), 0.1, 8, 2, {},
        [](const BrushPreset &p) { return p.texture.scale; },
        [](BrushPreset &p, double v) { p.texture.scale = v; }, 2);
    addNumber(f, QStringLiteral("textureStrength"), tr("Strength"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.texture.strength; },
        [](BrushPreset &p, double v) { p.texture.strength = v; });
    addNumber(f, QStringLiteral("textureContrast"), tr("Contrast"), -1, 1, 2, {},
        [](const BrushPreset &p) { return p.texture.contrast; },
        [](BrushPreset &p, double v) { p.texture.contrast = v; });
    addChoiceRow(f, QStringLiteral("textureMode"), tr("Blend"), { tr("Multiply"), tr("Subtract"), tr("Hard") },
        [](const BrushPreset &p) { return int(p.texture.mode); },
        [](BrushPreset &p, int v) { p.texture.mode = BrushTexture::Mode(v); });
    addCheckRow(f, QStringLiteral("textureMoving"), tr("Moves with the stroke"),
        [](const BrushPreset &p) { return p.texture.moving; },
        [](BrushPreset &p, bool v) { p.texture.moving = v; });
    addCheckRow(f, QStringLiteral("textureInvert"), tr("Invert"),
        [](const BrushPreset &p) { return p.texture.invert; },
        [](BrushPreset &p, bool v) { p.texture.invert = v; });
    f->addStretch();

    // ---- Stroke --------------------------------------------------------------
    f = addPage(tr("Stroke"));
    addNumber(f, QStringLiteral("spacing"), tr("Space between stamps"), 0.01, 5, 2, {},
        [](const BrushPreset &p) { return p.spacing; },
        [](BrushPreset &p, double v) { p.spacing = v; }, 3);
    addNumber(f, QStringLiteral("scatter"), tr("Scatter"), 0, 4, 2, {},
        [](const BrushPreset &p) { return p.scatter; },
        [](BrushPreset &p, double v) { p.scatter = v; }, 2);
    addCheckRow(f, QStringLiteral("scatterAlong"), tr("Scatter along the stroke too"),
        [](const BrushPreset &p) { return p.scatterAlong; },
        [](BrushPreset &p, bool v) { p.scatterAlong = v; });
    addNumber(f, QStringLiteral("count"), tr("Stamps at a time"), 1, 16, 0, {},
        [](const BrushPreset &p) { return double(p.count); },
        [](BrushPreset &p, double v) { p.count = int(std::lround(v)); });
    addNumber(f, QStringLiteral("countJitter"), tr("Fewer by chance"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.countJitter; },
        [](BrushPreset &p, double v) { p.countJitter = v; });
    addNumber(f, QStringLiteral("sizeJitter"), tr("Smaller by chance"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.sizeJitter; },
        [](BrushPreset &p, double v) { p.sizeJitter = v; });
    addNumber(f, QStringLiteral("opacityJitter"), tr("Fainter by chance"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.opacityJitter; },
        [](BrushPreset &p, double v) { p.opacityJitter = v; });
    addNumber(f, QStringLiteral("taperStart"), tr("Thin start"), 0, 400, 0, tr(" px"),
        [](const BrushPreset &p) { return p.taperStart; },
        [](BrushPreset &p, double v) { p.taperStart = v; }, 2);
    addNumber(f, QStringLiteral("taperEnd"), tr("Thin end (line art)"), 0, 400, 0, tr(" px"),
        [](const BrushPreset &p) { return p.taperEnd; },
        [](BrushPreset &p, double v) { p.taperEnd = v; }, 2);
    f->addSection(tr("Steadying"));
    addChoiceRow(f, QStringLiteral("stabilizerMode"), tr("Steadying"),
        { tr("None"), tr("Average"), tr("Pull string") },
        [](const BrushPreset &p) { return std::clamp(p.stabilizerMode, 0, 2); },
        [](BrushPreset &p, int v) { p.stabilizerMode = v; });
    addNumber(f, QStringLiteral("stabilizerAmount"), tr("Amount"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.stabilizerAmount; },
        [](BrushPreset &p, double v) { p.stabilizerAmount = v; });
    addCheckRow(f, QStringLiteral("stabilizerCatchUp"), tr("Catch up at the end"),
        [](const BrushPreset &p) { return p.stabilizerCatchUp; },
        [](BrushPreset &p, bool v) { p.stabilizerCatchUp = v; });
    addNumber(f, QStringLiteral("smoothing"), tr("Smoothing (line art)"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.smoothing; },
        [](BrushPreset &p, double v) { p.smoothing = v; });
    f->addStretch();

    // ---- Pressure and tilt ---------------------------------------------------
    f = addPage(tr("Pressure and tilt"));
    const struct {
        const char *name, *label;
        BrushDynamic &(*ref)(BrushPreset &);
    } kDynamics[] = {
        { "sizeDyn", QT_TR_NOOP("Size"), [](BrushPreset &p) -> BrushDynamic & { return p.sizeDynamic; } },
        { "opacityDyn", QT_TR_NOOP("Opacity"), [](BrushPreset &p) -> BrushDynamic & { return p.opacityDynamic; } },
        { "flowDyn", QT_TR_NOOP("Build-up"), [](BrushPreset &p) -> BrushDynamic & { return p.flowDynamic; } },
        { "roundnessDyn", QT_TR_NOOP("Roundness"),
            [](BrushPreset &p) -> BrushDynamic & { return p.tip.roundnessDynamic; } },
        { "textureDyn", QT_TR_NOOP("Grain"),
            [](BrushPreset &p) -> BrushDynamic & { return p.texture.strengthDynamic; } },
        { "scatterDyn", QT_TR_NOOP("Scatter"), [](BrushPreset &p) -> BrushDynamic & { return p.scatterDynamic; } },
        { "countDyn", QT_TR_NOOP("Stamps"), [](BrushPreset &p) -> BrushDynamic & { return p.countDynamic; } },
        { "spacingDyn", QT_TR_NOOP("Space"), [](BrushPreset &p) -> BrushDynamic & { return p.spacingDynamic; } },
        { "secondDyn", QT_TR_NOOP("2nd colour"),
            [](BrushPreset &p) -> BrushDynamic & { return p.secondDynamic; } },
    };
    for (const auto &d : kDynamics)
        addDynamic(f, QString::fromLatin1(d.name), tr(d.label), d.ref);
    f->addNote(tr("Each setting can follow the pen: pick what it follows, then shape the curve."));
    f->addStretch();

    // ---- Colour ---------------------------------------------------------------
    f = addPage(tr("Colour"));
    addNumber(f, QStringLiteral("hueJitter"), tr("Hue by chance"), 0, 0.5, 2, {},
        [](const BrushPreset &p) { return p.hueJitter; },
        [](BrushPreset &p, double v) { p.hueJitter = v; }, 2);
    addNumber(f, QStringLiteral("saturationJitter"), tr("Saturation by chance"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.saturationJitter; },
        [](BrushPreset &p, double v) { p.saturationJitter = v; });
    addNumber(f, QStringLiteral("valueJitter"), tr("Lightness by chance"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.valueJitter; },
        [](BrushPreset &p, double v) { p.valueJitter = v; });
    m_colour = new QPushButton;
    m_colour->setObjectName(QStringLiteral("secondColour"));
    connect(m_colour, &QPushButton::clicked, this, [this] { chooseSecondColour(); });
    f->addWidget(tr("Second colour"), m_colour);
    addNumber(f, QStringLiteral("secondMix"), tr("Mix it in"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.secondMix; },
        [](BrushPreset &p, double v) { p.secondMix = v; });
    addNumber(f, QStringLiteral("secondJitter"), tr("More by chance"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.secondJitter; },
        [](BrushPreset &p, double v) { p.secondJitter = v; });
    f->addStretch();

    // ---- Mixing ---------------------------------------------------------------
    f = addPage(tr("Mixing"));
    addChoiceRow(f, QStringLiteral("blend"), tr("The brush"),
        { tr("Paints"), tr("Behind"), tr("Erases"), tr("Smudges"), tr("Blurs") },
        [](const BrushPreset &p) { return int(p.blend); },
        [](BrushPreset &p, int v) { p.blend = BrushBlend(v); });
    addNumber(f, QStringLiteral("mixing"), tr("Mixes with what is there"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.mixing; },
        [](BrushPreset &p, double v) { p.mixing = v; });
    addChoiceRow(f, QStringLiteral("inkMix"), tr("Way of mixing"), { tr("Running"), tr("Blend"), tr("Smear") },
        [](const BrushPreset &p) { return int(p.inkMix); },
        [](BrushPreset &p, int v) { p.inkMix = InkMixMode(v); });
    addNumber(f, QStringLiteral("paintAmount"), tr("Fresh paint"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.paintAmount; },
        [](BrushPreset &p, double v) { p.paintAmount = v; });
    addNumber(f, QStringLiteral("paintDensity"), tr("Density"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.paintDensity; },
        [](BrushPreset &p, double v) { p.paintDensity = v; });
    addCheckRow(f, QStringLiteral("perceptualMix"), tr("Mix as the eye sees"),
        [](const BrushPreset &p) { return p.perceptualMix; },
        [](BrushPreset &p, bool v) { p.perceptualMix = v; });
    f->addStretch();

    // ---- More -----------------------------------------------------------------
    f = addPage(tr("More"));
    m_name = new QLineEdit;
    m_name->setObjectName(QStringLiteral("brushName"));
    m_name->setMaxLength(100);
    f->addWidget(tr("Name"), m_name);
    connect(m_name, &QLineEdit::textEdited, this, [this](const QString &t) {
        if (m_loading || t.trimmed().isEmpty())
            return;
        m_preset.name = t.trimmed();
        m_title->setText(m_preset.name);
        edited();
    });
    addNumber(f, QStringLiteral("opacity"), tr("Opacity"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.opacity; },
        [](BrushPreset &p, double v) { p.opacity = v; });
    addNumber(f, QStringLiteral("flow"), tr("Build-up of each stamp"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.flow; }, [](BrushPreset &p, double v) { p.flow = v; });
    addChoiceRow(f, QStringLiteral("build"), tr("Paint builds up"),
        { tr("Glaze"), tr("Strong glaze"), tr("On itself") },
        [](const BrushPreset &p) { return int(p.build); },
        [](BrushPreset &p, int v) { p.build = BrushPreset::Build(v); });
    addNumber(f, QStringLiteral("wetEdge"), tr("Wet edge"), 0, 1, 2, {},
        [](const BrushPreset &p) { return p.wetEdge; },
        [](BrushPreset &p, double v) { p.wetEdge = v; });
    addNumber(f, QStringLiteral("wetEdgeWidth"), tr("Edge width"), 1, 40, 0, tr(" px"),
        [](const BrushPreset &p) { return p.wetEdgeWidth; },
        [](BrushPreset &p, double v) { p.wetEdgeWidth = v; });
    addCheckRow(f, QStringLiteral("antialias"), tr("Smooth edges"),
        [](const BrushPreset &p) { return p.antialias; },
        [](BrushPreset &p, bool v) { p.antialias = v; });
    addNumber(f, QStringLiteral("velocityRange"), tr("Full speed at"), 100, 10000, 0, tr(" px/s"),
        [](const BrushPreset &p) { return p.velocityRange; },
        [](BrushPreset &p, double v) { p.velocityRange = v; }, 2);
    addNumber(f, QStringLiteral("fadeLength"), tr("Fades over"), 10, 5000, 0, tr(" px"),
        [](const BrushPreset &p) { return p.fadeLength; },
        [](BrushPreset &p, double v) { p.fadeLength = v; }, 2);
    f->addStretch();

    connect(m_sections, &QListWidget::currentRowChanged, this, [this](int row) {
        m_pages->setCurrentIndex(row);
        updatePictures();
    });
    m_sections->setCurrentRow(0);
}

// ---------------------------------------------------------------------------

void BrushStudio::loadWidgets()
{
    m_loading = true;
    for (auto &l : m_loaders)
        l();
    const bool builtin = m_preset.builtin;
    m_name->setText(shownName(m_preset));
    m_name->setEnabled(!builtin);
    m_title->setText(shownName(m_preset));
    updateShapes();
    updateGrains();
    m_loading = false;
    setWindowTitle(tr("Brush studio - %1").arg(m_title->text()));
    updatePictures();
    updateButtons();
}

void BrushStudio::updateShapes()
{
    while (QLayoutItem *item = m_shapeRow->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    const bool picture = m_preset.tip.shape == BrushTip::Shape::Image;
    m_shapes->setVisible(picture);
    m_pictureTools->setVisible(picture);
    for (const char *name : { "shapePick", "ribbon", "flipX", "flipY" })
        if (auto *w = findChild<QWidget *>(QLatin1String(name)))
            w->setVisible(picture);
    if (auto *hard = findChild<QWidget *>(QStringLiteral("hardness")))
        hard->setVisible(!picture);
    if (!picture)
        return;
    const int n = m_preset.tip.imageCount();
    m_shapeIndex = std::clamp(m_shapeIndex, 0, std::max(0, n - 1));
    const int side = kit::px(n > 6 ? 30 : 48);
    for (int i = 0; i < n; ++i) {
        auto *b = new QToolButton(m_shapes);
        b->setObjectName(QStringLiteral("shape%1").arg(i));
        b->setCheckable(true);
        b->setChecked(i == m_shapeIndex);
        b->setIconSize({ side, side });
        b->setIcon(QIcon(onPaper(i == 0 ? m_preset.tip.image : m_preset.tip.moreImages[i - 1], side,
            devicePixelRatioF())));
        connect(b, &QToolButton::clicked, this, [this, i] {
            m_shapeIndex = i;
            updateShapes();
        });
        m_shapeRow->addWidget(b);
    }
    m_shapeRow->addStretch();
}

void BrushStudio::updateGrains()
{
    m_grains->clear();
    const int side = kit::px(54);
    const qreal dpr = devicePixelRatioF();
    auto add = [this](const QString &id, const QString &name, const QPixmap &icon, bool on) {
        auto *item = new QListWidgetItem(QIcon(icon), name, m_grains);
        item->setData(Qt::UserRole, id);
        if (on)
            m_grains->setCurrentItem(item);
    };
    add(QStringLiteral("none"), tr("None"), onPaper({}, side, dpr), m_preset.texture.isNull());
    bool known = m_preset.texture.isNull();
    for (const BrushPicture &g : brushGrains()) {
        const bool on = g.image == m_preset.texture.image;
        known = known || on;
        add(g.id, g.name, onPaper(g.image.copy(0, 0, side * 2, side * 2), side, dpr), on);
    }
    if (!known) // The brush's own
        add(QString(), tr("Own"),
            onPaper(m_preset.texture.image.copy(0, 0, std::min(side * 2, m_preset.texture.image.width()),
                        std::min(side * 2, m_preset.texture.image.height())),
                side, dpr),
            true);
}

QImage BrushStudio::sectionPicture(
    const BrushPreset &preset, Section section, const QSize &size, const QColor &ink, qreal dpr)
{
    const QSize px(std::max(1, int(size.width() * dpr)), std::max(1, int(size.height() * dpr)));
    BitmapCanvas canvas;
    canvas.setImage(QImage(px, QImage::Format_ARGB32_Premultiplied));
    canvas.edit().fill(Qt::transparent);
    canvas.scale = 1.0 / dpr;
    const double w = size.width(), h = size.height();
    BrushPreset p = preset;
    p.taperStart = p.taperEnd = 0;
    const double own = std::max(0.5, p.size);
    auto paint = [&](const QVector<PenSample> &samples, double fit) {
        RasterBrushStroke stroke(p, ink, fit);
        stroke.setRandomSeed(11);
        stroke.begin(canvas, samples.first());
        for (int i = 1; i < samples.size(); ++i)
            stroke.add(samples[i]);
        stroke.end();
    };
    auto line = [&](double from, double to, double y, double p0, double p1) {
        QVector<PenSample> all;
        for (int i = 0; i <= 48; ++i) {
            PenSample s;
            const double t = i / 48.0;
            s.pos = { w * (from + (to - from) * t), h * y };
            s.pressure = p0 + (p1 - p0) * t;
            s.timeMs = i * 8;
            all.push_back(s);
        }
        return all;
    };
    switch (section) {
    case Shape: { // One stamp of each shape.
        const int n = std::max(1, p.tip.imageCount());
        p.scatter = 0;
        p.count = 1;
        p.sizeJitter = p.opacityJitter = p.tip.angleJitter = 0;
        p.tip.flipXByChance = p.tip.flipYByChance = false;
        p.tip.angleInput = PenInput::None;
        p.sizeDynamic = p.opacityDynamic = p.flowDynamic = BrushDynamic();
        p.texture.image = QImage();
        p.flow = 1;
        p.blend = BrushBlend::Normal;
        p.mixing = 0;
        const double each = std::min(h * 0.85, w / std::min(n, 6) * 0.85);
        for (int i = 0; i < std::min(n, 6); ++i) {
            BrushPreset one = p;
            if (i > 0)
                one.tip.image = preset.tip.moreImages[i - 1];
            one.tip.moreImages.clear();
            RasterBrushStroke stroke(one, ink, each / own);
            PenSample s;
            s.pos = { w * (i + 0.5) / std::min(n, 6), h / 2 };
            stroke.begin(canvas, s);
            stroke.end();
        }
        break;
    }
    case Colour: { // Stamps side by side, to see how their colours differ.
        p.scatter = 0;
        p.count = 1;
        p.spacing = 1.1;
        p.spacingDynamic = p.sizeDynamic = p.opacityDynamic = BrushDynamic();
        p.sizeJitter = p.opacityJitter = 0;
        p.texture.image = QImage();
        p.flow = p.opacity = 1;
        p.blend = BrushBlend::Normal;
        p.mixing = 0;
        paint(line(0.08, 0.92, 0.5, 1, 1), std::min(h * 0.5, w / 12) / own);
        break;
    }
    case Mixing: { // Across two patches of colour.
        {
            QPainter q(&canvas.edit());
            q.fillRect(QRect(px.width() / 5, 0, px.width() / 5, px.height()), QColor(214, 92, 78));
            q.fillRect(QRect(px.width() * 3 / 5, 0, px.width() / 5, px.height()), QColor(82, 140, 204));
        }
        paint(line(0.06, 0.94, 0.5, 0.9, 0.9), h * 0.55 / own);
        break;
    }
    case Pen: // From a light touch to a hard one.
        paint(line(0.06, 0.94, 0.5, 0.02, 1.0), h * 0.6 / own);
        break;
    default:
        paint(line(0.08, 0.92, 0.5, 0.75, 0.75), h * (section == Grain ? 0.8 : 0.4) / own);
        break;
    }
    // Scatter can grow the canvas: cut it back to the strip.
    QImage out(px, QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    QPainter q(&out);
    q.drawImage(QPoint(0, 0), canvas.image(), QRect(canvas.toPixel(QPointF(0, 0)).toPoint(), px));
    q.end();
    out.setDevicePixelRatio(dpr);
    return out;
}

void BrushStudio::updatePictures()
{
    if (!m_pad)
        return;
    const qreal dpr = devicePixelRatioF();
    const QColor ink = Theme::colors().text;
    const int w = std::max(120, m_sample->width());
    m_previewImage = renderBrushPreview(m_preset, { w, m_sample->height() }, ink, dpr);
    ++m_previewRenders;
    m_sample->setPixmap(QPixmap::fromImage(m_previewImage));
    const int row = std::clamp(m_sections->currentRow(), 0, int(SectionCount) - 1);
    if (row < int(m_pictures.size())) {
        QLabel *label = m_pictures[size_t(row)];
        const QSize size(m_pages->width() - kit::px(28), label->height());
        label->setPixmap(QPixmap::fromImage(sectionPicture(m_preset, Section(row), size, ink, dpr)));
    }
    m_pad->setPreset(m_preset);
    if (m_colour) {
        QPixmap swatch(kit::px(40), kit::px(14));
        swatch.fill(QColor::fromRgb(m_preset.secondColor));
        m_colour->setIcon(QIcon(swatch));
        m_colour->setIconSize(swatch.size());
        m_colour->setText(QColor::fromRgb(m_preset.secondColor).name().toUpper());
    }
}

void BrushStudio::updateButtons()
{
    auto *lib = BrushLibrary::instance();
    const bool has = lib->preset(m_preset.id) != nullptr;
    m_saveNew->setEnabled(has);
    m_reset->setEnabled(has && lib->isModifiedBuiltin(m_preset.id));
}

void BrushStudio::chooseSecondColour()
{
    const QColor c = QColorDialog::getColor(QColor::fromRgb(m_preset.secondColor), this, tr("Second colour"));
    if (!c.isValid())
        return;
    m_preset.secondColor = c.rgb();
    if (m_preset.secondMix <= 0 && m_preset.secondJitter <= 0)
        m_preset.secondMix = 0.5; // A colour that is not mixed in would do nothing
    edited();
    loadWidgets();
}

QImage BrushStudio::pictureFromFile(const QString &title)
{
    const QString path = QFileDialog::getOpenFileName(
        this, title, {}, tr("Pictures (*.png *.jpg *.jpeg *.bmp *.webp *.tif *.tiff)"));
    if (path.isEmpty())
        return {};
    QImageReader reader(path);
    const QSize size = reader.size();
    if (size.isValid() && qint64(size.width()) * size.height() > 64LL * 1024 * 1024)
        return {};
    return reader.read();
}

void BrushStudio::setTipImage(const QImage &image)
{
    const QImage gray = shapeFromImage(image);
    if (gray.isNull())
        return;
    const bool further = m_preset.tip.shape == BrushTip::Shape::Image && m_shapeIndex > 0
        && m_shapeIndex <= m_preset.tip.moreImages.size();
    if (further)
        m_preset.tip.moreImages[m_shapeIndex - 1] = gray;
    else
        m_preset.tip.image = gray;
    m_preset.tip.shape = BrushTip::Shape::Image;
    edited();
    loadWidgets();
}

void BrushStudio::addTipImage(const QImage &image)
{
    const QImage gray = shapeFromImage(image);
    if (gray.isNull())
        return;
    if (m_preset.tip.shape != BrushTip::Shape::Image || m_preset.tip.image.isNull()) {
        setTipImage(image);
        return;
    }
    if (m_preset.tip.imageCount() >= BrushTip::kMaxImages)
        return;
    m_preset.tip.moreImages.push_back(gray);
    m_shapeIndex = int(m_preset.tip.moreImages.size());
    edited();
    loadWidgets();
}

void BrushStudio::removeTipImage(int index)
{
    if (index < 0 || index >= m_preset.tip.imageCount() || m_preset.tip.imageCount() < 2)
        return;
    if (index == 0)
        m_preset.tip.image = m_preset.tip.moreImages.takeFirst();
    else
        m_preset.tip.moreImages.removeAt(index - 1);
    m_shapeIndex = std::max(0, index - 1);
    edited();
    loadWidgets();
}

void BrushStudio::setTextureImage(const QImage &image)
{
    if (image.isNull())
        return;
    QImage gray = image.convertToFormat(QImage::Format_Grayscale8);
    if (std::max(gray.width(), gray.height()) > 1024)
        gray = gray.scaled(1024, 1024, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    m_preset.texture.image = gray;
    edited();
    loadWidgets();
}

void BrushStudio::editShape() { showEditor(false); }
void BrushStudio::editGrain() { showEditor(true); }

void BrushStudio::showEditor(bool grain)
{
    m_editingGrain = grain;
    QImage now;
    if (grain)
        now = m_preset.texture.image;
    else if (m_shapeIndex > 0 && m_shapeIndex <= m_preset.tip.moreImages.size())
        now = m_preset.tip.moreImages[m_shapeIndex - 1];
    else
        now = m_preset.tip.image;
    m_editor->open(grain ? tr("Grain: black holds paint, white lets none through")
                         : tr("Shape: black is where paint comes"),
        now, grain);
    m_views->setCurrentWidget(m_editor);
}

void BrushStudio::useEditorPicture()
{
    m_views->setCurrentIndex(0);
    const QImage drawn = m_editor->picture();
    const uchar *bits = drawn.constBits();
    const bool any = std::any_of(bits, bits + drawn.sizeInBytes(), [](uchar v) { return v > 0; });
    if (!any)
        return; // An empty sheet is not a shape
    if (m_editingGrain) {
        m_preset.texture.image = drawn;
    } else {
        if (m_shapeIndex > 0 && m_shapeIndex <= m_preset.tip.moreImages.size())
            m_preset.tip.moreImages[m_shapeIndex - 1] = drawn;
        else
            m_preset.tip.image = drawn;
        m_preset.tip.shape = BrushTip::Shape::Image;
    }
    edited();
    loadWidgets();
}

QString BrushStudio::saveAsNew(const QString &name)
{
    auto *lib = BrushLibrary::instance();
    // The edits go to the new brush; this one stays as it was when opened.
    const BrushPreset edits = m_preset;
    putBack();
    const QString id = lib->addPreset(edits.duplicate(name));
    if (!id.isEmpty())
        setPresetId(id);
    show();
    return id;
}

bool BrushStudio::resetToDefault()
{
    m_debounce.stop();
    m_pending = false;
    auto *lib = BrushLibrary::instance();
    if (!lib->isModifiedBuiltin(m_preset.id))
        return false;
    m_selfUpdate = true;
    const bool ok = lib->resetPreset(m_preset.id);
    m_selfUpdate = false;
    if (const BrushPreset *p = lib->preset(m_preset.id))
        load(*p);
    return ok;
}

BrushStudio *openBrushStudio(QWidget *window, const QString &presetId, Document *doc, bool isNew)
{
    auto &d = singleton();
    if (!d)
        d = new BrushStudio(window);
    d->setDocument(doc);
    if (!presetId.isEmpty() && (presetId != d->presetId() || !d->isVisible()))
        d->setPresetId(presetId, isNew);
    d->show();
    d->raise();
    d->activateWindow();
    return d;
}

WP_REGISTER_COMMAND({ "brush.editSettings", QT_TRANSLATE_NOOP("wp::Commands", "Brush Studio..."),
    "Drawing", 300, {},
    [](const AppContext &c) {
        const QString toolId = c.tools && c.tools->currentTool()
                && c.tools->currentTool()->id() == QLatin1String("eraser")
            ? QStringLiteral("eraser")
            : QStringLiteral("brush");
        const QString fallback = toolId == QLatin1String("eraser")
            ? QString::fromLatin1(brushgroup::Eraser)
            : QString::fromLatin1(brushgroup::Pen);
        openBrushStudio(
            c.window, BrushLibrary::instance()->currentPresetId(toolId, fallback), c.doc);
    },
    {}, {}, "brushes/settings" })

} // namespace wp
