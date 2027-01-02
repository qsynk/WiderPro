#include "panels/brushes/ShapeEditor.h"

#include "app/Preferences.h"
#include "app/Theme.h"
#include "core/BrushPreset.h"
#include "core/BrushShapes.h"
#include "core/Document.h"
#include "render/Renderer.h"
#include "render/brush/RasterBrushStroke.h"
#include "widgets/kit/Kit.h"
#include "widgets/kit/Panel.h"

#include <QApplication>
#include <QButtonGroup>
#include <QClipboard>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QImageReader>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QTabletEvent>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <vector>

namespace wp {

namespace {

    constexpr double kPi = 3.14159265358979323846;
    constexpr int kSteps = 30; // Of undo

    // Grey (white = paint) as black paint on nothing.
    QImage asPaint(const QImage &gray, const QSize &size)
    {
        QImage out(size, QImage::Format_ARGB32_Premultiplied);
        out.fill(Qt::transparent);
        if (gray.isNull())
            return out;
        QImage g = gray.convertToFormat(QImage::Format_Grayscale8);
        g = g.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        const int left = (size.width() - g.width()) / 2, top = (size.height() - g.height()) / 2;
        for (int y = 0; y < g.height(); ++y) {
            const uchar *in = g.constScanLine(y);
            auto *to = reinterpret_cast<QRgb *>(out.scanLine(top + y)) + left;
            for (int x = 0; x < g.width(); ++x)
                to[x] = qRgba(0, 0, 0, in[x]);
        }
        return out;
    }

