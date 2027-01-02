#pragma once
#include "core/rig/Rig.h"
#include "tools/Tool.h"

#include <memory>
#include <optional>

namespace wp {
class Scene;
class RigTool final : public Tool {
public:
    enum Mode { Rest, Turn, Pull, Weights };
    QString id() const override { return "rig"; }
    QString name() const override { return tr("Character Rig"); }
    QString description() const override { return tr("Place joints, turn a limb or pull a hand."); }
    Category category() const override { return Category::Animation; }
    int order() const override { return 35; }
    const Scene *restPreview();
    void activate() override;
    void deactivate() override { cancel(); }
    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void cancel() override;
    void paintOverlay(QPainter &, const CanvasView &) override;
    QWidget *createOptionsWidget(QWidget *) override;
    QWidget *createOptionsBar(QWidget *) override;
    bool hasBrushSize() const override { return mode == Weights; }
    double brushSize() const override { return m_size; }
    double brushCursorSize() const override { return mode == Weights ? m_size : 0; }
    void setBrushSize(double size) override;
    void select(int i);
    void setMode(Mode next);
    Mode mode = Rest;
    int selected = -1, links = 2, bend = -1;
    bool stretch = false;

private:
    Uid m_layer = 0;
    int m_frame = -1, m_drag = -1;
    double m_size = 48;
    bool m_root = false;
    QPointF m_press;
    std::optional<QPointF> m_start;
    std::shared_ptr<Scene> m_rest;
    quint64 m_revision = 0;
    Uid m_restLayer = 0;
    int m_restFrame = -1;
    Rig m_before;
    QString m_key;
};
QWidget *rigPanel(Document *doc, RigTool *tool, QWidget *parent);
}
