#include "app/space/SpaceInsert.h"

#include "app/MainWindow.h"
#include "app/StatusTask.h"
#include "app/space/SpaceDoc.h"
#include "app/space/SpaceWhere.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "tools/ToolManager.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QFont>
#include <QJsonDocument>
#include <QTimer>
#include <QGuiApplication>
#include <QPointer>
#include <QSet>
#include <QThread>

#include <algorithm>
#include <atomic>
#include <cmath>

namespace wp::space {

namespace {

    QString say(const char *text) { return QCoreApplication::translate("wp::Space", text); }

    struct Shape {
        const char *kind, *line;
        double width; // Metres, to keep neighbours apart
        const char *name;
    };

    const Shape *shapeOf(const QString &kind)
    {
        static const Shape shapes[] = {
            { "cube", "obj + cube size=1 at=%1,0.5,%2", 1.0, QT_TRANSLATE_NOOP("wp::Space", "Cube") },
            { "sphere", "obj + sph r=0.5 at=%1,0.5,%2", 1.0, QT_TRANSLATE_NOOP("wp::Space", "Ball") },
            { "cylinder", "obj + cyl r=0.4 h=1.2 at=%1,0.6,%2", 0.8, QT_TRANSLATE_NOOP("wp::Space", "Cylinder") },
            { "cone", "obj + cone r=0.5 h=1.2 at=%1,0.6,%2", 1.0, QT_TRANSLATE_NOOP("wp::Space", "Cone") },
            { "plane", "obj + plane size=3 at=%1,0,%2", 3.0, QT_TRANSLATE_NOOP("wp::Space", "Floor") },
            { "torus", "obj + torus r=0.5 tube=0.15 at=%1,0.15,%2", 1.3, QT_TRANSLATE_NOOP("wp::Space", "Ring") },
            { "capsule", "obj + capsule r=0.3 h=1.4 at=%1,0.7,%2", 0.6, QT_TRANSLATE_NOOP("wp::Space", "Capsule") },
            { "stairs", "obj + stairs w=1.2 h=1.2 d=1.8 steps=7 at=%1,0,%2", 1.2, QT_TRANSLATE_NOOP("wp::Space", "Stairs") },
            { "arch", "obj + arch w=2 h=2.4 d=0.35 open=1.2 spring=1.4 at=%1,0,%2", 2.0, QT_TRANSLATE_NOOP("wp::Space", "Arch") },
            { "mannequin", "obj + mannequin at=%1,0,%2", 0.8, QT_TRANSLATE_NOOP("wp::Space", "Mannequin") },
            { "hand", "obj + hand side=R size=0.4 at=%1,0.25,%2 rot=-70,0,-90", 0.4, QT_TRANSLATE_NOOP("wp::Space", "Hand") },
        };
        for (const Shape &s : shapes)
            if (kind == QLatin1String(s.kind))
                return &s;
        return nullptr;
    }

    // Right of what stands there already.
    QPointF freeSpot(const Scene3D &space, double width)
    {
        double right = -1e30, z = 0;
        for (const QJsonValue &v : objects(space)) {
            const QJsonObject o = v.toObject();
            const QJsonArray box = o.value(QLatin1String("box")).toArray();
            if (box.isEmpty() || !o.value(QLatin1String("visible")).toBool())
                continue;
            const Vec low = vecOf(box.at(0)), high = vecOf(box.at(1));
            // Floors and walls do not push new things away.
            if (high[0] - low[0] > 2.5)
                continue;
            if (high[0] > right)
                right = high[0], z = (low[2] + high[2]) / 2;
        }
        if (right <= -1e30)
            return { 0, 0 };
        return { right + width / 2 + 0.2, z };
    }

