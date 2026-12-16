#pragma once

#include "tools/Tool.h"
#include "tools/inkpaint/FillOps.h"

#include <QTimer>
#include <QVector>

namespace wp {

// Speedfill (TVPaint): scribble a stroke and every closed zone it touches is
// filled with the current colour, on vector and bitmap art. "Carry to
// following drawings" repeats the same scribble on the next N drawings of the
// layer, or on every drawing in the cell selection.
class SpeedFillTool : public Tool {
    Q_OBJECT

public:
    struct Settings {
        int carryMode = 0; // 0 Off, 1 Next N drawings, 2 Cell selection range
        int carryCount = 3;
    };

    SpeedFillTool();

    QString id() const override { return QStringLiteral("speedfill"); }
    QString name() const override { return tr("Speedfill"); }
    Category category() const override { return Category::InkPaint; }
    int order() const override { return 50; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Alt+K")); }
    QString description() const override
    {
        return tr("Scribble over zones to fill every closed zone the stroke touches with the "
                  "current colour. Optionally repeat on the following drawings.");
    }
    QCursor cursor() const override { return Qt::PointingHandCursor; }

    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void cancel() override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    QWidget *createOptionsBar(QWidget *parent) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    static Settings &settings();

    // Fills the zones under a scribble (stage coordinates). Public so tests
    // and scripts can drive it. `async` runs on the worker queue.
    bool speedFill(const QVector<QPointF> &scribble, bool async = false);

private:
    void changed() { m_notify.start(); }

    QVector<QPointF> m_scribble;
    bool m_active = false;
    QTimer m_notify;
};

} // namespace wp
