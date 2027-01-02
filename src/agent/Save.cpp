#include "agent/Save.h"

#include "agent/Mcp.h"
#include "app/MainWindow.h"
#include "app/tabs/ProjectTabs.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "io/ProjectIO.h"
#include "panels/PanelRegistry.h"
#include "tools/inkpaint/FillOps.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHash>
#include <QPointer>
#include <QThread>
#include <QTimer>

namespace wp::agent {

namespace {

    QString kilobytes(qint64 bytes)
    {
        return bytes < 1000000 ? QStringLiteral("%1 KB").arg((bytes + 999) / 1000)
                               : QStringLiteral("%1 MB").arg(bytes / 1e6, 0, 'f', 1);
    }

    bool inFolder(const QString &path)
    {
        const QString folder = QDir(filesFolder()).canonicalPath();
        if (folder.isEmpty() || QFileInfo(path).isSymLink())
            return false;
        // The nearest folder that exists: neither a link nor ".." leads out.
        QString at = QFileInfo(path).absolutePath();
        while (!QFileInfo::exists(at) && at != QFileInfo(at).absolutePath())
            at = QFileInfo(at).absolutePath();
        const QString real = QFileInfo(at).canonicalFilePath();
        return real == folder || real.startsWith(folder + QLatin1Char('/'));
    }

    // Writes the project in front to `path`. `done` gets "" or what went wrong.
    class SaveJob : public Job {
    public:
        struct State {
            bool done = false;
            QString error;
        };

        SaveJob(const AppContext &ctx, const QString &path, const QString &revision)
            : m_path(path)
            , m_revision(revision)
            , m_state(std::make_shared<State>())
        {
            Document &doc = *ctx.doc;
            if (auto *window = qobject_cast<MainWindow *>(ctx.window)) {
                m_watch = QObject::connect(window, &MainWindow::projectSaved, window,
                    [state = m_state, path](const QString &saved, bool ok, const QString &error) {
                        if (saved != path)
                            return;
                        state->done = true;
                        state->error = ok ? QString() : (error.isEmpty() ? QStringLiteral("cancelled") : error);
                    });
                window->saveQuietly(path);
                return;
            }
            std::shared_ptr<Scene> copy = doc.scene().snapshot();
            copy->name = QFileInfo(path).completeBaseName();
            m_doc = &doc;
            m_serial = doc.editSerial();
            m_writer = inBackground([copy, path](const std::atomic<bool> &) {
                fillops::detachScenePaths(*copy);
                QString why;
                const bool ok = io::saveScene(*copy, path, &why);
                return textResult(ok ? QString() : why, !ok);
            });
        }
        ~SaveJob() override { QObject::disconnect(m_watch); }

        bool step(int ms) override
        {
            if (m_writer) {
                if (!m_writer->step(ms))
                    return false;
                const QJsonObject r = m_writer->result();
                m_writer.reset();
                m_state->done = true;
                if (r.value(QLatin1String("isError")).toBool()) {
                    m_state->error = r.value(QLatin1String("content")).toArray().at(0).toObject()
                                         .value(QLatin1String("text")).toString();
                } else if (m_doc) {
                    m_doc->setFilePath(m_path);
                    if (m_doc->editSerial() == m_serial)
                        m_doc->undoStack()->setClean();
                }
                return true;
            }
            if (ms < 0) {
                while (!m_state->done) {
                    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 10);
                    QThread::msleep(2);
                }
            }
            return m_state->done;
        }
        QJsonObject result() override
        {
            if (!m_state->error.isEmpty())
                return textResult(QStringLiteral("not saved: %1").arg(m_state->error), true);
            return textResult(QStringLiteral("saved %1 %2 %3").arg(m_path, kilobytes(QFileInfo(m_path).size()), m_revision));
        }
        void cancel(const QString &) override { m_state->done = true; }

    private:
        QString m_path, m_revision;
        std::shared_ptr<State> m_state;
        QMetaObject::Connection m_watch;
        std::unique_ptr<Job> m_writer;
        QPointer<Document> m_doc;
        quint64 m_serial = 0;
    };

    // Saves the projects a client asked for, a while after their last change.
    // It looks once a second, so a stroke costs nothing.
    class Autosaver : public QObject {
    public:
        static Autosaver *of(const AppContext &ctx, bool make)
        {
            for (QObject *child : ctx.doc->children())
                if (auto *saver = dynamic_cast<Autosaver *>(child))
                    return saver;
            return make ? new Autosaver(ctx) : nullptr;
        }

        QHash<QString, int> seconds; // By project file

    private:
        explicit Autosaver(const AppContext &ctx)
            : QObject(ctx.doc)
            , m_ctx(ctx)
        {
            auto *timer = new QTimer(this);
            connect(timer, &QTimer::timeout, this, &Autosaver::look);
            timer->start(500);
        }

