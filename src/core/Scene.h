#pragma once

#include "core/CameraRig.h"
#include "core/Pages.h"
#include "core/Animation.h"
#include "core/DrawingHistory.h"
#include "core/Guide.h"
#include "core/Layer.h"
#include "core/nodes/NodeGraph.h"
#include "core/Palette.h"
#include "core/Timesheet.h"
#include "core/SoundTrack.h"

#include <QColor>
#include <QImage>
#include <QRectF>
#include <QVector>

#include <functional>
#include <map>
#include <memory>

namespace wp {

// The whole animation: settings, palettes, layer tree, camera and guides.
// Scene coordinates: pixels at 100% camera zoom, origin at the camera centre,
// +x right, +y down.
// Procedural camera shake (quake): smooth noise on the camera position and roll.
struct CameraShake {
    bool enabled = false;
    double amplitude = 12.0; // Stage units (pixels at 100%)
    double rotation = 0.5; // Degrees
    double frequency = 12.0; // Shakes per second
    int seed = 1;
    int startFrame = 0;
    int endFrame = -1; // -1 = until the end
    double decay = 0.0; // 0 = constant; > 0 fades out towards endFrame
};

// Everything about the cameras that one undo step keeps.
struct CameraState {
    LayerTransform move; // Of camera A
    CameraRig rig;
    CameraShake shake;
    LayerTransform &transform(int camera)
    {
        return camera > 0 && camera <= rig.others.size() ? rig.others[camera - 1].move : move;
    }
};

// Colour model / colour designation sheet shown by the Colour Model panel
// (G124); stored in the project.
struct ColourModel {
    QImage image;
    QString name;
    bool isEmpty() const { return image.isNull(); }
};

// A named place on the ruler.
struct FrameFlag {
    int frame = 0;
    QString name;
    QColor colour;
    bool operator==(const FrameFlag &) const = default;
};

// What the timeline's ruler carries: flags and the frames that play.
struct TimelineMarks {
    QVector<FrameFlag> flags; // Sorted by frame, one per frame
    int playStart = -1; // -1 = the first frame
    int playEnd = -1; // -1 = the last frame
    bool followContent = false; // Playing ends with the last drawing
    bool locked = false; // The flags stay as they are (G156)
};

// Which layers are seen, and how strongly, saved under a name.
struct LayerSet {
    struct Entry {
        Uid uid = 0;
        bool visible = true;
        double opacity = 100.0; // Percent
        bool operator==(const Entry &) const = default;
    };
    QString name;
    QVector<Entry> entries;
    bool operator==(const LayerSet &) const = default;
};

class Scene {
public:
    Scene();
    ~Scene();
    Scene(const Scene &) = delete;
    Scene &operator=(const Scene &) = delete;

    QString name;
    int width = 1920;
    int height = 1080;
    double fps = 24.0;
    int frameCount = 48;
    QColor backgroundColor = Qt::white;

    PaletteList palettes;
    std::unique_ptr<Layer> root; // Invisible root group; its children are the top-level layers
    // Camera: PosX/PosY pan, ScaleX zoom (ScaleY mirrors it), Rotation roll.
    LayerTransform camera;
    CameraShake cameraShake;
    CameraRig rig; // Follow, further cameras
    QVector<Guide> guides;
    Timesheet timesheet;
    SoundTracks sound;
    CutInfo cut;
    QVector<LayerSet> layerSets;
    ColourModel colourModel;
    TimelineMarks marks;
    NodeGraph nodes; // Compositing (docs/NODES.md); empty: only the layers
    DrawingHistory history; // Earlier states of drawings (G191)
    // The last frame that shows a drawing or a key; -1 when nothing does.
    int contentEnd() const;

    // The active timeline is this scene. Inactive timelines own independent
    // trees and timing. Only the active scene holds the other timelines.
    QString timelineName = QStringLiteral("Timeline 1");
    std::map<QString, std::unique_ptr<Scene>> otherTimelines;
    // Pages (core/Pages.h). The active scene knows the kind of project and the
    // reading order (timeline names); an empty order means by name.
    ProjectKind kind = ProjectKind::Animation;
    QStringList pageOrder;
    QString pageNotes; // What is said or explained on this page
    double pageSeconds = 0; // How long a slide stays in a video; 0: as chosen at export
    // Of a shot on the storyboard (core/Storyboard.h).
    QString shotAction;
    QString shotDialogue;

    // Symbols (core/Symbols.h): a timeline that is no page but a building block
    // which instance layers show. `book` is the scene that holds the symbols,
    // null when this one does.
    bool symbol = false;
    Uid symbolId = 0;
    QString symbolFolder; // Where the Library files it
    const Scene *book = nullptr;

    // Camera transform at `frame` (camera-local -> stage): the camera that is
    // on at that frame, with its follow rig and the camera shake.
    QTransform cameraMatrixAt(double frame) const;
    QTransform shakeAt(double frame) const; // The shake alone, camera-local
    QRectF cameraRect() const { return QRectF(-width / 2.0, -height / 2.0, width, height); }
    // Maps stage coordinates to output image pixels at `frame` (0,0 = top-left of the frame).
    QTransform cameraToOutput(double frame, double outputScale = 1.0) const;

    Layer *findLayer(Uid uid) const;
    // Depth-first, front to back, as shown in the timeline. Skips children of
    // collapsed containers when visibleRowsOnly is set.
    QVector<Layer *> layersInOrder(bool visibleRowsOnly = false) const;
    // Drawing layers with cels; selection stores (G12) are not cel columns.
    QVector<Layer *> drawingLayers() const;
    // The drawing layers that belong in exports of the cel list (XDTS, timesheet
    // PDF): without director corrections unless they are switched into output.
    QVector<Layer *> outputDrawingLayers() const;
    // Process-wide switch: director correction layers (G182) go into output
    // renders and exports (default off).
    static bool includeCorrectionsInOutput();
    static void setIncludeCorrectionsInOutput(bool on);
    void forEachLayer(const std::function<void(Layer *)> &fn) const;

    void setFrameCount(int count);
    QString uniqueLayerName(const QString &base) const;

    // A new scene with one drawing layer and the default palette.
    static std::unique_ptr<Scene> createDefault();

    // Complete copy for worker threads: every setting, layer and timeline.
    // Artwork is shared copy-on-write. Vector fill paths are shared too, so a
    // thread that renders the copy must detach them first (fillops::detachPaths).
    std::unique_ptr<Scene> snapshot() const;
    // The same, holding only the drawings shown at `frame`.
    std::unique_ptr<Scene> snapshotForFrame(int frame) const;
    // And without the other timelines.
    std::unique_ptr<Scene> snapshotOfPage(int frame) const;
};

} // namespace wp
