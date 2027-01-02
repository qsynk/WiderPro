#pragma once

// A page of the 3D panel. It is built when what it is about changes, and only
// brought up to date otherwise, so that a control stays under the pen.

#include "app/space/SpaceDoc.h"
#include "panels/PanelRegistry.h"
#include "tools/space/SpaceTool.h"
#include "widgets/OptionsForm.h"

#include <QPointer>

#include <functional>
#include <vector>

class QGridLayout;

namespace wp::space {

class SpaceForm : public OptionsForm {
    Q_OBJECT

public:
    SpaceForm(const AppContext &ctx, SpaceTool &tool, QWidget *parent = nullptr);

    // Puts the values of the scene into the controls.
    void update();

protected:
    using Read = std::function<double()>;
    using Write = std::function<QString(double)>; // The operations for a value

    Document &document() const { return *m_ctx.doc; }
    const SceneView &scene() const { return m_tool.scene(); }
    // One undo step for `script`; a message when the engine refuses it.
    bool act(const QString &script, const QString &text);
    void say(const QString &text) const;
    // A number of the scene: shown while it is dragged, one undo step after.
    SliderSpin *number(const QString &label, double min, double max, int decimals, const Read &read,
        const Write &write, const QString &suffix = {});
    QCheckBox *flag(const QString &label, const std::function<bool()> &read,
        const std::function<QString(bool)> &write, const QString &tip = {});
    // Buttons side by side, wrapping after `columns`.
    struct Button {
        QString text;
        QString iconName;
        QString tip;
        std::function<void()> run;
    };
    void buttons(const QVector<Button> &buttons, int columns = 2);
    void onUpdate(std::function<void()> fn) { m_updates.push_back(std::move(fn)); }

    AppContext m_ctx;
    SpaceTool &m_tool;

private:
    std::vector<std::function<void()>> m_updates;
};

// The pages.
SpaceForm *objectsForm(const AppContext &ctx, SpaceTool &tool, QWidget *parent);
SpaceForm *poseForm(const AppContext &ctx, SpaceTool &tool, QWidget *parent);
SpaceForm *shapeForm(const AppContext &ctx, SpaceTool &tool, QWidget *parent);
SpaceForm *lookForm(const AppContext &ctx, SpaceTool &tool, QWidget *parent);

// What the lights of the look page are there for.
QString lookSignature(const SceneView &scene);

// The figure the pose page is about: the chosen one, else the only or first.
int poseFigure(const SceneView &scene, int chosen);

} // namespace wp::space
