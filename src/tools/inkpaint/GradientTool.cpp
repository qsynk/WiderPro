#include "app/CommandRegistry.h"
#include "canvas/CanvasView.h"
#include "tools/Tool.h"
#include "tools/ToolRegistry.h"
#include "tools/drawing/BarSupport.h"
#include "tools/inkpaint/GradientOps.h"
#include "tools/select/SelectionSupport.h"
#include "widgets/OptionsForm.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QElapsedTimer>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMainWindow>
#include <QMessageBox>
#include <QPainter>
#include <QProgressDialog>
#include <QPushButton>
#include <QSettings>

#include <algorithm>
#include <utility>

namespace wp {
namespace {
    using Mode = paint::Mode;
    QString runGradient(Document &doc, paint::Gradient g, QWidget *parent)
    {
        QProgressDialog progress(
            QObject::tr("Processing artwork…"), QObject::tr("Cancel"), 0, 101, parent);
        progress.setMinimumDuration(300);
        progress.setWindowModality(Qt::WindowModal);
        QElapsedTimer timer;
        timer.start();
        return paint::apply(doc, g, [&](int percent) {
            if (percent == 0 || percent == 100 || timer.elapsed() > 40) {
                progress.setValue(percent);
                timer.restart();
            }
            return !progress.wasCanceled();
        });
    }

    bool canAdjust(const AppContext &c)
    {
        if (!c.doc || !c.doc->currentDrawing() || c.doc->editingMask()
            || !c.doc->canEditCurrentLayer())
            return false;
        return sel::currentArtMode(c.doc) == ArtMode::Bitmap
            && !sel::currentArt(c.doc, *c.doc->currentDrawing()).bitmap.isNull();
    }

