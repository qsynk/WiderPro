#pragma once

#include "tools/Tool.h"
#include "tools/inbetween/InbetweenOps.h"

#include <optional>

namespace wp {

// Shows how the lines of two key drawings are paired, lets the artist correct a
// pair by clicking a line of the first and then one of the second, and makes the
// drawings between them.
class InbetweenTool : public Tool {
    Q_OBJECT

public:
    QString id() const override { return QStringLiteral("inbetween"); }
    QString name() const override { return tr("In-between"); }
    Category category() const override { return Category::Animation; }
    int order() const override { return 20; }
    QString description() const override
    {
        return tr("Makes the drawings between two key drawings. To correct a pair, click a red line "
                  "and then the blue one it belongs to. Return makes them.");
    }

    void press(const ToolEvent &e) override;
    void cancel() override;
    bool wantsKey(const QKeyEvent *e) const override;
    bool keyPress(QKeyEvent *e) override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    void activate() override;
    void deactivate() override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    void make();
    // The pairs as they would be used now.
    QVector<geom::ShapePair> pairs() const;

private:
    struct Keys {
        const Layer *layer = nullptr;
        inbetween::Keys keys;
        const Drawing *a = nullptr;
        const Drawing *b = nullptr;
        explicit operator bool() const { return a && b; }
    };
    Keys here() const;

    inbetween::Options m_options;
    std::optional<geom::ShapeRef> m_chosen; // A line of the first key
    QString m_of; // The keys the corrections belong to
    bool m_connected = false;
};

} // namespace wp