    QImage asGray(const QImage &paint)
    {
        QImage out(paint.size(), QImage::Format_Grayscale8);
        for (int y = 0; y < paint.height(); ++y) {
            const auto *in = reinterpret_cast<const QRgb *>(paint.constScanLine(y));
            uchar *to = out.scanLine(y);
            for (int x = 0; x < paint.width(); ++x)
                to[x] = uchar(qAlpha(in[x]));
        }
        return out;
    }

} // namespace

struct ShapeStroke {
    BitmapCanvas canvas;
    std::unique_ptr<RasterBrushStroke> stroke;
    QElapsedTimer clock;
};

ShapeSheet::ShapeSheet(QWidget *parent)
    : QWidget(parent)
    , m_paint(512, 512, QImage::Format_ARGB32_Premultiplied)
{
    m_paint.fill(Qt::transparent);
    setCursor(Qt::CrossCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

ShapeSheet::~ShapeSheet() = default;

void ShapeSheet::setPicture(const QImage &gray)
{
    m_live.reset();
    m_drawing = false;
    m_stroke = QImage();
    m_undo.clear();
    m_redo.clear();
    m_paint = asPaint(gray, m_paint.size());
    fitView();
    emit changed();
}

QImage ShapeSheet::picture() const { return asGray(m_paint); }

void ShapeSheet::setSide(int side)
{
    side = std::clamp(side, 64, 2048);
    if (side == m_paint.width())
        return;
    remember();
    m_paint = m_paint.scaled(side, side, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    fitView();
}

void ShapeSheet::remember()
{
    m_undo.push_back(m_paint);
    if (m_undo.size() > kSteps)
        m_undo.removeFirst();
    m_redo.clear();
}

void ShapeSheet::undo()
{
    if (m_undo.isEmpty() || m_drawing)
        return;
    m_redo.push_back(m_paint);
    m_paint = m_undo.takeLast();
    update();
    emit changed();
}

void ShapeSheet::redo()
{
    if (m_redo.isEmpty() || m_drawing)
        return;
    m_undo.push_back(m_paint);
    m_paint = m_redo.takeLast();
    update();
    emit changed();
}

void ShapeSheet::clear()
{
    remember();
    m_paint.fill(Qt::transparent);
    update();
    emit changed();
}

void ShapeSheet::invert()
{
    remember();
    for (int y = 0; y < m_paint.height(); ++y) {
        auto *row = reinterpret_cast<QRgb *>(m_paint.scanLine(y));
        for (int x = 0; x < m_paint.width(); ++x)
            row[x] = qRgba(0, 0, 0, 255 - qAlpha(row[x]));
    }
    update();
    emit changed();
}

void ShapeSheet::fitView()
{
    m_zoom = 1.0;
    m_pan = {};
    update();
}

QTransform ShapeSheet::view() const
{
    const double fit = std::max(0.05, std::min(width() - 12.0, height() - 12.0) / m_paint.width());
    const double s = fit * m_zoom;
    QTransform t;
    t.translate(width() / 2.0 + m_pan.x(), height() / 2.0 + m_pan.y());
    t.scale(s, s);
    t.translate(-m_paint.width() / 2.0, -m_paint.height() / 2.0);
    return t;
}

QPointF ShapeSheet::toWidget(const QPointF &pixel) const { return view().map(pixel); }
QPointF ShapeSheet::toSheet(const QPointF &widget) const { return view().inverted().map(widget); }

QVector<QTransform> ShapeSheet::copies() const
{
    const double c = m_paint.width() / 2.0;
    auto about = [c](auto &&change) {
        QTransform t;
        t.translate(c, c);
        change(t);
        t.translate(-c, -c);
        return t;
    };
    QVector<QTransform> all { QTransform() };
    if (m_symmetry == 2 || m_symmetry == 4)
        all << about([](QTransform &t) { t.scale(-1, 1); });
    if (m_symmetry == 4)
        all << about([](QTransform &t) { t.scale(1, -1); }) << about([](QTransform &t) { t.scale(-1, -1); });
    if (m_symmetry == 6 || m_symmetry == 8)
        for (int i = 1; i < m_symmetry; ++i)
            all << about([&](QTransform &t) { t.rotate(360.0 * i / m_symmetry); });
    return all;
}

void ShapeSheet::drawStroke(QPainter &p) const
{
    const QImage &layer = m_live ? m_live->canvas.image() : m_stroke;
    if (layer.isNull())
        return;
    const QPointF at = m_live ? m_live->canvas.origin : QPointF();
    p.save();
    if (m_tool == Tool::Eraser)
        p.setCompositionMode(QPainter::CompositionMode_DestinationOut);
    for (const QTransform &t : copies()) {
        p.save();
        p.setTransform(t, true);
        p.drawImage(at, layer);
        p.restore();
    }
    p.restore();
}

void ShapeSheet::paintLayer()
{
    QPainter p(&m_paint);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    drawStroke(p);
}

void ShapeSheet::press(const QPointF &pixel, double pressure)
{
    remember();
    if (m_tool == Tool::Fill) {
        for (const QTransform &t : copies())
            fill(t.map(pixel));
        update();
        emit changed();
        return;
    }
    m_drawing = true;
    m_start = m_last = pixel;
    if (m_tool == Tool::Line || m_tool == Tool::Ellipse) {
        m_stroke = QImage(m_paint.size(), QImage::Format_ARGB32_Premultiplied);
        m_stroke.fill(Qt::transparent);
        move(pixel, pressure);
        return;
    }
    BrushPreset brush = BrushPreset::defaultPen();
    brush.size = m_size * m_paint.width() / 512.0;
    brush.spacing = 0.08;
    if (m_tool == Tool::Brush) {
        brush.tip.hardness = 0.1;
        brush.sizeDynamic.minimum = 0.4;
        brush.flow = 0.35;
    } else {
        brush.sizeDynamic.minimum = 0.2;
    }
    brush.opacity = m_strength;
    m_live = std::make_unique<ShapeStroke>();
    m_live->canvas.setImage(QImage(m_paint.size(), QImage::Format_ARGB32_Premultiplied));
    m_live->canvas.edit().fill(Qt::transparent);
    m_live->stroke = std::make_unique<RasterBrushStroke>(brush, Qt::black, 1.0);
    m_live->clock.start();
    PenSample s;
    s.pos = pixel;
    s.pressure = pressure;
    m_live->stroke->begin(m_live->canvas, s);
    update();
}

void ShapeSheet::move(const QPointF &pixel, double pressure)
{
    if (!m_drawing)
        return;
    m_last = pixel;
    if (m_live) {
        PenSample s;
        s.pos = pixel;
        s.pressure = pressure;
        s.timeMs = m_live->clock.elapsed();
        m_live->stroke->add(s);
    } else {
        m_stroke.fill(Qt::transparent);
        QPainter p(&m_stroke);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor ink = QColor(0, 0, 0, int(m_strength * 255 + 0.5));
        if (m_tool == Tool::Line) {
            p.setPen(QPen(ink, m_size * m_paint.width() / 512.0, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(m_start, pixel);
        } else {
            p.setPen(Qt::NoPen);
            p.setBrush(ink);
            p.drawEllipse(QRectF(m_start, pixel).normalized());
        }
    }
    update();
}

void ShapeSheet::release(const QPointF &pixel)
{
    if (!m_drawing)
        return;
    if (!m_live)
        move(pixel, 1.0);
    else
        m_live->stroke->end();
    paintLayer();
    m_live.reset();
    m_stroke = QImage();
    m_drawing = false;
    update();
    emit changed();
}

void ShapeSheet::fill(const QPointF &pixel)
{
    const int w = m_paint.width(), h = m_paint.height();
    const int sx = int(std::floor(pixel.x())), sy = int(std::floor(pixel.y()));
    if (sx < 0 || sy < 0 || sx >= w || sy >= h)
        return;
    const int from = qAlpha(m_paint.pixel(sx, sy));
    const QRgb ink = qRgba(0, 0, 0, int(m_strength * 255 + 0.5));
    if (std::abs(from - qAlpha(ink)) < 2)
        return;
    // Everything reached from the start that is about as dark as the start;
    // half-filled edge pixels of a line are taken along.
    auto open = [from](QRgb p) { return std::abs(qAlpha(p) - from) < 128; };
    std::vector<char> seen(size_t(w) * h, 0);
    std::vector<int> todo { sy * w + sx };
    seen[size_t(todo[0])] = 1;
    while (!todo.empty()) {
        const int at = todo.back();
        todo.pop_back();
        const int x = at % w, y = at / w;
        auto *row = reinterpret_cast<QRgb *>(m_paint.scanLine(y));
        const bool inside = open(row[x]);
        row[x] = qRgba(0, 0, 0, std::max(qAlpha(ink), inside ? 0 : qAlpha(row[x])));
        if (!inside)
            continue; // One pixel into the edge, no further
        const int near[] = { x > 0 ? at - 1 : -1, x < w - 1 ? at + 1 : -1, y > 0 ? at - w : -1,
            y < h - 1 ? at + w : -1 };
        for (int n : near)
            if (n >= 0 && !seen[size_t(n)]) {
                seen[size_t(n)] = 1;
                todo.push_back(n);
            }
    }
}

void ShapeSheet::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const QTransform t = view();
    p.setTransform(t);
    const QRect sheet = m_paint.rect();
    p.fillRect(sheet, Qt::white);
    p.setRenderHint(QPainter::SmoothPixmapTransform, t.m11() < 3);
    if (m_drawing && m_tool == Tool::Eraser) {
        QImage shown = m_paint;
        {
            QPainter q(&shown);
            drawStroke(q);
        }
        p.drawImage(0, 0, shown);
    } else {
        p.drawImage(0, 0, m_paint);
        if (m_drawing)
            drawStroke(p);
    }
    p.setClipRect(sheet);
    // The middle and the axes of symmetry.
    QPen guide(QColor(70, 130, 240, 120), 0, Qt::DashLine);
    p.setPen(guide);
    const double c = sheet.width() / 2.0;
    const int lines = m_symmetry == 2 ? 1 : m_symmetry == 4 ? 2 : m_symmetry >= 6 ? m_symmetry : 0;
    for (int i = 0; i < lines; ++i) {
        const double a = m_symmetry >= 6 ? 2 * kPi * i / m_symmetry - kPi / 2 : kPi / 2 * (i + 1);
        const QPointF d(std::cos(a) * c * 1.5, std::sin(a) * c * 1.5);
        p.drawLine(m_symmetry >= 6 ? QPointF(c, c) : QPointF(c, c) - d, QPointF(c, c) + d);
    }
    p.setClipping(false);
    p.setPen(QPen(Theme::colors().textDim, 0));
    p.setBrush(Qt::NoBrush);
    p.drawRect(sheet);
}

void ShapeSheet::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::MiddleButton) {
        m_panning = true;
        m_panFrom = event->position() - m_pan;
    } else if (event->button() == Qt::LeftButton && !m_tablet) {
        press(toSheet(event->position()), 1.0);
    }
}

void ShapeSheet::mouseMoveEvent(QMouseEvent *event)
{
    if (m_panning) {
        m_pan = event->position() - m_panFrom;
        update();
    } else if (!m_tablet) {
        move(toSheet(event->position()), 1.0);
    }
}

void ShapeSheet::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::MiddleButton)
        m_panning = false;
    else if (event->button() == Qt::LeftButton && !m_tablet)
        release(toSheet(event->position()));
}

void ShapeSheet::tabletEvent(QTabletEvent *event)
{
    const QPointF at = toSheet(event->position());
    const double pressure = Preferences::instance()->pressureCurve().map(event->pressure());
    if (event->type() == QEvent::TabletPress) {
        m_tablet = true;
        press(at, pressure);
    } else if (event->type() == QEvent::TabletMove) {
        move(at, pressure);
    } else if (event->type() == QEvent::TabletRelease) {
        release(at);
        m_tablet = false;
    }
    event->accept();
}

void ShapeSheet::wheelEvent(QWheelEvent *event)
{
    const QPointF under = toSheet(event->position());
    m_zoom = std::clamp(m_zoom * std::pow(1.0015, event->angleDelta().y()), 0.5, 16.0);
    m_pan += event->position() - view().map(under);
    update();
    event->accept();
}

// ---------------------------------------------------------------------------

QImage ShapeEditor::fromPage(const Document &doc)
{
    const Scene &scene = doc.scene();
    QImage page = Renderer::renderFrame(scene, doc.currentFrame(), 1.0, true)
                      .convertToFormat(QImage::Format_ARGB32);
    const QPointF corner = scene.cameraRect().topLeft();
    const SelectionMask &selection = doc.selection();
    int most = 0;
    QImage shape(page.size(), QImage::Format_Grayscale8);
    for (int y = 0; y < page.height(); ++y) {
        const auto *in = reinterpret_cast<const QRgb *>(page.constScanLine(y));
        uchar *to = shape.scanLine(y);
        for (int x = 0; x < page.width(); ++x) {
            // Dark paint comes out strong, light paint weaker.
            int v = qAlpha(in[x]) * (255 - qGray(in[x]) * 3 / 4) / 255;
            if (v && !selection.isEmpty())
                v = v * selection.valueAt(corner + QPointF(x + 0.5, y + 0.5)) / 255;
            to[x] = uchar(v);
            most = std::max(most, v);
        }
    }
    if (most < 8)
        return {};
    int left = page.width(), right = -1, top = page.height(), bottom = -1;
    for (int y = 0; y < shape.height(); ++y) {
        const uchar *row = shape.constScanLine(y);
        for (int x = 0; x < shape.width(); ++x)
            if (row[x] > 4) {
                left = std::min(left, x);
                right = std::max(right, x);
                top = std::min(top, y);
                bottom = std::max(bottom, y);
            }
    }
    const int w = right - left + 1, h = bottom - top + 1;
    const int side = std::max(w, h);
    QImage square(side, side, QImage::Format_Grayscale8);
    square.fill(0);
    for (int y = 0; y < h; ++y)
        std::copy_n(shape.constScanLine(top + y) + left, w, square.scanLine((side - h) / 2 + y) + (side - w) / 2);
    if (side > 1024)
        square = square.scaled(1024, 1024, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    return square;
}

ShapeEditor::ShapeEditor(QWidget *parent)
    : QWidget(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    m_title = new QLabel(this);
    m_title->setStyleSheet(QStringLiteral("font-weight: 600;"));
    root->addWidget(m_title);

    auto *tools = new QHBoxLayout;
    tools->setSpacing(2);
    auto *group = new QButtonGroup(this);
    m_sheet = new ShapeSheet(this);
    const struct {
        ShapeSheet::Tool tool;
        const char *name, *icon, *tip;
    } kTools[] = {
        { ShapeSheet::Tool::Pen, "shapePen", "tools/pencil", QT_TR_NOOP("Pen") },
        { ShapeSheet::Tool::Brush, "shapeBrush", "tools/brush", QT_TR_NOOP("Soft brush") },
        { ShapeSheet::Tool::Eraser, "shapeEraser", "tools/eraser", QT_TR_NOOP("Eraser") },
        { ShapeSheet::Tool::Fill, "shapeFill", "tools/paint", QT_TR_NOOP("Fill") },
        { ShapeSheet::Tool::Line, "shapeLine", "tools/line", QT_TR_NOOP("Line") },
        { ShapeSheet::Tool::Ellipse, "shapeEllipse", "tools/ellipse", QT_TR_NOOP("Ellipse") },
    };
    for (const auto &t : kTools) {
        auto *b = new kit::IconButton(QString::fromLatin1(t.icon), tr(t.tip), this);
        b->setObjectName(QString::fromLatin1(t.name));
        b->setCheckable(true);
        b->setChecked(t.tool == ShapeSheet::Tool::Pen);
        group->addButton(b);
        tools->addWidget(b);
        connect(b, &QToolButton::clicked, this, [this, tool = t.tool] { m_sheet->setTool(tool); });
    }
    tools->addSpacing(kit::px(10));
    auto button = [this, tools](const char *name, const char *icon, const QString &tip, auto run) {
        auto *b = new kit::IconButton(QString::fromLatin1(icon), tip, this);
        b->setObjectName(QString::fromLatin1(name));
        tools->addWidget(b);
        connect(b, &QToolButton::clicked, this, [b, run] { run(b); });
        return b;
    };
    button("shapeUndo", "actions/undo", tr("Undo"), [this](QWidget *) { m_sheet->undo(); });
    button("shapeRedo", "actions/redo", tr("Redo"), [this](QWidget *) { m_sheet->redo(); });
    button("shapeClear", "actions/delete", tr("Clear"), [this](QWidget *) { m_sheet->clear(); });
    button("shapeInvert", "actions/swap", tr("Swap paint and empty"), [this](QWidget *) { m_sheet->invert(); });
    tools->addSpacing(kit::px(10));
    button("shapeImport", "actions/import", tr("Take a picture file"), [this](QWidget *) {
        const QString path = QFileDialog::getOpenFileName(this, tr("Take a picture"), {},
            tr("Pictures (*.png *.jpg *.jpeg *.bmp *.webp *.tif *.tiff)"));
        if (path.isEmpty())
            return;
        QImageReader reader(path);
        const QSize size = reader.size();
        if (size.isValid() && qint64(size.width()) * size.height() > 64LL * 1024 * 1024)
            return;
        const QImage img = reader.read();
        if (!img.isNull())
            m_sheet->setPicture(shapeFromImage(img));
    });
    button("shapePaste", "actions/paste", tr("Paste"), [this](QWidget *) {
        const QImage img = QApplication::clipboard()->image();
        if (!img.isNull())
            m_sheet->setPicture(shapeFromImage(img));
    });
    m_fromPage = button("shapeFromPage", "actions/camera", tr("From canvas: the selection, or what is on the page"),
        [this](QWidget *) {
            if (!m_doc)
                return;
            const QImage img = fromPage(*m_doc);
            if (!img.isNull())
                m_sheet->setPicture(img);
        });
    m_fromPage->setEnabled(false);
    button("shapeLibrary", "actions/library", tr("Shapes that come along"),
        [this](QWidget *b) { pickFrom(m_grain ? brushGrains() : brushShapes(), b); });
    tools->addStretch();
    root->addLayout(tools);

    auto *middle = new QHBoxLayout;
    middle->addWidget(m_sheet, 1);
    m_side = new QWidget(this);
    auto *side = new QVBoxLayout(m_side);
    side->setContentsMargins(0, 0, 0, 0);
    side->addWidget(new QLabel(tr("Repeated"), m_side));
    m_tiles = new QLabel(m_side);
    m_tiles->setFixedSize(kit::px(216), kit::px(216));
    side->addWidget(m_tiles);
    auto *seamless = new QPushButton(tr("Hide the seams"), m_side);
    seamless->setObjectName(QStringLiteral("seamless"));
    connect(seamless, &QPushButton::clicked, this,
        [this] { m_sheet->setPicture(seamlessGrain(m_sheet->picture())); });
    side->addWidget(seamless);
    side->addStretch();
    middle->addWidget(m_side);
    root->addLayout(middle, 1);

    auto *bottom = new QHBoxLayout;
    auto *size = new kit::SliderBar(tr("Size"), 1, 200, 24, 0, this);
    size->setCurve(2);
    size->setObjectName(QStringLiteral("shapeSize"));
    connect(size, &kit::SliderBar::valueChanged, this, [this](double v) { m_sheet->setSize(v); });
    auto *strength = new kit::SliderBar(tr("Grey"), 0.05, 1, 1, 2, this);
    strength->setObjectName(QStringLiteral("shapeStrength"));
    connect(strength, &kit::SliderBar::valueChanged, this, [this](double v) { m_sheet->setStrength(v); });
    auto *symmetry = new kit::Choice(tr("Symmetry"), this);
    symmetry->setObjectName(QStringLiteral("shapeSymmetry"));
    symmetry->addItem(tr("Off"), 1);
    for (int n : { 2, 4, 6, 8 })
        symmetry->addItem(QString::number(n), n);
    connect(symmetry, &QComboBox::currentIndexChanged, this,
        [this, symmetry] { m_sheet->setSymmetry(symmetry->currentData().toInt()); });
    m_resolution = new kit::Choice(tr("Pixels"), this);
    m_resolution->setObjectName(QStringLiteral("shapeSide"));
    for (int n : { 512, 1024, 2048 })
        m_resolution->addItem(QString::number(n), n);
    connect(m_resolution, &QComboBox::currentIndexChanged, this,
        [this] { m_sheet->setSide(m_resolution->currentData().toInt()); });
    bottom->addWidget(size, 2);
    bottom->addWidget(strength, 2);
    bottom->addWidget(symmetry, 3);
    bottom->addWidget(m_resolution, 3);
    root->addLayout(bottom);

    auto *buttons = new QHBoxLayout;
    buttons->addStretch();
    auto *cancel = new QPushButton(tr("Back"), this);
    cancel->setObjectName(QStringLiteral("shapeCancel"));
    auto *ok = new QPushButton(tr("Use it"), this);
    ok->setObjectName(QStringLiteral("shapeUse"));
    ok->setDefault(true);
    buttons->addWidget(cancel);
    buttons->addWidget(ok);
    root->addLayout(buttons);
    connect(cancel, &QPushButton::clicked, this, &ShapeEditor::cancelled);
    connect(ok, &QPushButton::clicked, this, &ShapeEditor::accepted);
    connect(m_sheet, &ShapeSheet::changed, this, &ShapeEditor::updateTiles);
}

void ShapeEditor::setDocument(Document *doc)
{
    m_doc = doc;
    m_fromPage->setEnabled(doc != nullptr);
}

void ShapeEditor::open(const QString &title, const QImage &picture, bool grain)
{
    m_grain = grain;
    m_title->setText(title);
    m_side->setVisible(grain);
    const int wanted = picture.width() > 1024 ? 2048 : picture.width() > 512 ? 1024 : 512;
    m_sheet->setSide(wanted);
    m_resolution->setCurrentIndex(m_resolution->findData(wanted));
    m_sheet->setPicture(picture);
    setFocus();
}

QImage ShapeEditor::picture() const { return m_sheet->picture(); }

void ShapeEditor::updateTiles()
{
    if (!m_grain)
        return;
    const int cell = m_tiles->width() / 3;
    const QImage paint = asPaint(m_sheet->picture().scaled(cell, cell, Qt::IgnoreAspectRatio,
                                     Qt::SmoothTransformation),
        QSize(cell, cell));
    QImage out(cell * 3, cell * 3, QImage::Format_RGB32);
    out.fill(Qt::white);
    QPainter p(&out);
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 3; ++x)
            p.drawImage(x * cell, y * cell, paint);
    p.end();
    m_tiles->setPixmap(QPixmap::fromImage(out));
}

void ShapeEditor::pickFrom(const QVector<BrushPicture> &pictures, QWidget *anchor)
{
    auto *card = new kit::Card(window());
    auto *list = new QListWidget;
    list->setObjectName(QStringLiteral("shapeList"));
    list->setViewMode(QListView::IconMode);
    list->setResizeMode(QListView::Adjust);
    list->setMovement(QListView::Static);
    list->setIconSize({ kit::px(64), kit::px(64) });
    list->setGridSize({ kit::px(92), kit::px(88) });
    list->setFixedSize(kit::px(92) * 4 + kit::px(24), kit::px(88) * 4);
    kit::makeFlat(list);
    for (const BrushPicture &picture : pictures) {
        QImage shown(picture.image.size(), QImage::Format_RGB32);
        shown.fill(Qt::white);
        QPainter p(&shown);
        p.drawImage(0, 0, asPaint(picture.image, picture.image.size()));
        p.end();
        auto *item = new QListWidgetItem(QIcon(QPixmap::fromImage(shown)), picture.name, list);
        item->setData(Qt::UserRole, picture.image);
    }
    connect(list, &QListWidget::itemClicked, this, [this, card](QListWidgetItem *item) {
        m_sheet->setPicture(item->data(Qt::UserRole).value<QImage>());
        card->dismiss();
    });
    connect(card, &kit::Card::closed, card, &QObject::deleteLater);
    card->setContent(list);
    card->openAt(anchor, Qt::BottomEdge);
}

void ShapeEditor::keyPressEvent(QKeyEvent *event)
{
    if (event->matches(QKeySequence::Undo))
        m_sheet->undo();
    else if (event->matches(QKeySequence::Redo))
        m_sheet->redo();
    else if (event->matches(QKeySequence::Paste)) {
        const QImage img = QApplication::clipboard()->image();
        if (!img.isNull())
            m_sheet->setPicture(shapeFromImage(img));
    } else if (event->key() == Qt::Key_0) {
        m_sheet->fitView();
    } else {
        QWidget::keyPressEvent(event);
        return;
    }
    event->accept();
}

} // namespace wp