    // Shows what was just put in: the camera moves for the first object, and
    // later only if the new one would not be seen.
    void frameNew(Document &doc, Uid layer, int object, bool first, double azimuth, double elevation,
        double fill = 0.55)
    {
        const Layer *l = doc.scene().findLayer(layer);
        if (!isSpaceLayer(l))
            return;
        const auto space = posed(*l, doc.currentFrame());
        const QSize frame(doc.scene().width, doc.scene().height);
        const QRectF area = targetArea(doc, layer);
        QString script;
        if (first) {
            script = QStringLiteral("cam lens=50\n");
            auto lens = space->edited(script);
            script += framingScript(lens ? *lens : *space, frame, 0, &azimuth, &elevation, fill, area);
        } else {
            const WpSpaceView view = frameView(frame);
            const QJsonArray box = space::object(*space, object).value(QLatin1String("box")).toArray();
            bool seen = !box.isEmpty();
            for (int i = 0; seen && i < 8; ++i) {
                const Vec a = vecOf(box.at(0)), b = vecOf(box.at(1));
                const Vec c { i & 1 ? b[0] : a[0], i & 2 ? b[1] : a[1], i & 4 ? b[2] : a[2] };
                double out[3];
                seen = wp_space_project(space->handle(), &view, "", c.data(), out)
                    && area.adjusted(-1, -1, 1, 1).contains(out[0], out[1]);
            }
            if (!seen)
                script = framingScript(*space, frame, 0, nullptr, nullptr, 0.86, area);
        }
        if (!script.isEmpty())
            edit(doc, layer, script, say("Show New Object"));
    }

    // `fill`: how much of the picture a first object takes.
    template <typename Add>
    int insert(Document &doc, const QString &text, double azimuth, double elevation, double fill,
        QString *error, const Add &add)
    {
        doc.beginMacro(text);
        const Uid layer = layerForNew(doc);
        const Layer *l = doc.scene().findLayer(layer);
        int made = 0;
        if (isSpaceLayer(l)) {
            const auto before = posed(*l, doc.currentFrame());
            const bool first = objects(*before).isEmpty();
            auto next = before->clone();
            if (add(*next)) {
                made = currentObject(*next);
                commit(doc, layer, std::move(next), text);
                frameNew(doc, layer, made, first, azimuth, elevation, fill);
            }
        }
        doc.endMacro();
        if (!made)
            doc.undoStack()->undo(); // The empty layer goes again
        return made;
    }

} // namespace

int insertShape(Document &doc, const QString &kind, QString *error)
{
    const Shape *shape = shapeOf(kind);
    if (!shape) {
        if (error)
            *error = say("There is no such shape.");
        return 0;
    }
    const bool figure = kind == QLatin1String("mannequin");
    return insert(doc, say("Add %1").arg(say(shape->name)), figure ? 20 : 30, figure ? 8 : 22, figure ? 0.86 : 0.55, error,
        [&](Scene3D &space) {
            const QPointF at = kind == QLatin1String("plane") ? QPointF() : freeSpot(space, shape->width);
            return space.apply(
                QString::fromLatin1(shape->line).arg(at.x()).arg(at.y()), error);
        });
}

int insertText(Document &doc, const QString &text, double height, QString *error)
{
    const QString words = text.simplified().left(200);
    if (words.isEmpty()) {
        if (error)
            *error = say("There is nothing to write.");
        return 0;
    }
    return insert(doc, say("Add 3D Text"), 20, 10, 0.75, error, [&](Scene3D &space) {
        QSet<int> old;
        for (const QJsonValue &v : objects(space))
            old.insert(v.toObject().value(QLatin1String("id")).toInt());
        const QPointF at = freeSpot(space, height * words.size() * 0.6);
        QFont font = QGuiApplication::font();
        font.setBold(true);
        if (!space.addText(words, font, height, height * 0.25, height * 0.015, error))
            return false;
        // The letters become one object.
        QStringList letters;
        for (const QJsonValue &v : objects(space)) {
            const int id = v.toObject().value(QLatin1String("id")).toInt();
            if (!old.contains(id))
                letters << QString::number(id);
        }
        if (letters.isEmpty())
            return false;
        QString script;
        if (letters.size() > 1)
            script = QStringLiteral("obj join %1\n").arg(letters.join(QLatin1Char(' ')));
        script += QStringLiteral("obj name %1 %2\nxf %1 pos=%3,0,%4\nobj sel %1")
                      .arg(letters.first(), quoted(words.left(24)))
                      .arg(at.x())
                      .arg(at.y());
        return space.apply(script, error);
    });
}

bool isModelFile(const QString &path)
{
    static const char *const kinds[] = { "glb", "gltf", "vrm", "obj", "fbx", "stl", "ply" };
    const QString own = QFileInfo(path).suffix().toLower();
    return std::any_of(std::begin(kinds), std::end(kinds),
        [&](const char *k) { return own == QLatin1String(k); });
}

QString modelFilter()
{
    return say("3D models (*.glb *.gltf *.vrm *.obj *.fbx *.stl *.ply);;All files (*)");
}

namespace {

