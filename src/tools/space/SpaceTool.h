#pragma once

// Working in 3D on the canvas. One tool: drag a hand or foot to pose, drag a
// body to move it, drag beside them to turn the view. Handles move, turn and
// resize objects. The picture follows the hand: drafts are drawn on a thread
// while dragging and the full picture when the hand rests; the drawing itself
// changes once, when the gesture ends.

#include "app/space/SpaceLive.h"
#include "tools/Tool.h"
#include "tools/space/SpaceScene.h"

#include <QImage>
#include <QPointer>
#include <QTimer>

#include <functional>
#include <optional>

namespace wp::space {

class SpaceBar;

class SpaceTool : public Tool {
    Q_OBJECT

public:
    enum class Mode { Pose, Move, Turn, Size, Shape };
    enum class Element { Points, Edges, Faces };
    enum class Brush { None, Draw, Smooth, Grab, Inflate, Pinch, Flatten };
    // A modelling step whose amounts can still be changed: the panel shows its
    // controls until something else happens.
    struct Step {
        struct Amount {
            QString label;
            double min, max, value;
            int decimals;
        };
        QString name;
        QVector<Amount> amounts;
        std::function<QString(const QVector<double> &)> script;
    };
    enum class Space { World, Local };
    enum class Pivot { Origin, Middle, World };
    // What a handle of the gizmo does: along or about an axis, or freely.
    enum class Handle { None, X, Y, Z, Free };

    SpaceTool();
    ~SpaceTool() override;

