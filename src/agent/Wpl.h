#pragma once

#include "agent/Marks.h"
#include "core/Layer.h"
#include "panels/PanelRegistry.h"

#include <QElapsedTimer>
#include <QMap>
#include <QPointer>
#include <QSet>
#include <QString>

#include <functional>
#include <map>
#include <memory>
#include <optional>

namespace wp {
class Document;
class DrawingBatch;
class Layer;
class CanvasView;

namespace agent {

    struct Reply {
        QString text;
        bool error = false;
    };

    // What a connection remembers between scripts.
    struct Memory {
        QMap<QString, QString> poses; // `def`; a sequence starts with ':'
        QHash<QString, QVector<Uid>> tags; // `tag`: objects by name
        QVector<Uid> last; // Objects made by the last script
        std::function<Reply(const QString &what)> ask; // wp_get, for `get` lines
    };

    // One script on its way: read completely first, then drawn in slices, so
    // that the window keeps working. All of it is one undo step, and when
    // something fails nothing stays. GUI thread only.
    class Script {
    public:
        Script(const AppContext &ctx, const QString &text, Memory *memory);
        ~Script();
        Script(const Script &) = delete;
        Script &operator=(const Script &) = delete;

        // Reads one line that draws, such as "D M0 0L10 10".
        static std::optional<Mark> readOne(
            const AppContext &ctx, double grid, const QString &line, QString *why);
        static QString checkPose(const AppContext &ctx, const QString &body); // What is wrong

        // Works for about `ms` (-1: to the end). True when finished.
        bool step(int ms);
        void cancel(const QString &why); // Takes everything back
        bool isFinished() const { return m_finished; }
        const Reply &reply() const { return m_reply; }
        int done() const { return m_done; }
        int total() const { return m_total; }

    private:
        // Reads a stored pose: styles and marks only.
        Script(const AppContext &ctx, const QString &pose, QString *error);

        struct Cel { // Marks for one drawing
            Uid layer = 0;
            int newLayer = -1; // Index in m_layers when the script makes the layer
            int frame = 0;
            bool fresh = false; // `new`: a drawing of its own
            QString mask; // "hide" or "show": the marks change the layer's mask
            QVector<Mark> marks;
            ArtLayer art = ArtLayer::Line; // Which level of the drawing
        };
        struct NewLayer {
            QString name;
            bool vector = true;
            QStringList options;
            Uid uid = 0;
        };
        struct Step { // Either cels to draw, or one other operation
            int line = 0;
            QVector<Cel> cels;
            QString operation;
            int length = 0; // `len`
            QColor ink {}; // The `col` in force, for txt and bal
        };

        QString read(const QString &text);
        // These return what is wrong, or nothing.
        QString readMark(const QString &op, const QString &rest, Mark *mark);
        QString readStyle(const QString &op, const QStringList &words, const QString &rest);
        QString readLayer(const QString &op, QStringList words);
        QString readPoses(const QString &op, QStringList words);
        QString readMotion(const QString &op, QStringList words);
        QString pose(const QString &name, QVector<Mark> *marks);
        QString addMark(Mark mark);
        QString checkLayer(const Layer &layer, int frame, const Mark &mark) const;
        Cel &cel(); // To add marks to
        void nextCel(int frame);
        QString beginCel(Cel &cel);
        void finishCel(Cel &cel);
        void markDone(const Mark &mark);
        void open(); // The undo step
        const Layer *readingLayer() const;
        bool finish(const QString &error);
        QString summary() const;

        AppContext m_ctx;
        Document &m_doc;
        Memory *m_memory;
        Memory m_own; // Without a connection
        bool m_open = false; // The undo step is open

        // Reading
        bool m_pose = false;
        bool m_held = false, m_fresh = false;
        bool m_paged = false; // The script has changed the page
        bool m_madeLayers = false; // A verb has made the layer that is drawn on next
        QString m_mask;
        ArtLayer m_art = ArtLayer::Line;
        QHash<QString, QVector<Mark>> m_poses;
        double m_grid = 1000;
        Style m_style;
        QString m_tag;
        int m_line = 0;
        int m_length = 0;
        bool m_live = false, m_check = false;
        QVector<Step> m_steps;
        QVector<NewLayer> m_layers;
        Uid m_layer = 0; // Current while reading
        int m_newLayer = -1;
        int m_frame = 0;
        int m_total = 0;
        qint64 m_samples = 0;

        // Drawing
        int m_step = 0, m_cel = 0, m_mark = 0;
        int m_done = 0;
        bool m_marking = false; // A brush stroke is half done
        std::unique_ptr<Marker> m_marker;
        std::unique_ptr<DrawingBatch> m_batch;
        QString m_drawing;
        std::optional<LayerMask> m_maskEdit;
        QTransform m_toGrid; // From the drawing
        QElapsedTimer m_repaint;
        qint64 m_nextRepaint = 16;
        QStringList m_notes;
        QVector<Uid> m_made;
        int m_lines = 0, m_fills = 0, m_seen = 0;
        QRectF m_bounds; // Grid
        Uid m_usedLayer = 0;
        bool m_usedVector = false;

        bool m_finished = false;
        Reply m_reply;
    };

    // def, seq and vary: stores a pose. Nothing for other scripts.
    std::optional<Reply> storePose(const AppContext &ctx, const QString &script, Memory &memory);
    // Runs a script to its end at once.
    Reply draw(Document &doc, const QString &script, CanvasView *canvas = nullptr,
        QMap<QString, QString> *library = nullptr);
    QString syntax();
    QString syntaxMore(const QString &topic); // Empty: no such topic

} // namespace agent
} // namespace wp