    struct Reading {
        std::atomic_bool cancel { false };
        std::atomic_int percent { 0 };
        int running = 0;
    };

    Reading &reading()
    {
        static Reading r;
        return r;
    }

    struct Job {
        QPointer<Document> doc;
        QPointer<MainWindow> window;
        QPointer<ToolManager> tools;
        AppContext ctx;
        QStringList paths;
        std::function<void(int)> done;
        int at = 0, made = 0;
        Uid layer = 0;
    };

    void message(const Job &job, const QString &text)
    {
        if (job.tools)
            emit job.tools->message(text, 6000);
    }

    void next(std::shared_ptr<Job> job);

    // Files in units other than metres are brought to a size one can see.
    QString rescaled(Scene3D &space, int group)
    {
        Vec low { 1e30, 1e30, 1e30 }, high { -1e30, -1e30, -1e30 };
        const QJsonArray all = objects(space);
        QSet<int> inside { group };
        for (const QJsonValue &v : all) {
            const QJsonObject o = v.toObject();
            if (inside.contains(o.value(QLatin1String("parent")).toInt()))
                inside.insert(o.value(QLatin1String("id")).toInt());
        }
        for (const QJsonValue &v : all) {
            const QJsonObject o = v.toObject();
            const QJsonArray box = o.value(QLatin1String("box")).toArray();
            if (box.isEmpty() || !inside.contains(o.value(QLatin1String("id")).toInt()))
                continue;
            for (int i = 0; i < 3; ++i) {
                low[i] = std::min(low[i], vecOf(box.at(0))[i]);
                high[i] = std::max(high[i], vecOf(box.at(1))[i]);
            }
        }
        const double size = std::max({ high[0] - low[0], high[1] - low[1], high[2] - low[2] });
        if (!(size > 0) || (size > 0.05 && size < 60))
            return {};
        const double k = 2.0 / size;
        const QJsonObject g = object(space, group);
        const Vec pos = vecOf(g.value(QLatin1String("pos"))), scale = vecOf(g.value(QLatin1String("scl")));
        space.apply(QStringLiteral("xf %1 scl=%2 pos=%3").arg(group).arg(commas(scale * k), commas(pos * k)));
        return say("It was made %1 times as large to be seen.").arg(k, 0, 'g', 3);
    }