    QString id() const override { return QStringLiteral("space"); }
    QString name() const override { return tr("3D"); }
    Category category() const override { return Category::Animation; }
    int order() const override { return 20; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Shift+D")); }
    QString description() const override
    {
        return tr("Drag a hand or foot to pose, a body to move it, and beside them to turn the "
                  "view. Shift moves the view, the wheel goes closer.");
    }
    QCursor cursor() const override { return Qt::ArrowCursor; }

    void activate() override;
    void deactivate() override;
    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void hover(const ToolEvent &e) override;
    void doubleClick(const ToolEvent &e) override;
    void cancel() override;
    bool wheel(const ToolEvent &e, double steps) override;
    bool wantsKey(const QKeyEvent *e) const override;
    bool keyPress(QKeyEvent *e) override;
    bool handleEditAction(EditAction action) override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    // Also how clients change them: `set tool.grid 0`.
    void saveSettings(QSettings &settings) const override;
    void loadSettings(QSettings &settings) override;

    // --- What the bar and the panel use --------------------------------------
    static SpaceTool *of(ToolManager *tools);
    Mode mode() const { return m_mode; }
    void setMode(Mode mode);
    Uid layer() const; // 0: none
    // The scene of the 3D layer as it is shown now; null without one.
    const SceneView &scene();
    int chosen() const { return m_object; }
    QString chosenBone() const { return m_bone; }
    void choose(int object, const QString &bone = {});
    bool grid() const { return m_grid; }
    void setGrid(bool on);
    bool snap() const { return m_snap; }
    void setSnap(bool on);
    Space axes() const { return m_axes; }
    void setAxes(Space axes);
    Pivot pivot() const { return m_pivot; }
    void setPivot(Pivot pivot);
    // A camera of one's own to look around with; the page keeps its picture.
    bool isFreeView() const { return m_free.has_value(); }
    void setFreeView(bool on);
    // The view from a side: degrees about the upright axis and above the floor.
    void lookFrom(double azimuth, double elevation);
    // Brings the chosen object, or all of them, into the picture.
    void frameChosen();
    // A change that is being dragged somewhere else, such as a slider of the
    // panel: shown like a drag on the canvas, and one undo step when it ends.
    // `script` is applied to the scene as it was before the first preview.
    void preview(const QString &script, const QString &text);
    void commitPreview();
    // The next four lines drawn set the camera: two along one direction of the
    // floor, then two along the other.
    void startMatch();
    bool isMatching() const { return m_matching; }
    // --- Modelling (SpaceShape.cpp) ------------------------------------------
    Element element() const { return m_element; }
    void setElement(Element element);
    Brush brush() const { return m_brush; }
    void setBrush(Brush brush);
    double brushRadius() const { return m_radius; } // Metres
    void setBrushRadius(double metres) { m_radius = metres; }
    double brushStrength() const { return m_strength; }
    void setBrushStrength(double strength) { m_strength = strength; }
    bool brushMirrors() const { return m_mirror; }
    void setBrushMirrors(bool on) { m_mirror = on; }
    bool boxSelects() const { return m_box; }
    void setBoxSelects(bool on);
    // The next drag cuts the chosen object along the line drawn.
    void startKnife();
    // The object parts are chosen on; 0 when the chosen one has none.
    int shapedObject();
    // Chooses parts: a `sel ...` operation on the chosen object.
    bool select(const QString &operation);
    // How many parts are chosen.
    int chosenParts();
    // One operation on the chosen parts, as a step that can be adjusted.
    bool run(const Step &step);
    const Step *lastStep() const;
    void adjust(int amount, double value); // Live
    void adjusted(); // The control was let go
    // True while a picture is still being drawn or waited for.
    bool isSettling() const;
    const Live &live() const { return m_live; }

    // Where things lie on the canvas (also for tests).
    std::optional<QPointF> jointInView(const QString &bone);
    std::optional<QPointF> handleInView(Handle handle);
    QString readout() const { return m_readout; }

signals:
    void sceneShownChanged(); // The layer, its scene or the choice is another

private:
    enum class Drag { None, Wait, Orbit, Pan, Dolly, Joint, Twist, Body, Gizmo, Panel, Parts, Box, Knife, Sculpt, Match };

    struct Gesture {
        Drag drag = Drag::None;
        Drag wanted = Drag::None; // While waiting to see whether it is a click
        bool moved = false;
        QPointF press, at;
        std::shared_ptr<const Scene3D> base; // Posed, as the gesture began
        std::shared_ptr<Scene3D> working;
        quint64 shown = 0; // Revision of the layer's own scene
        QString values; // Its animated values at this frame
        Camera camera;
        Joint joint;
        Item item;
        Vec anchor {}; // The point dragged, in the world
        Vec normal {};
        Handle handle = Handle::None;
        double angle = 0;
        QString label; // Of a change from the panel
        QString mergeKey;
        int object = 0; // Being sculpted
        QPointF dab; // Where the last dab went
    };

    struct Cube; // The little cube that shows the side one looks from

    void refresh();
    void clearChoice();
    void beginGesture(Drag drag, const QPointF &at);
    void apply(const ToolEvent &e);
    void show(const QString &script);
    void finishGesture();
    void askPicture(bool draft);
    void pictureReady(const QImage &picture, bool draft, quint64 tag);
    void freeChanged(bool draft);
    void setCamera(const Camera &camera, const QString &text, const QString &mergeKey);

    QSize frameSize() const;
    QTransform pictureToView() const;
    double pictureScale() const; // Device pixels per pixel of the frame
    Vec pivotOf(const Item &item) const;
    Vec handleAxis(Handle handle, const Item &item) const;
    Vec handleAxisIn(const SceneView &scene, Handle handle, const Item &item) const;
    double gizmoLength(const Vec &origin) const; // Metres
    Handle handleAt(const QPointF &at);
    const Joint *jointAt(const QPointF &at);
    QRectF cubeRect() const;
    int cubeFace(const QPointF &at) const;
    QVector<QPair<QString, QRectF>> emptyButtons() const;
    bool offersNew() const;
    void paintGrid(QPainter &p);
    void paintJoints(QPainter &p);
    void paintGizmo(QPainter &p);
    void paintCube(QPainter &p);
    void paintBox(QPainter &p, const Item &item, const QColor &colour);
    void leaveForDrawing();

    // SpaceShape.cpp
    bool pressShape(const ToolEvent &e);
    bool applyShape(const ToolEvent &e);
    bool releaseShape(const ToolEvent &e);
    void paintShape(QPainter &p);
    void dab(const ToolEvent &e);
    std::shared_ptr<const Scene3D> cage(); // The chosen object without modifiers
    QString onObject(const QString &operation); // With the chosen object current

    Element m_element = Element::Faces;
    Brush m_brush = Brush::None;
    double m_radius = 0.2, m_strength = 0.5;
    bool m_mirror = false, m_box = false, m_knife = false;
    bool m_matching = false;
    QVector<QLineF> m_matchLines; // Stage coordinates
    std::optional<Step> m_step;
    std::shared_ptr<const Scene3D> m_stepBase;
    quint64 m_stepResult = 0; // Revision of the layer after the step
    QString m_stepKey;
    std::shared_ptr<const Scene3D> m_cage;
    quint64 m_cageOf = 0;
    int m_cageObject = 0;

    Mode m_mode = Mode::Pose;
    Space m_axes = Space::World;
    Pivot m_pivot = Pivot::Origin;
    bool m_grid = true;
    bool m_snap = false;
    int m_object = 0;
    QString m_bone;
    std::optional<Camera> m_free;
    QImage m_freeImage;

    SceneView m_scene;
    Uid m_layer = 0;
    quint64 m_seenRevision = 0;
    QString m_seenValues;
    std::shared_ptr<const Scene3D> m_posed;

    Gesture m_gesture;
    int m_serial = 0; // Of gestures and changes, for merge keys
    quint64 m_wish = 0; // Of the newest picture asked for
    quint64 m_wishFrom = 0; // Pictures older than this are stale
    bool m_awaiting = false;
    // Of the scene after the gesture, while its full picture is made.
    quint64 m_standRevision = 0;
    QString m_standValues;
    QImage m_lastDraft;
    Live m_live;
    QTimer m_rest, m_previewEnd;
    QString m_typed, m_readout;
    int m_hoverFace = -1;
    QString m_hoverBone;
    int m_hoverObject = 0;
    Handle m_hoverHandle = Handle::None;
    QPointer<SpaceBar> m_bar;
    QVector<QMetaObject::Connection> m_connections;
    int m_wheel = 0;
    qint64 m_wheelAt = 0;
};

} // namespace wp::space