        void look()
        {
            if (m_job) {
                if (m_job->step(0))
                    m_job.reset();
                return;
            }
            Document &doc = *m_ctx.doc;
            const QString path = doc.filePath();
            const int wait = seconds.value(path);
            if (path.isEmpty() || wait <= 0)
                return;
            if (doc.editSerial() != m_seen || !m_since.isValid()) {
                m_seen = doc.editSerial();
                m_since.start();
                return;
            }
            // Never in the middle of a stroke, a drag or a script.
            if (!doc.isModified() || m_since.elapsed() < wait * 1000 || QApplication::mouseButtons() != Qt::NoButton
                || doc.property("wpAgentEditing").toBool() || QApplication::activeModalWidget())
                return;
            m_job = std::make_unique<SaveJob>(m_ctx, path, QString());
            m_since.invalidate();
        }

        AppContext m_ctx;
        quint64 m_seen = 0;
        QElapsedTimer m_since;
        std::unique_ptr<Job> m_job;
    };

} // namespace

std::unique_ptr<Job> saveProject(const AppContext &ctx, const QString &line, bool free, const QString &revision,
    QString *error)
{
    Document &doc = *ctx.doc;
    const auto wrong = [&](const QString &text) {
        *error = text;
        return nullptr;
    };
    if (filesFolder().isEmpty())
        return wrong(QStringLiteral("the user has switched files off: Window > MCP Settings > Files"));
    QString rest = line.section(QLatin1Char(' '), 1).trimmed();
    bool replace = false;
    if (rest == QLatin1String("replace") || rest.endsWith(QLatin1String(" replace"))) {
        replace = true;
        rest.chop(7);
    }
    QString path = userPath(rest);
    const QString current = doc.filePath();
    const bool named = !path.isEmpty();
    if (!named) {
        if (current.isEmpty())
            return wrong(QStringLiteral("the project has no file yet: save PATH (or a name, for the MCP folder)"));
        path = current;
    } else {
        if (!isFullPath(path))
            path = QDir(filesFolder()).filePath(QDir::cleanPath(path));
        if (!path.endsWith(QStringLiteral(".") + io::kProjectExtension, Qt::CaseInsensitive))
            path += QStringLiteral(".") + io::kProjectExtension;
        path = QDir::cleanPath(path);
    }
    if (!free && !inFolder(path))
        return wrong(QStringLiteral("this connection may only save into the MCP folder %1").arg(filesFolder()));
    if (named && QFileInfo::exists(path) && !replace
        && (current.isEmpty() || QFileInfo(path).canonicalFilePath() != QFileInfo(current).canonicalFilePath()))
        return wrong(QStringLiteral("%1 exists and is not this project's. Another name, or add replace").arg(path));
    if (auto *window = qobject_cast<MainWindow *>(ctx.window))
        if (const int tab = window->tabs()->indexOf(path); tab >= 0 && tab != window->tabs()->current())
            return wrong(QStringLiteral("%1 is open in another tab").arg(path));
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        return wrong(QStringLiteral("the folder %1 cannot be made").arg(QFileInfo(path).absolutePath()));
    if (named) {
        Autosaver *saver = Autosaver::of(ctx, true);
        if (!saver->seconds.contains(path))
            saver->seconds.insert(path, 20);
    }
    return std::make_unique<SaveJob>(ctx, path, revision);
}

Reply autosaveOperation(const AppContext &ctx, const QString &line, bool free)
{
    const QStringList words = line.simplified().split(QLatin1Char(' '));
    const QString path = ctx.doc->filePath();
    const QString how = words.value(1);
    bool ok = true;
    const int seconds = words.size() > 2 ? words.at(2).toInt(&ok) : 20;
    if ((how != QLatin1String("on") && how != QLatin1String("off")) || !ok || seconds < 1 || seconds > 3600)
        return { QStringLiteral("autosave on [SECONDS]|off"), true };
    if (path.isEmpty())
        return { QStringLiteral("the project has no file yet: save PATH"), true };
    if (!free && !inFolder(path))
        return { QStringLiteral("this connection may only save into the MCP folder"), true };
    const bool on = how == QLatin1String("on");
    Autosaver::of(ctx, true)->seconds.insert(path, on ? seconds : 0);
    return { on ? QStringLiteral("ok autosave %1 s after a change").arg(seconds) : QStringLiteral("ok autosave off"), false };
}

bool autosaves(Document &doc)
{
    AppContext ctx {};
    ctx.doc = &doc;
    const Autosaver *saver = Autosaver::of(ctx, false);
    return saver && saver->seconds.value(doc.filePath()) > 0;
}

} // namespace wp::agent