    void finished(std::shared_ptr<Job> job, std::shared_ptr<const Scene3D> base,
        std::shared_ptr<Scene3D> copy, const QByteArray &report, const QString &error)
    {
        --reading().running;
        const QString name = QFileInfo(job->paths[job->at]).fileName();
        if (!job->doc)
            return;
        Document &doc = *job->doc;
        const Layer *l = doc.scene().findLayer(job->layer);
        if (reading().cancel) {
            message(*job, say("Reading %1 was cancelled.").arg(name));
        } else if (!copy) {
            message(*job, say("%1 could not be read: %2").arg(name, error));
        } else if (!isSpaceLayer(l)) {
            message(*job, say("The 3D layer is gone: %1 was not put in.").arg(name));
        } else if (l->generator.space != base) {
            // The scene changed meanwhile: read once more, onto the new one.
            next(job);
            return;
        } else {
            const bool first = objects(*base).isEmpty();
            const int group = currentObject(*copy);
            const QString note = rescaled(*copy, group);
            const QString text = say("Add %1").arg(name);
            doc.beginMacro(text);
            commit(doc, job->layer, std::move(copy), text);
            doc.setCurrentLayer(job->layer);
            frameNew(doc, job->layer, group, first, 30, 15, 0.8);
            doc.endMacro();
            ++job->made;
            const QJsonArray notes
                = QJsonDocument::fromJson(report).object().value(QLatin1String("notes")).toArray();
            QStringList said { say("%1 is in the scene.").arg(name) };
            if (!note.isEmpty())
                said << note;
            if (!notes.isEmpty())
                said << notes.first().toString();
            message(*job, said.join(QLatin1Char(' ')));
        }
        ++job->at;
        next(job);
    }

    void next(std::shared_ptr<Job> job)
    {
        if (!job->doc || job->at >= job->paths.size() || reading().cancel) {
            if (!reading().running)
                reading().cancel = false;
            if (job->done)
                job->done(job->made);
            return;
        }
        Document &doc = *job->doc;
        if (!isSpaceLayer(doc.scene().findLayer(job->layer)))
            job->layer = ensureLayer(doc);
        const Layer *l = doc.scene().findLayer(job->layer);
        if (!isSpaceLayer(l))
            return;
        const std::shared_ptr<const Scene3D> base = l->generator.space;
        auto copy = base->clone();
        const QString path = job->paths[job->at];
        ++reading().running;
        reading().percent = 0;

        QPointer<StatusTask> status;
        if (job->window) {
            status = new StatusTask(job->window, say("Reading %1").arg(QFileInfo(path).fileName()),
                [] { cancelImports(); });
        }
        auto report = std::make_shared<QByteArray>();
        auto error = std::make_shared<QString>();
        auto ok = std::make_shared<bool>(false);
        QThread *thread = QThread::create([copy, path, report, error, ok] {
            *ok = copy->importModel(path, QStringLiteral("ground=1"), report.get(), error.get(),
                [](double done) {
                    reading().percent = int(done * 100);
                    return !reading().cancel;
                });
        });
        QTimer *tick = new QTimer(thread);
        QObject::connect(tick, &QTimer::timeout, tick, [status] {
            if (status)
                status->setProgress(reading().percent, 100);
        });
        tick->start(100);
        QObject::connect(thread, &QThread::finished, qApp,
            [=] {
                if (status)
                    status->deleteLater();
                finished(job, base, *ok ? copy : nullptr, *report, *error);
                thread->deleteLater();
            },
            Qt::QueuedConnection);
        thread->start();
    }

} // namespace

void importModels(
    const AppContext &ctx, const QStringList &paths, const std::function<void(int)> &done)
{
    if (!ctx.doc || paths.isEmpty())
        return;
    auto job = std::make_shared<Job>();
    job->doc = ctx.doc;
    job->window = qobject_cast<MainWindow *>(ctx.window);
    job->tools = ctx.tools;
    job->ctx = ctx;
    job->paths = paths;
    job->done = done;
    if (!reading().running)
        reading().cancel = false;
    job->layer = layerForNew(*ctx.doc);
    next(job);
}

bool isImporting() { return reading().running > 0; }

void cancelImports()
{
    if (reading().running)
        reading().cancel = true;
}

void openSpace(const AppContext &ctx, bool panel)
{
    if (ctx.tools)
        ctx.tools->setCurrentTool(QStringLiteral("space"));
    if (panel)
        if (auto *window = qobject_cast<MainWindow *>(ctx.window))
            window->showPanel(QStringLiteral("space3d"));
}

} // namespace wp::space
