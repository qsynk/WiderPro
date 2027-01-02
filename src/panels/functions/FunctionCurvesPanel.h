#pragma once

#include "core/Animation.h"
#include "core/Types.h"
#include "panels/PanelRegistry.h"

#include <QColor>
#include <QMap>
#include <QPointF>
#include <QSet>
#include <QString>
#include <QVector>
#include <QWidget>

#include <functional>
#include <set>
#include <utility>

class QAction;
class QDoubleSpinBox;
class QSpinBox;
class QToolBar;
class QTreeWidget;
class QTreeWidgetItem;

namespace wp {

class Document;

// Identifies a keyframe: channel id (see FunctionCurvesPanel::cameraChannelId) + frame.
struct KeyId {
    int channel = 0;
    int frame = 0;
    bool operator==(const KeyId &o) const { return channel == o.channel && frame == o.frame; }
    bool operator<(const KeyId &o) const
    {
        return channel != o.channel ? channel < o.channel : frame < o.frame;
    }
};

class GraphView;

// Function Curves: graph editor for the transform channels of the current layer
// and the scene camera. All edits are undoable and go through Document.
class FunctionCurvesPanel : public QWidget {
    Q_OBJECT

public:
    // Channel ids: 0..kChannelCount-1 are the layer channels; camera channels
    // are kCameraBase + index into cameraChannels().
    static constexpr int kCameraBase = 100;
    static const QVector<Channel> &cameraChannels(); // PosX, PosY, ScaleX (zoom), Rotation
    static int cameraChannelId(Channel c); // -1 when not a camera channel
    static constexpr int kRigBase = 200;
    static bool isCameraChannel(int id) { return id >= kCameraBase && id < kRigBase; }
    static Channel channelOf(int id);
    static QString channelLabel(int id);
    static QColor channelColor(int id);

    FunctionCurvesPanel(const AppContext &ctx, QWidget *parent = nullptr);

    Document *document() const { return m_doc; }

    // --- Channels -------------------------------------------------------------
    // Channel ids listed for the current layer + camera.
    QVector<int> listedChannels() const;
    const AnimatedValue *animatedValue(int channelId) const;
    bool channelVisible(int channelId) const { return m_visible.contains(channelId); }
    void setChannelVisible(int channelId, bool visible);
    QVector<int> visibleChannels() const;
    int focusChannel() const { return m_focus; }
    void setFocusChannel(int channelId);
    bool canEdit(int channelId) const; // False for locked layers / no layer

    // --- Selection ------------------------------------------------------------
    QVector<KeyId> selectedKeys() const;
    void clearSelection();
    // Selects a key (a selection never mixes layer and camera keys).
    void selectKey(const KeyId &key, bool add = false);
    void selectKeys(const QVector<KeyId> &keys, bool add = false);
    bool isSelected(const KeyId &key) const { return m_selection.count(key) > 0; }

    // --- Editing (all undoable; same non-empty mergeKey = one undo step) --------
    // Moves the selected keys by whole frames and a value delta. Frames are
    // clamped so keys never go below 0 or land on a non-selected key; returns the
    // frame delta that was actually applied.
    int moveKeys(int deltaFrames, double deltaValue, const QString &mergeKey = {});
    bool addKey(int channelId, int frame); // Key at the curve's current value
    int deleteSelectedKeys();
    void setInterpolation(Interpolation interp);
    // Stepped evaluation (on Ns) of the channels of the selected keys, or of
    // every visible channel when no key is selected. 1 = smooth.
    void setStep(int step);
    void setAutoTangents();
    void flattenTangents();
    enum class EasePreset { EaseIn, EaseOut, EaseInOut, Linear, Bounce, Elastic };
    // EaseOut = slow departure from the key, EaseIn = slow arrival into it.
    void applyEasePreset(EasePreset preset);
    // Handle lengths as percentages (0..100) of the neighbouring segment.
    void applyEase(double outPercent, double inPercent);
    // Sets a Bezier handle (relative to the key). Turns auto tangents off. When
    // breakSymmetry is false the opposite handle stays colinear.
    bool setHandle(const KeyId &key, bool outHandle, const QPointF &handle,
        bool breakSymmetry = false, const QString &mergeKey = {});
    bool setSelectedKeyFrame(int frame);
    bool setSelectedKeyValue(double value, const QString &mergeKey = {});

    // Applies handles to all keys (all layer channels) of `layer` inside
    // [fromFrame, toFrame] as one undo step. Returns the number of keys changed.
    static int applyEaseToRange(
        Document *doc, Uid layer, int fromFrame, int toFrame, double outPercent, double inPercent);

    // --- View -----------------------------------------------------------------
    void frameAll();

public slots:
    void refresh();

private slots:
    void onThemeChanged();

private:
    friend class GraphView;

    bool hasLayer() const;
    LayerTransform *transformFor(int channelId) const;
    // Runs fn on the transform that owns `channelId`, through Document.
    bool edit(int channelId, const QString &text, const std::function<void(LayerTransform &)> &fn,
        const QString &mergeKey);
    bool selectionIsCamera() const;
    void rebuildList();
    void updateList();
    void updateActions();
    void onItemChanged(QTreeWidgetItem *item);
    void onCurrentItemChanged();
    QString nextDragKey();

    Document *m_doc = nullptr;
    QToolBar *m_toolbar = nullptr;
    QTreeWidget *m_tree = nullptr;
    GraphView *m_graph = nullptr;
    QAction *m_actSmooth = nullptr, *m_actLinear = nullptr, *m_actConstant = nullptr;
    QAction *m_actEaseIn = nullptr, *m_actEaseOut = nullptr, *m_actEaseInOut = nullptr,
            *m_actEaseLinear = nullptr, *m_actBounce = nullptr,
            *m_actElastic = nullptr;
    QAction *m_actAuto = nullptr, *m_actFlatten = nullptr, *m_actFrameAll = nullptr,
            *m_actDelete = nullptr;
    QSpinBox *m_frameSpin = nullptr;
    QDoubleSpinBox *m_valueSpin = nullptr;

    QSet<int> m_visible;
    QSet<int> m_knownAnimated;
    QMap<int, QTreeWidgetItem *> m_items;
    int m_focus = -1;
    Uid m_layerUid = 0;
    std::set<KeyId> m_selection;
    bool m_updating = false;
    int m_dragCounter = 0;
};

} // namespace wp