    void adjust(const AppContext &c, Mode mode)
    {
        if (!canAdjust(c))
            return;
        paint::Gradient g;
        g.mode = mode;
        if (mode == Mode::Threshold) {
            bool ok = false;
            g.threshold = QInputDialog::getInt(c.window, QObject::tr("Binarization"),
                QObject::tr("Threshold"), 128, 0, 255, 1, &ok);
            if (!ok)
                return;
        } else if (mode == Mode::Map) {
            g.stops = paint::stopsFor(*c.doc, Qt::white);
            const auto *s = c.doc->scene().palettes.resolve(c.doc->currentColor());
            if (!s || s->type == Swatch::Type::Solid) {
                auto end = QColorDialog::getColor(
                    Qt::white, c.window, QObject::tr("Gradient Map — Highlight Colour"));
                if (!end.isValid())
                    return;
                g.stops.last().second = end;
            }
        }
        const auto error = runGradient(*c.doc, g, c.window);
        if (!error.isEmpty())
            QMessageBox::warning(c.window, QObject::tr("Colour Adjustments"), error);
    }
}

class GradientTool final : public Tool {
    Q_OBJECT
public:
    QString id() const override { return QStringLiteral("gradient"); }
    QString name() const override { return tr("Gradient"); }
    Category category() const override { return Category::InkPaint; }
    int order() const override { return 42; }
    QString description() const override
    {
        return tr("Drag a gradient on bitmap art. Freeform uses the current colour at each click. "
                  "Enter applies and Esc cancels.");
    }
    void activate() override
    {
        if (!document())
            return;
        connect(document(), &Document::currentLayerChanged, this, &GradientTool::cancel);
        connect(document(), &Document::currentFrameChanged, this, &GradientTool::cancel);
        connect(document(), &Document::currentSubLayerChanged, this, &GradientTool::cancel);
        connect(document(), &Document::currentArtLayerChanged, this, &GradientTool::cancel);
        connect(document(), &Document::documentReset, this, &GradientTool::cancel);
    }
    void deactivate() override
    {
        cancel();
        if (document())
            document()->disconnect(this);
    }
    void press(const ToolEvent &e) override
    {
        if (e.button != Qt::LeftButton || !document())
            return;
        if (document()->editingMask() || sel::currentArtMode(document()) != ArtMode::Bitmap) {
            showMessage(tr("Select a bitmap art layer."));
            return;
        }
        if (m_g.mode == Mode::Freeform) {
            if (m_g.pins.size() >= 64) {
                showMessage(tr("The gradient already has 64 points."));
                return;
            }
            m_g.pins.append(
                { e.stagePos, document()->scene().palettes.colorOf(document()->currentColor()) });
        } else {
            m_g.from = m_g.to = e.stagePos;
            m_g.stops = paint::stopsFor(*document(), m_end);
            m_drag = true;
        }
        requestRepaint();
    }
    void move(const ToolEvent &e) override
    {
        if (m_drag) {
            m_g.to = e.stagePos;
            requestRepaint();
        }
    }
    void release(const ToolEvent &e) override
    {
        if (!m_drag)
            return;
        m_g.to = e.stagePos;
        commit();
    }
    bool wantsKey(const QKeyEvent *e) const override
    {
        return !m_g.pins.isEmpty()
            && (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter
                || e->key() == Qt::Key_Backspace);
    }
    bool keyPress(QKeyEvent *e) override
    {
        if (!wantsKey(e))
            return false;
        if (e->key() == Qt::Key_Backspace) {
            m_g.pins.removeLast();
            requestRepaint();
        } else
            commit();
        return true;
    }
    void cancel() override
    {
        m_drag = false;
        m_g.pins.clear();
        requestRepaint();
    }
    void paintOverlay(QPainter &p, const CanvasView &view) override
    {
        const auto xf = view.stageToView();
        p.setRenderHint(QPainter::Antialiasing);
        auto pin = [&](QPointF pos, QColor color) {
            p.setPen(QPen(Qt::black, 2));
            p.setBrush(color);
            p.drawEllipse(xf.map(pos), 6., 6.);
            p.setPen(QPen(Qt::white, 1));
            p.drawEllipse(xf.map(pos), 7., 7.);
        };
        if (m_drag) {
            const auto start = xf.map(m_g.from), end = xf.map(m_g.to);
            QLinearGradient line(start, end);
            line.setStops(m_g.stops);
            p.setPen(QPen(Qt::black, 7));
            p.drawLine(start, end);
            p.setPen(QPen(QBrush(line), 5));
            p.drawLine(start, end);
            if (m_g.mode == Mode::Radial) {
                const double radius = QLineF(start, end).length();
                p.setPen(QPen(Qt::white, 1, Qt::DashLine));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(start, radius, radius);
            }
            pin(m_g.from, m_g.stops.first().second);
            pin(m_g.to, m_g.stops.last().second);
        }
        for (const auto &v : std::as_const(m_g.pins))
            pin(v.first, v.second);
    }
    QWidget *createOptionsWidget(QWidget *parent) override
    {
        auto *f = new OptionsForm(parent);
        f->addSection(name());
        f->addCombo(tr("Shape"), modes(), int(m_g.mode), [this](int i) { setMode(i); });
        if (m_g.mode != Mode::Freeform) {
            f->addColor(tr("End colour"), m_end, [this](QColor c) { m_end = c; });
            f->addCheck(
                tr("Perceptual blend"), m_g.perceptual, [this](bool on) { m_g.perceptual = on; });
            f->addNote(tr("Choose a gradient swatch to use all of its colour stops."));
        } else {
            f->addNote(tr("Choose a colour for each point. Backspace removes the last point. Enter "
                          "fills the area."));
            auto *b = new QPushButton(tr("Apply Gradient"), f);
            connect(b, &QPushButton::clicked, this, &GradientTool::commit);
            f->addFullWidthWidget(b);
        }
        f->addCheck(tr("Dither"), m_g.dither, [this](bool on) {
            m_g.dither = on;
            emit optionsChanged();
        });
        f->addStretch();
        return f;
    }
    QWidget *createOptionsBar(QWidget *parent) override
    {
        QHBoxLayout *layout = nullptr;
        auto *w = bar::row(parent, &layout);
        layout->addWidget(makeBarCombo(
            tr("Shape"), modes(), int(m_g.mode), [this](int i) { setMode(i); }, nullptr, w));
        auto *b = new QPushButton(m_g.mode == Mode::Freeform ? tr("Apply") : tr("End colour…"), w);
        connect(b, &QPushButton::clicked, this, [this] {
            if (m_g.mode == Mode::Freeform) {
                commit();
                return;
            }
            const auto c = QColorDialog::getColor(
                m_end, canvas(), tr("End Colour"), QColorDialog::ShowAlphaChannel);
            if (c.isValid()) {
                m_end = c;
                emit optionsChanged();
            }
        });
        layout->addWidget(b);
        auto *dither = new QCheckBox(tr("Dither"), w);
        dither->setChecked(m_g.dither);
        connect(dither, &QCheckBox::toggled, this, [this](bool on) {
            m_g.dither = on;
            emit optionsChanged();
        });
        layout->addWidget(dither);
        return w;
    }
    void saveSettings(QSettings &s) const override
    {
        s.setValue("mode", int(m_g.mode));
        s.setValue("end", m_end);
        s.setValue("dither", m_g.dither);
        s.setValue("perceptual", m_g.perceptual);
    }
    void loadSettings(QSettings &s) override
    {
        m_g.mode = Mode(std::clamp(s.value("mode").toInt(), 0, 2));
        m_end = s.value("end", QColor(Qt::white)).value<QColor>();
        m_g.dither = s.value("dither").toBool();
        m_g.perceptual = s.value("perceptual").toBool();
    }

private:
    void commit()
    {
        if (!document())
            return;
        if (m_g.mode == Mode::Freeform && m_g.pins.size() < 2) {
            showMessage(tr("Place at least two colour points."));
            return;
        }
        const auto copy = m_g;
        cancel();
        auto error = runGradient(*document(), copy, canvas());
        if (!error.isEmpty())
            showMessage(error);
    }
    QStringList modes() const { return { tr("Linear"), tr("Radial"), tr("Freeform") }; }
    void setMode(int index)
    {
        cancel();
        m_g.mode = Mode(std::clamp(index, 0, 2));
        emit optionsChanged();
    }
    QColor m_end = Qt::white;
    paint::Gradient m_g;
    bool m_drag = false;
};

WP_REGISTER_TOOL(GradientTool)
WP_REGISTER_COMMAND({ "drawing.gradientMap", QT_TRANSLATE_NOOP("wp::Commands", "Gradient Map…"),
    "Drawing/Colour Adjustments", 100, { }, [](const AppContext &c) { adjust(c, Mode::Map); },
    canAdjust })
WP_REGISTER_COMMAND({ "drawing.threshold", QT_TRANSLATE_NOOP("wp::Commands", "Binarization…"),
    "Drawing/Colour Adjustments", 101, { }, [](const AppContext &c) { adjust(c, Mode::Threshold); },
    canAdjust })
WP_REGISTER_COMMAND({ "drawing.invert", QT_TRANSLATE_NOOP("wp::Commands", "Invert Colours"),
    "Drawing/Colour Adjustments", 102, { }, [](const AppContext &c) { adjust(c, Mode::Invert); },
    canAdjust })

} // namespace wp
#include "GradientTool.moc"
