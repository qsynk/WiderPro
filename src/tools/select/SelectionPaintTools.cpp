#include "canvas/CanvasView.h"
#include "tools/Tool.h"
#include "tools/ToolRegistry.h"
#include "tools/drawing/BarSupport.h"
#include "tools/select/SelectionPaint.h"
#include "widgets/OptionsForm.h"

#include <QPainter>
#include <QPainterPathStroker>
#include <QSettings>
#include <QTimer>

#include <algorithm>
#include <cmath>

namespace wp {

class SelectionPenTool final : public Tool {
    Q_OBJECT
    QTimer m_notify;

public:
    SelectionPenTool()
    {
        // Keep the options bar alive while a slider is being dragged.
        m_notify.setSingleShot(true);
        m_notify.setInterval(300);
        connect(&m_notify, &QTimer::timeout, this, &Tool::optionsChanged);
    }
    QString id() const override { return QStringLiteral("selectionpen"); }
    QString name() const override { return tr("Selection Pen"); }
    Category category() const override { return Category::Selection; }
    int order() const override { return 21; }
    QString description() const override
    {
        return tr("Paint the red selection. Hold Alt to erase. Press Q to leave Quick Mask.");
    }
    bool hasBrushSize() const override { return true; }
    double brushSize() const override { return m_size; }
    double brushCursorSize() const override { return m_size; }
    void setBrushSize(double size) override
    {
        m_size = std::clamp(size, 1., 500.);
        m_notify.start();
        requestRepaint();
    }
    void press(const ToolEvent &e) override
    {
        if (!document() || e.button != Qt::LeftButton)
            return;
        m_removing = m_erase || e.isEraserTip || e.modifiers.testFlag(Qt::AltModifier);
        m_serial = document()->editSerial();
        m_diameter = m_size;
        m_drawing = true;
        m_path = QPainterPath(e.stagePos);
        requestRepaint();
    }
    void move(const ToolEvent &e) override
    {
        if (m_drawing && m_path.currentPosition() != e.stagePos) {
            m_path.lineTo(e.stagePos);
            requestRepaint();
        }
    }
    void release(const ToolEvent &e) override
    {
        if (!m_drawing)
            return;
        move(e);
        auto *doc = document();
        if (!doc || doc->editSerial() != m_serial || (m_removing && !doc->hasSelection())) {
            cancel();
            return;
        }
        QPainterPath shape;
        if (m_path.elementCount() == 1)
            shape.addEllipse(m_path.currentPosition(), m_diameter * .5, m_diameter * .5);
        else {
            QPainterPathStroker stroke;
            stroke.setWidth(m_diameter);
            stroke.setCapStyle(Qt::RoundCap);
            stroke.setJoinStyle(Qt::RoundJoin);
            shape = stroke.createStroke(m_path);
        }
        cancel();
        const auto area = shape.boundingRect();
        if (area.width() * area.height() > 64 * 1024 * 1024) {
            showMessage(tr("This stroke covers too large an area."));
            return;
        }
        auto added = SelectionMask::fromPath(shape, true);
        if (added.isEmpty())
            return;
        using Op = SelectionMask::Op;
        const auto &sel = doc->selection();
        if (!sel.isEmpty() && !m_removing) {
            const auto bounds = sel.bounds().united(added.bounds());
            if (bounds.width() * bounds.height() / (sel.scale * sel.scale) > 100000000.) {
                showMessage(tr("The selection would be too large."));
                return;
            }
        }
        doc->setSelection(sel.combine(added, m_removing ? Op::Subtract : Op::Add),
            m_removing ? tr("Erase Selection") : tr("Selection Pen"));
    }
    void cancel() override
    {
        m_drawing = false;
        m_path = { };
        requestRepaint();
    }
    void deactivate() override
    {
        cancel();
        m_tint = { };
        m_key = 0;
    }
    void paintOverlay(QPainter &p, const CanvasView &view) override
    {
        if (!document())
            return;
        const auto &sel = document()->selection();
        const QColor tint(245, 51, 80, 105);
        p.setTransform(view.stageToView());
        if (!sel.isEmpty()) {
            const QRectF bounds(sel.origin, QSizeF(sel.alpha.size()) * sel.scale);
            if (sel.outsideSelected) {
                QPainterPath outside;
                outside.addRect(p.transform().inverted().mapRect(QRectF(view.rect())));
                outside.addRect(bounds);
                p.fillPath(outside, tint);
            }
            if (sel.alpha.cacheKey() != m_key) {
                // A palette lookup keeps the overlay at one byte per pixel.
                m_tint = sel.alpha.copy();
                if (m_tint.reinterpretAsFormat(QImage::Format_Indexed8)) {
                    QList<QRgb> table;
                    for (int i = 0; i < 256; ++i)
                        table.append(
                            qRgba(tint.red(), tint.green(), tint.blue(), i * tint.alpha() / 255));
                    m_tint.setColorTable(table);
                }
                m_key = sel.alpha.cacheKey();
            }
            p.drawImage(bounds, m_tint);
        }
        if (m_drawing) {
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(QPen(m_removing ? QColor(34, 170, 240, 160) : tint, m_diameter, Qt::SolidLine,
                Qt::RoundCap, Qt::RoundJoin));
            if (m_path.elementCount() == 1)
                p.drawPoint(m_path.currentPosition());
            else
                p.drawPath(m_path);
        }
    }
    QWidget *createOptionsWidget(QWidget *parent) override
    {
        auto *f = new OptionsForm(parent);
        f->addSection(tr("Quick Mask"));
        f->addSlider(
            tr("Size"), 1, 500, m_size, 1, [this](double v) { setBrushSize(v); }, tr(" px"));
        f->addCheck(tr("Erase selection"), m_erase, [this](bool on) {
            m_erase = on;
            m_notify.start();
        });
        f->addNote(description());
        f->addStretch();
        return f;
    }
    QWidget *createOptionsBar(QWidget *parent) override
    {
        QHBoxLayout *layout = nullptr;
        auto *barWidget = bar::row(parent, &layout);
        auto *size = new BarSlider(tr("Size"), 1, 500, m_size, 1, tr(" px"), 2, barWidget);
        connect(size, &BarSlider::valueChanged, this, &SelectionPenTool::setBrushSize);
        layout->addWidget(size);
        layout->addWidget(makeBarCombo(
            tr("Mode"), { tr("Add"), tr("Erase") }, int(m_erase),
            [this](int i) {
                m_erase = i != 0;
                m_notify.start();
            },
            nullptr, barWidget));
        return barWidget;
    }
    void loadSettings(QSettings &s) override
    {
        m_size = std::clamp(s.value("size", 24.).toDouble(), 1., 500.);
    }
    void saveSettings(QSettings &s) const override { s.setValue("size", m_size); }

private:
    double m_size = 24, m_diameter = 24;
    bool m_erase = false, m_removing = false, m_drawing = false;
    quint64 m_serial = 0;
    QPainterPath m_path;
    qint64 m_key = 0;
    QImage m_tint;
};

class ColourGamutTool final : public Tool {
    Q_OBJECT
    QTimer m_notify;

public:
    ColourGamutTool()
    {
        // Keep the options bar alive while a slider is being dragged.
        m_notify.setSingleShot(true);
        m_notify.setInterval(300);
        connect(&m_notify, &QTimer::timeout, this, &Tool::optionsChanged);
    }
    QString id() const override { return QStringLiteral("colourgamut"); }
    QString name() const override { return tr("Select Colour Gamut"); }
    Category category() const override { return Category::Selection; }
    int order() const override { return 22; }
    QString description() const override
    {
        return tr("Pick a colour anywhere to select every match. Shift adds, Alt subtracts and "
                  "Shift+Alt intersects.");
    }
    void press(const ToolEvent &e) override
    {
        if (document() && e.button == Qt::LeftButton
            && !selops::selectGamut(*document(), e.stagePos, m_refer, m_tolerance,
                selops::opFromModifiers(e.modifiers)))
            showMessage(tr("Choose a pixel within the work area."));
    }
    QWidget *createOptionsWidget(QWidget *parent) override
    {
        auto *f = new OptionsForm(parent);
        f->addSection(name());
        f->addCombo(tr("Refer to"), sources(), int(m_refer), [this](int i) { setSource(i); });
        f->addSlider(
            tr("Tolerance"), 0, 255, m_tolerance, 0, [this](double v) { setTolerance(v); });
        f->addNote(description());
        f->addStretch();
        return f;
    }
    QWidget *createOptionsBar(QWidget *parent) override
    {
        QHBoxLayout *layout = nullptr;
        auto *w = bar::row(parent, &layout);
        layout->addWidget(makeBarCombo(
            tr("Refer to"), sources(), int(m_refer), [this](int i) { setSource(i); }, nullptr, w));
        auto *tol = new BarSlider(tr("Tolerance"), 0, 255, m_tolerance, 0, { }, 1, w);
        connect(tol, &BarSlider::valueChanged, this, &ColourGamutTool::setTolerance);
        layout->addWidget(tol);
        return w;
    }
    void saveSettings(QSettings &s) const override
    {
        s.setValue("source", int(m_refer));
        s.setValue("tolerance", m_tolerance);
    }
    void loadSettings(QSettings &s) override
    {
        m_refer = selops::Refer(std::clamp(s.value("source", 1).toInt(), 0, 2));
        m_tolerance = std::clamp(s.value("tolerance", 15).toInt(), 0, 255);
    }

private:
    QStringList sources() const
    {
        return { tr("Editing layer"), tr("All visible layers"), tr("Reference layers") };
    }
    void setSource(int i)
    {
        m_refer = selops::Refer(std::clamp(i, 0, 2));
        m_notify.start();
    }
    void setTolerance(double v)
    {
        m_tolerance = std::clamp(qRound(v), 0, 255);
        m_notify.start();
    }
    selops::Refer m_refer = selops::Refer::AllVisible;
    int m_tolerance = 15;
};

WP_REGISTER_TOOL(SelectionPenTool)
WP_REGISTER_TOOL(ColourGamutTool)
} // namespace wp

#include "SelectionPaintTools.moc"
