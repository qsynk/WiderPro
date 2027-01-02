#include "agent/MaterialOps.h"
#include "agent/VersionOps.h"
#include "agent/ViewOps.h"
#include "agent/RigAgent.h"
#include "agent/CameraOps.h"
#include "agent/Check.h"
#include "agent/Mcp.h"

#include "agent/NatureOps.h"
#include "agent/Save.h"

#include "agent/CleanOps.h"
#include "agent/Controls.h"
#include "agent/Ids.h"
#include "agent/Journal.h"
#include "agent/Objects.h"
#include "agent/Windows.h"
#include "agent/LetterOps.h"
#include "agent/PageOps.h"
#include "agent/SoundOps.h"
#include "agent/SpaceOps.h"
#include "agent/SymbolAgent.h"
#include "agent/NodeOps.h"
#include "app/MainWindow.h"
#include "app/PlaybackController.h"
#include "app/Preferences.h"
#include "app/tabs/ProjectTabs.h"
#include "app/SessionState.h"
#include "core/Document.h"
#include "core/PageImport.h"
#include "core/Pages.h"
#include "core/DrawingDelta.h"
#include "io/ProjectIO.h"
#include "tools/ToolManager.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMouseEvent>
#include <QPointer>
#include <QRandomGenerator>
#include <QScreen>
#include <QThread>
#include <QUndoCommand>
#include <QUndoStack>

#include <algorithm>

namespace wp::agent {
namespace {

    constexpr int kSliceMs = 12; // Of the interface thread, then the window has its turn

    // Every client pays for this text in every conversation, so it is short.
    // What the tools can do is in wp_help.
    QJsonArray makeTools()
    {
        const QJsonObject text { { "type", "string" } }, number { { "type", "integer" } };
        const auto tool = [](const char *name, const char *description, const QJsonObject &properties,
                              const QJsonArray &required = {}) {
            QJsonObject schema { { "type", "object" }, { "properties", properties },
                { "additionalProperties", false } };
            if (!required.isEmpty())
                schema["required"] = required;
            return QJsonObject { { "name", name }, { "description", description }, { "inputSchema", schema } };
        };
        return { tool("wp_do",
                     "Draw, edit, render or open projects: one operation a line, see wp_help. rev: only at that revision. "
                     "id: a repeated call with it is not done twice.",
                     { { "script", text }, { "rev", text }, { "id", text } }, { "script" }),
            tool("wp_get",
                "Several: a; b. scene (default), check, projects, pages, shots, sound, symbols, rig, nodes, layers, "
                "layer ID, frame, objs [LAYER], obj ID, poses, brush ID, tool, cam, prefs, caps, mem, texts, 3d, versions (earlier states of this drawing).",
                { { "what", text } }),
            tool("wp_see",
                "Picture of a frame. size 64..2048; count, step: more frames; region \"x y w h\" of 1000 or \"... px\"; "
                "layer ID or node nID alone; grid divisions; ref \"NAME.png side|over 40|diff\" or \"last\" (marks "
                "changes); strip: webtoon around this part.",
                { { "frame", number }, { "size", number }, { "count", number }, { "step", number },
                    { "region", text }, { "layer", text }, { "node", text }, { "grid", number }, { "ref", text },
                    { "strip", QJsonObject { { "type", "boolean" } } }, { "version", number } }),
            tool("wp_help",
                "The language. Topics: art cut layers brushes selection shading animation rig comic nodes lettering 3d files "
                "desktop settings tools cmds panels brush fx gen.",
                { { "topic", text } }),
            tool("wp_log", "Scripts already sent, after a step or containing a text.",
                { { "since", number }, { "offset", number }, { "find", text } }) };
    }

    const QJsonArray &tools()
    {
        static const QJsonArray list = makeTools();
        return list;
    }

    class ScriptJob : public Job {
    public:
        ScriptJob(const AppContext &ctx, const QString &text, Memory *memory)
            : m_script(ctx, text, memory)
        {
        }
        bool step(int ms) override { return m_script.isFinished() || m_script.step(ms); }
        QJsonObject result() override { return textResult(m_script.reply().text, m_script.reply().error); }
        void cancel(const QString &why) override { m_script.cancel(why); }
        bool editsScene() const override { return true; }
        QString progress() const override
        {
            return QStringLiteral("%1 of %2 marks").arg(m_script.done()).arg(m_script.total());
        }

    private:
        Script m_script;
    };

    QString text(const QJsonObject &result)
    {
        return result.value("content").toArray().at(0).toObject().value("text").toString();
    }

} // namespace

// Outlives a connection, so that a client that comes back finds the same
// project, its checkpoints, and what became of a request it lost the answer to.
class McpSession::Project : public QObject {
public:
    static Project *of(Document *doc)
    {
        for (QObject *child : doc->children())
            if (auto *project = dynamic_cast<Project *>(child))
                return project;
        return new Project(doc);
    }

    struct Checkpoint {
        int index = 0;
        const QUndoCommand *last = nullptr;
    };
    struct Answered {
        QString id, script;
        QJsonObject answer;
    };

    struct Looked {
        QString key;
        QJsonObject answer;
        agent::Looked looked;
    };
    QList<Looked> pictures;
    QString name; // Random: tells projects apart without telling anything about them
    int number = 0;
    QPointer<McpSession> editor; // Is in the middle of a script
    QMap<QString, Checkpoint> checkpoints;
    QList<Answered> answered;
    // Calls that wait for their turn, the oldest first. One line for all
    // clients: each has one call under way at most, so they take turns.
    struct Waiting {
        QPointer<McpSession> who;
        QJsonObject args;
        std::function<void(const QJsonObject &)> done;
        QElapsedTimer since;
    };
    QList<Waiting> waiting;
    QTimer turn;

private:
    explicit Project(Document *doc)
        : QObject(doc)
    {
        renew();
        connect(doc, &Document::projectReplaced, this, &Project::renew);
    }

    void renew()
    {
        name = QString::number(QRandomGenerator::global()->bounded(36 * 36, 36 * 36 * 36), 36);
        ++number;
        checkpoints.clear();
        answered.clear();
        pictures.clear();
    }
};

McpSession::McpSession(AppContext context)
    : m_ctx(context)
    , m_looked(std::make_shared<Looked>())
{
    m_memory.ask = [this](const QString &what) {
        const QJsonObject result = get(what);
        return Reply { text(result), result.value("isError").toBool() };
    };
    connect(&m_timer, &QTimer::timeout, this, &McpSession::work);
    if (!m_ctx.doc)
        return;
    m_project = Project::of(m_ctx.doc);
    m_seenProject = m_project->number;
    // While the project is still there: what the script did is taken back in it.
    connect(m_ctx.doc, &Document::projectAboutToBeReplaced, this, [this]() {
        if (m_job)
            m_job->cancel(QStringLiteral("another project was opened"));
        m_memory.tags.clear();
        m_memory.last.clear();
    });
}

McpSession::~McpSession()
{
    if (m_project && m_project->turn.isActive()) {
        // Somebody else looks after the line.
        m_project->turn.disconnect();
        for (const Project::Waiting &entry : std::as_const(m_project->waiting))
            if (entry.who && entry.who != this) {
                connect(&m_project->turn, &QTimer::timeout, entry.who.data(), &McpSession::pump);
                break;
            }
    }
    if (m_job)
        m_job->cancel(QStringLiteral("the connection closed"));
    qApp->removeEventFilter(this);
}

// One whole shot. tst_agent_production runs exactly these lines.
static QString productionHelp()
{
    return QStringLiteral("# A six second shot. Each block (up to an empty line) is one wp_do.\n"
                          "new animation 640x360 fps=12 frames=72 discard\n"
                          "\n"
                          "hybrid night\n"
                          "\n"
                          "held\nout #231a2a 4\n"
                          "col #c4473f\nD M 585 560 C 600 520 660 520 678 560 L 702 700 L 565 700 Z\n"
                          "col #f1c39a\nO 597 430 668 525\n"
                          "col #34405e\nF 590 700 625 700 615 900 570 900\nF 645 700 682 700 712 900 662 900\n"
                          "\n"
                          "3d sky night az=168 el=13 moon\n"
                          "3d obj + cube w=.9 h=.9 d=.9 at=2.4,.45,1.5 rot=0,30,0 name=Crate color=#8a5a33\n"
                          "3d lt + point pos=-2,2.6,2 color=#ffb050 strength=1.1 range=7\n"
                          "fr 1\n3d cam eye=0,1.7,9 target=0,1.9,0 lens=35\n3d key camera\n"
                          "fr 72\n3d cam eye=.8,1.6,7 target=0,1.9,0\n3d key camera\n"
                          "nature rain amount=.6 wind=.3\n"
                          "\n"
                          "save shot.wpro replace\n"
                          "\n"
                          "render shot.mp4 1-72\n");
}

bool McpSession::mayUseAnyPlace() const
{
    return !m_remote && Preferences::instance()->value(QStringLiteral("mcp/anywhere"), true).toBool();
}

QString McpSession::revision() const
{
    return QStringLiteral("r%1.%2").arg(m_project->name).arg(m_ctx.doc->editSerial());
}

McpSession::Wait McpSession::blocker() const
{
    if (QWidget *dialog = QApplication::activeModalWidget())
        return isForPersonOnly(dialog) ? Wait::PersonDialog : Wait::CommandDialog;
    if (QApplication::mouseButtons() != Qt::NoButton)
        return Wait::Pen;
    if (m_ctx.playback && m_ctx.playback->isPlaying())
        return Wait::Playing;
    if (m_project->editor && m_project->editor != this)
        return Wait::Script;
    return Wait::No;
}

// For a call that cannot wait (call()).
QString McpSession::busyReason() const
{
    const QString later = QStringLiteral(". Nothing was changed, send it again in a second or two");
    switch (blocker()) {
    case Wait::No: return {};
    case Wait::PersonDialog:
        return QStringLiteral("busy: a dialog is open that only the user may answer") + later;
    case Wait::CommandDialog:
        return QStringLiteral("busy: a dialog is open in WiderPro. win shows it and answers it. Nothing was changed");
    case Wait::Pen: return QStringLiteral("busy: the user is drawing or dragging") + later;
    case Wait::Playing: return QStringLiteral("busy: the animation is playing") + later;
    case Wait::Script: return QStringLiteral("busy: another client is drawing") + later;
    }
    return {};
}

void McpSession::leave()
{
    if (!m_project)
        return;
    // Taken out first: dropping an entry may drop the session itself.
    QList<Project::Waiting> gone;
    for (qsizetype i = m_project->waiting.size() - 1; i >= 0; --i)
        if (m_project->waiting.at(i).who == this)
            gone << m_project->waiting.takeAt(i);
}

void McpSession::pump()
{
    Project &project = *m_project;
    while (!project.waiting.isEmpty()) {
        Project::Waiting &head = project.waiting.first();
        if (!head.who) {
            project.waiting.removeFirst();
            continue;
        }
        const Wait why = head.who->blocker();
        if (why == Wait::Script || why == Wait::Pen)
            return;
        if (why == Wait::Playing) {
            // It is given a while to end, then stopped.
            if (head.since.elapsed() < 5000)
                return;
            head.who->m_ctx.playback->stop();
        }
        if (why == Wait::PersonDialog) {
            if (head.since.elapsed() < 30000)
                return;
            const Project::Waiting given = project.waiting.takeFirst();
            given.done(textResult(given.who->busyReason(), true));
            continue;
        }
        const Project::Waiting next = project.waiting.takeFirst();
        next.who->m_resumed = true;
        next.who->edit(next.args, false, next.done);
    }
    project.turn.stop();
}

// ---- Long work ----------------------------------------------------------------------

void McpSession::start(std::unique_ptr<Job> job, bool wait, Done done)
{
    if (job->step(wait ? -1 : kSliceMs)) {
        done(job->result());
        return;
    }
    m_job = std::move(job);
    m_done = std::move(done);
    if (m_job->editsScene()) {
        m_project->editor = this;
        m_ctx.doc->setProperty("wpAgentEditing", true);
        qApp->installEventFilter(this);
    }
    // Pictures and files are made on another thread: look now and then.
    m_timer.start(m_job->editsScene() ? 0 : 4);
}

void McpSession::work()
{
    if (m_job && m_job->step(kSliceMs))
        finishJob();
}

void McpSession::finishJob()
{
    m_timer.stop();
    qApp->removeEventFilter(this);
    if (m_project->editor == this) {
        m_project->editor = nullptr;
        m_ctx.doc->setProperty("wpAgentEditing", false);
    }
    const auto job = std::move(m_job);
    const auto done = std::exchange(m_done, {});
    if (done)
        done(job->result());
}

// All of a script is one undo step, so nobody else can edit until it is done.
// That takes a moment at most. Moving the view, windows and Escape work.
bool McpSession::eventFilter(QObject *, QEvent *event)
{
    switch (event->type()) {
    case QEvent::KeyPress:
    case QEvent::ShortcutOverride:
        if (static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
            if (m_job)
                m_job->cancel(QStringLiteral("the user stopped it with Escape"));
            event->accept();
            return true;
        }
        return event->type() == QEvent::KeyPress;
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
        if (static_cast<QMouseEvent *>(event)->button() == Qt::MiddleButton)
            return false;
        if (m_ctx.tools)
            emit m_ctx.tools->message(tr("A connected client is drawing. Escape stops it."), 2000);
        return true;
    case QEvent::Close:
        if (m_job)
            m_job->cancel(QStringLiteral("the user closed a window"));
        return false;
    case QEvent::Shortcut:
    case QEvent::TabletPress:
    case QEvent::TouchBegin:
    case QEvent::Drop:
        return true;
    default:
        return false;
    }
}

// ---- wp_do -----------------------------------------------------------------------------

QString McpSession::checkpoint(const QString &op, const QString &name, bool *error)
{
    QUndoStack *stack = m_ctx.doc->undoStack();
    auto &checkpoints = m_project->checkpoints;
    const auto valid = [stack](const Project::Checkpoint &c) {
        return c.index <= stack->count() && (c.index == 0 || stack->command(c.index - 1) == c.last);
    };
    if (op == QLatin1String("checkpoints")) {
        QStringList out;
        for (auto it = checkpoints.cbegin(); it != checkpoints.cend(); ++it)
            if (valid(*it))
                out << it.key();
        return out.isEmpty() ? QStringLiteral("none") : out.join(QLatin1Char(' '));
    }
    if (op == QLatin1String("checkpoint")) {
        const QString key = name.isEmpty() ? QString::number(checkpoints.size() + 1) : name.left(40);
        checkpoints[key] = { stack->index(), stack->index() ? stack->command(stack->index() - 1) : nullptr };
        return QStringLiteral("ok checkpoint %1").arg(key);
    }
    const auto it = checkpoints.constFind(name);
    if (it == checkpoints.cend() || !valid(*it)) {
        *error = true;
        return QStringLiteral("no checkpoint \"%1\"%2")
            .arg(name.left(40), it == checkpoints.cend() ? QString() : QStringLiteral(": the history it belonged to is gone"));
    }
    stack->setIndex(it->index);
    return QStringLiteral("ok back at %1").arg(name);
}

// new illustration|animation|webtoon|slides [WxH] [fps=24] [frames=48] [discard]
// open NAME.wpro in the MCP folder, or a path
// Each in a tab of its own; with discard in place of the one that is in front.
Reply McpSession::project(const QString &op, QStringList words)
{
    Document &doc = *m_ctx.doc;
    const auto bad = [](const QString &text) { return Reply { text, true }; };
    bool discard = false;
    QString path = words.value(0);
    if (op == QLatin1String("open")) {
        if (path.endsWith(QLatin1String(" discard"))) {
            discard = true;
            path.chop(8);
        }
    } else {
        discard = words.removeAll(QStringLiteral("discard")) > 0;
    }
    auto *window = qobject_cast<MainWindow *>(m_ctx.window);
    if (!window && doc.isModified() && !discard)
        return bad(QStringLiteral("the open project has changes that are not saved. run file.save or save NAME first, or add discard at the end"));
    const quint64 before = window ? window->tabs()->front().number : 0;
    if (op == QLatin1String("open")) {
        path = userPath(path);
        if (!path.endsWith(QStringLiteral(".") + io::kProjectExtension, Qt::CaseInsensitive))
            path += QStringLiteral(".") + io::kProjectExtension;
        QFileInfo file(path);
        if (!mayUseAnyPlace())
            file = QFileInfo(insideFolder(path));
        else if (!isFullPath(path))
            file = QFileInfo(QDir(filesFolder()).filePath(path));
        if (!file.isFile() || file.suffix().compare(QLatin1String(io::kProjectExtension), Qt::CaseInsensitive) != 0)
            return bad(QStringLiteral("no project \"%1\". files lists the MCP folder").arg(path.left(200)));
        if (!window || !window->openFile(file.absoluteFilePath()))
            return bad(QStringLiteral("the project could not be opened. wp_do win shows a message, if there is one"));
    } else {
        const QStringList kinds { "animation", "illustration", "webtoon", "slides" };
        const QString kind = words.isEmpty() ? QString() : words.takeFirst();
        if (!kinds.contains(kind))
            return bad(QStringLiteral("new %1 [WxH] [fps=24] [frames=48]").arg(kinds.join(QLatin1Char('|'))));
        auto scene = Scene::createDefault();
        scene->kind = projectKindFromId(kind);
        const QSize usual = kind == QLatin1String("webtoon") ? QSize(800, 2400) : QSize(1920, 1080);
        scene->width = usual.width();
        scene->height = usual.height();
        int frames = kind == QLatin1String("animation") ? 48 : 1;
        static const QRegularExpression size(QStringLiteral("^(\\d+)x(\\d+)$"));
        for (const QString &w : std::as_const(words)) {
            bool ok = true;
            if (const auto m = size.match(w); m.hasMatch()) {
                scene->width = m.captured(1).toInt();
                scene->height = m.captured(2).toInt();
            } else if (w.startsWith(QLatin1String("fps="))) {
                scene->fps = w.mid(4).toDouble(&ok);
            } else if (w.startsWith(QLatin1String("frames="))) {
                frames = w.mid(7).toInt(&ok);
            } else {
                ok = false;
            }
            if (!ok || scene->width < 16 || scene->height < 16 || scene->width > 16384 || scene->height > 16384
                || !(scene->fps >= 1 && scene->fps <= 120) || frames < 1 || frames > 100000)
                return bad(QStringLiteral("\"%1\": size 16x16..16384x16384, fps=1..120, frames=1..100000").arg(w.left(30)));
        }
        scene->setFrameCount(frames);
        if (window)
            window->showProject(std::move(scene));
        else
            doc.resetScene(std::move(scene));
    }
    if (discard && window)
        for (int i = 0; i < window->tabs()->count(); ++i)
            if (window->tabs()->at(i)->number == before && i != window->tabs()->current()) {
                window->tabs()->drop(i);
                break;
            }
    m_seenProject = m_project->number; // It knows, having asked for it
    return { QStringLiteral("ok ") + text(get(QStringLiteral("scene"))) };
}

// tab N|NAME          shows another open project
// close [N|NAME] [discard]
Reply McpSession::tab(const QString &op, QString rest)
{
    const auto bad = [](const QString &text) { return Reply { text, true }; };
    auto *window = qobject_cast<MainWindow *>(m_ctx.window);
    if (!window)
        return bad(QStringLiteral("no window"));
    ProjectTabs &tabs = *window->tabs();
    bool discard = false;
    if (rest == QLatin1String("discard") || rest.endsWith(QLatin1String(" discard"))) {
        discard = true;
        rest = rest.chopped(7).trimmed();
    }
    int at = tabs.current();
    if (!rest.isEmpty()) {
        bool number = false;
        at = rest.toInt(&number) - 1;
        if (!number) {
            at = -1;
            for (int i = 0; i < tabs.count() && at < 0; ++i)
                if (tabs.name(i).compare(rest, Qt::CaseInsensitive) == 0
                    || QFileInfo(tabs.path(i)).fileName().compare(rest, Qt::CaseInsensitive) == 0)
                    at = i;
        }
        if (!tabs.at(at))
            return bad(QStringLiteral("no open project \"%1\". wp_get projects lists them").arg(rest.left(60)));
    } else if (op == QLatin1String("tab")) {
        return bad(QStringLiteral("tab N|NAME. wp_get projects lists them"));
    }
    if (op == QLatin1String("tab")) {
        tabs.activate(at);
    } else {
        if (tabs.isModified(at) && !discard)
            return bad(QStringLiteral("\"%1\" has changes that are not saved. Save it, or add discard at the end")
                           .arg(tabs.name(at).left(60)));
        tabs.drop(at);
    }
    m_seenProject = m_project->number;
    return { QStringLiteral("ok ") + text(get(QStringLiteral("scene"))) };
}

// bring NAME.wpro [turn|strip|scenes] [hold=48] [fit=width|whole|none] [pages=1-5]
Reply McpSession::bring(const QString &words)
{
    const auto bad = [](const QString &text) { return Reply { text, true }; };
    static const QRegularExpression form(
        QStringLiteral("^(.+?\\.%1)((?:\\s+\\S+)*)$").arg(QLatin1String(io::kProjectExtension)),
        QRegularExpression::CaseInsensitiveOption);
    const auto parts = form.match(words);
    if (!parts.hasMatch())
        return bad(QStringLiteral("bring NAME.wpro [turn|strip|scenes] [hold=48] [fit=width|whole|none] [still] [pages=1-5]"));
    const QString wanted = userPath(parts.captured(1));
    QFileInfo file(wanted);
    if (!mayUseAnyPlace())
        file = QFileInfo(insideFolder(wanted));
    else if (!isFullPath(wanted))
        file = QFileInfo(QDir(filesFolder()).filePath(wanted));
    pageimport::Options o;
    o.at = m_ctx.doc->currentFrame();
    int first = 1, last = 1 << 30;
    for (const QString &w : parts.captured(2).split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        static const QRegularExpression range(QStringLiteral("^pages=(\\d+)(?:-(\\d+))?$"));
        bool ok = true;
        if (w == QLatin1String("turn"))
            o.arrange = pageimport::Arrange::InTurn;
        else if (w == QLatin1String("strip"))
            o.arrange = pageimport::Arrange::Strip;
        else if (w == QLatin1String("scenes"))
            o.arrange = pageimport::Arrange::Scenes;
        else if (w == QLatin1String("still"))
            o.travel = false;
        else if (w == QLatin1String("fit=width"))
            o.fit = pageimport::Fit::Width;
        else if (w == QLatin1String("fit=whole"))
            o.fit = pageimport::Fit::Whole;
        else if (w == QLatin1String("fit=none"))
            o.fit = pageimport::Fit::None;
        else if (w.startsWith(QLatin1String("hold=")))
            o.hold = w.mid(5).toInt(&ok);
        else if (const auto m = range.match(w); m.hasMatch()) {
            first = m.captured(1).toInt();
            last = m.captured(2).isEmpty() ? first : m.captured(2).toInt();
        } else
            ok = false;
        if (!ok || o.hold < 1 || o.hold > 100000)
            return bad(QStringLiteral("\"%1\" is not known here").arg(w.left(40)));
    }
    QString error;
    const auto from = file.isFile() ? io::loadScene(file.absoluteFilePath(), &error) : nullptr;
    if (!from)
        return bad(QStringLiteral("no project \"%1\". files lists the MCP folder").arg(parts.captured(1).left(200)));
    const QStringList names = pages::names(*from);
    for (int i = std::max(first, 1); i <= std::min<qint64>(last, names.size()); ++i)
        o.pages << names[i - 1];
    if (o.pages.isEmpty())
        return bad(QStringLiteral("it has %1 pages").arg(names.size()));
    const AgentScope scope(m_ctx.doc);
    const auto result = pageimport::bring(*m_ctx.doc, *from, o);
    if (!result.ok())
        return bad(result.error);
    return { QStringLiteral("ok %1 pages until F%2 ").arg(result.pages).arg(result.end) + text(get(QStringLiteral("scene"))) };
}

void McpSession::edit(const QJsonObject &args, bool wait, Done done)
{
    Document &doc = *m_ctx.doc;
    const QString script = args.value("script").toString();
    // An open dialog is operated, everything else waits for it.
    if (const QString line = script.trimmed(); line == QLatin1String("win") || line.startsWith(QLatin1String("win "))) {
        const Reply r = operateWindow(line.mid(3).trimmed());
        return done(textResult(r.text, r.error));
    }
    const bool turn = std::exchange(m_resumed, false);
    const Wait why = blocker();
    // A dialog of a command is for the client to answer, not to wait for.
    if (wait || why == Wait::CommandDialog) {
        if (why != Wait::No)
            return done(textResult(busyReason(), true));
    } else if (why != Wait::No || (!turn && !m_project->waiting.isEmpty())) {
        if (m_project->waiting.size() >= 32)
            return done(textResult(QStringLiteral("busy: 32 calls are already waiting. Nothing was changed, send it again later"), true));
        Project::Waiting entry { this, args, std::move(done), {} };
        entry.since.start();
        m_project->waiting.append(std::move(entry));
        if (!m_project->turn.isActive()) {
            m_project->turn.disconnect();
            connect(&m_project->turn, &QTimer::timeout, this, &McpSession::pump);
            m_project->turn.start(8);
        }
        return;
    }
    const QString request = script.trimmed();
    if (!request.contains(QLatin1Char('\n'))
        && (request.startsWith(QLatin1String("new ")) || request.startsWith(QLatin1String("open "))
            || request.startsWith(QLatin1String("bring ")))) {
        QStringList words = request.simplified().split(QLatin1Char(' '));
        const QString op = words.takeFirst();
        if (op == QLatin1String("bring")) {
            const Reply r = bring(request.mid(6).trimmed());
            return done(textResult(r.text, r.error));
        }
        const Reply r = project(op, op == QLatin1String("open") ? QStringList { request.section(QLatin1Char(' '), 1).trimmed() } : words);
        return done(textResult(r.text, r.error));
    }
    if (!request.contains(QLatin1Char('\n')))
        for (const char *op : { "tab", "close" })
            if (const QLatin1String verb(op); request == verb || request.startsWith(verb + QLatin1Char(' '))) {
                const Reply r = tab(verb, request.mid(verb.size()).simplified());
                return done(textResult(r.text, r.error));
            }
    if (m_seenProject != m_project->number) {
        return done(textResult(QStringLiteral("the user has opened another project. Nothing was changed. "
                                              "Look at it first: ") + text(get(QStringLiteral("scene"))), true));
    }
    if (args.contains("rev")) {
        QString rev = args.value("rev").toString();
        if (!rev.startsWith(QLatin1Char('r')))
            rev.prepend(QLatin1Char('r'));
        if (rev != revision())
            return done(textResult(QStringLiteral("stale revision: the project is at %1, somebody edited it. "
                                                  "Nothing was changed. Look again, then send with the new one")
                                       .arg(revision()), true));
    }
    // Alone, `check` looks at the picture; among other lines it only reads the script.
    if (const QString line = script.simplified(); !script.trimmed().contains(QLatin1Char('\n'))
        && (line == QLatin1String("check") || line.startsWith(QLatin1String("check ")))) {
        const Reply r = checkPicture(doc, line.mid(6));
        return done(textResult(r.text, r.error));
    }
    const QString id = args.value("id").toString().left(64);
    if (!id.isEmpty())
        for (const Project::Answered &before : std::as_const(m_project->answered))
            if (before.id == id && before.script == script)
                return done(textResult(text(before.answer) + QStringLiteral(" (done before, not repeated)")));
    const auto finished = [this, script, id, done = std::move(done)](const QJsonObject &result) {
        QJsonObject out = result;
        const bool error = result.value("isError").toBool();
        const QString said = text(result);
        if (!error && !said.startsWith(QLatin1String("pending ")) && !script.startsWith(QLatin1String("render "))) {
            if (auto *journal = Journal::active(m_ctx.doc))
                journal->note("wpl "
                    + QString::fromUtf8(QJsonDocument(QJsonArray { script }).toJson(QJsonDocument::Compact)));
            m_recent.append(QString::number(++m_step) + " " + script);
            if (m_recent.size() > 32)
                m_recent.removeFirst();
            if (said.startsWith(QLatin1String("ok"))) {
                // After the first line, which has the counts.
                const qsizetype end = said.indexOf(QLatin1Char('\n'));
                const QString first = end < 0 ? said : said.left(end);
                out = textResult(first + QLatin1Char(' ') + revision() + (end < 0 ? QString() : said.mid(end)));
            }
        }
        // After an error nothing was changed, so trying again is right.
        if (!id.isEmpty() && !error) {
            m_project->answered.append({ id, script, out });
            if (m_project->answered.size() > 64)
                m_project->answered.removeFirst();
        }
        done(out);
    };

    const AgentScope origin(&doc);
    const QString line = script.trimmed();
    const QString op = line.section(QRegularExpression(QStringLiteral("\\s")), 0, 0);
    if (!line.contains(QLatin1Char('\n'))) {
        if (const auto view = viewOperation(m_ctx, line))
            return finished(textResult(view->text, view->error));
        if (const auto cleaned = cleanOperation(doc, line, 1000))
            return finished(textResult(cleaned->text, cleaned->error));
        if (const auto material = materialOperation(m_ctx, line, 1000))
            return finished(textResult(material->text, material->error));
        if (op == QLatin1String("version")) {
            const Reply r = versionOperation(doc, line);
            return finished(textResult(r.text, r.error));
        }
        if (op.startsWith(QLatin1String("checkpoint")) || op == QLatin1String("restore")) {
            bool error = false;
            const QString said = checkpoint(op, line.section(QLatin1Char(' '), 1).trimmed(), &error);
            return finished(textResult(said, error));
        }
        if (op == QLatin1String("autosave")) {
            const Reply r = autosaveOperation(m_ctx, line, mayUseAnyPlace());
            return finished(textResult(r.text, r.error));
        }
        const bool copy = line.startsWith(QLatin1String("save copy "));
        if (op == QLatin1String("save") && !copy) {
            QString why;
            auto job = saveProject(m_ctx, line, mayUseAnyPlace(), revision(), &why);
            if (!job)
                return finished(textResult(why, true));
            return start(std::move(job), wait, finished);
        }
        if (isFileOperation(op)) {
            QString why;
            setFreePaths(mayUseAnyPlace());
            auto job = files(m_ctx, copy ? QStringLiteral("save ") + line.mid(10) : line, revision(), &why);
            setFreePaths(false);
            if (!job)
                return finished(textResult(why, true));
            if (op == QLatin1String("import"))
                m_seenProject = m_project->number; // A package opens in a tab: it knows
            return start(std::move(job), wait, finished);
        }
        if (op == QLatin1String("3d")) {
            QString why;
            if (auto job = spaceLoadJob(m_ctx, line, &why))
                return start(std::move(job), wait, finished);
            if (!why.isEmpty())
                return finished(textResult(why, true));
        }
        if (!isObjectOperation(op) && op != QLatin1String("3d"))
            if (const auto reply = control(m_ctx, line))
                return finished(textResult(reply->text, reply->error));
    }
    if (const auto stored = storePose(m_ctx, line, m_memory))
        return finished(textResult(stored->text, stored->error));
    start(std::make_unique<ScriptJob>(m_ctx, script, &m_memory), wait, finished);
}

// ---- wp_get, wp_log ----------------------------------------------------------------------

QJsonObject McpSession::get(const QString &what)
{
    Document &doc = *m_ctx.doc;
    const Scene &scene = doc.scene();
    // Several questions at once: "scene; layers; cam". Answers in that order.
    if (what.contains(QLatin1Char(';'))) {
        QStringList answers;
        bool error = false;
        const QStringList questions = what.split(QLatin1Char(';'), Qt::SkipEmptyParts);
        for (const QString &question : questions.mid(0, 8)) {
            const QJsonObject one = get(question);
            answers << text(one);
            error = error || one.value("isError").toBool();
        }
        return textResult(answers.join(QLatin1Char('\n')), error);
    }
    QStringList words = what.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const QString op = words.isEmpty() ? QStringLiteral("scene") : words.takeFirst();
    if (op == QLatin1String("scene") || op == QLatin1String("context")) {
        m_seenProject = m_project->number;
        QString out = QStringLiteral("%1x%2 %3fps %4f %5 F%6 %7")
                          .arg(scene.width)
                          .arg(scene.height)
                          .arg(scene.fps)
                          .arg(scene.frameCount)
                          .arg(ids::layer(doc, doc.currentLayerUid()))
                          .arg(doc.currentFrame() + 1)
                          .arg(revision());
        if (const qint64 worked = workedSeconds(doc); worked >= 60)
            out += QStringLiteral(" worked=%1min").arg(worked / 60);
        if (scene.cut.lengthLocked)
            out += QStringLiteral(" length-locked");
        const QString path = doc.filePath();
        out += QStringLiteral(" \"%1\"%2").arg(path.isEmpty() ? QStringLiteral("untitled") : QFileInfo(path).completeBaseName(),
            doc.isModified() ? QStringLiteral(" unsaved") : QString());
        if (autosaves(doc))
            out += QStringLiteral(" autosave");
        if (op == QLatin1String("context"))
            out += QStringLiteral(" %1 definitions log %2..%3")
                       .arg(m_memory.poses.size())
                       .arg(m_step - m_recent.size() + 1)
                       .arg(m_step);
        return textResult(out);
    }
    if (op == QLatin1String("check")) {
        const Reply r = checkPicture(doc, words.join(QLatin1Char(' ')));
        return textResult(r.text, r.error);
    }
    if (op == QLatin1String("cam"))
        return textResult(describeCamera(doc).text);
    if (op == QLatin1String("versions")) {
        const Reply r = listVersions(doc);
        return textResult(r.text, r.error);
    }
    if (op == QLatin1String("rig"))
        return textResult(describeRig(doc));
    if (op == QLatin1String("symbols")) {
        const Reply r = listSymbols(doc, words.value(0).remove(QLatin1Char('@')).toInt());
        return textResult(r.text, r.error);
    }
    if (op == QLatin1String("projects")) {
        auto *window = qobject_cast<MainWindow *>(m_ctx.window);
        if (!window)
            return textResult(QStringLiteral("1* \"%1\"").arg(scene.name));
        QStringList rows;
        ProjectTabs &tabs = *window->tabs();
        for (int i = 0; i < tabs.count(); ++i) {
            const bool front = i == tabs.current();
            // A tab of last time may not have been read yet: it has no scene.
            const auto &session = tabs.at(i)->session;
            const Scene *s = front ? &scene : session ? session->scene.get() : nullptr;
            QString row = QStringLiteral("%1%2 \"%3\"")
                              .arg(i + 1)
                              .arg(front ? QStringLiteral("*") : QString(), tabs.name(i).left(60));
            row += s ? QStringLiteral(" %1 %2x%3").arg(projectKindId(s->kind)).arg(s->width).arg(s->height)
                     : QStringLiteral(" not read yet");
            if (tabs.isModified(i))
                row += QStringLiteral(" unsaved");
            rows << row;
        }
        return textResult(rows.join(QLatin1Char('\n')));
    }
    if (op == QLatin1String("sound") || op == QLatin1String("shots")) {
        const Reply r = op == QLatin1String("sound")
            ? listSound(doc) : listShots(doc, words.value(0).remove(QLatin1Char('@')).toInt());
        return textResult(r.text, r.error);
    }
    if (op == QLatin1String("nodes")) {
        const Reply r = listNodes(doc, words.value(0).remove(QLatin1Char('@')).toInt());
        return textResult(r.text, r.error);
    }
    if (op == QLatin1String("pages")) {
        const Reply r = listPages(doc, words.value(0).remove(QLatin1Char('@')).toInt());
        return textResult(r.text, r.error);
    }
    if (op == QLatin1String("3d")) {
        const Reply r = describeSpace(doc, what.simplified().section(QLatin1Char(' '), 1));
        return textResult(r.text, r.error);
    }
    if (op == QLatin1String("texts")) {
        const Reply r = listTexts(doc, words);
        return textResult(r.text, r.error);
    }
    if (op == QLatin1String("poses") || op == QLatin1String("layers")) {
        const bool layers = op == QLatin1String("layers");
        bool ok = true;
        const int offset = words.isEmpty() ? 0 : QString(words[0]).remove(QLatin1Char('@')).toInt(&ok);
        const auto list = scene.layersInOrder();
        const QStringList names = m_memory.poses.keys();
        const int count = int(layers ? list.size() : names.size());
        if (!ok || offset < 0 || offset > count)
            return textResult(QStringLiteral("offset 0..%1").arg(count), true);
        QStringList rows;
        for (int i = offset; i < count && i < offset + 32; ++i) {
            if (!layers) {
                rows << names[i];
                continue;
            }
            // Only what is not usual.
            const Layer *l = list[i];
            QStringList row { ids::layer(doc, l->uid),
                l->isDrawingLayer() ? (l->artMode[int(ArtLayer::Line)] == ArtMode::Vector ? "vec" : "ras")
                                    : layerTypeName(l->type).toLower(),
                l->name.left(48) };
            if (l->depth() > 0)
                row << QStringLiteral("in=") + ids::layer(doc, l->parent->uid);
            if (const double o = l->transform.channel(Channel::Opacity).valueAt(doc.currentFrame()); o < 99.95)
                row << QStringLiteral("op=%1").arg(std::lround(o));
            if (l->blend != BlendMode::Normal)
                row << QStringLiteral("blend=") + blendModeName(l->blend).remove(QLatin1Char(' ')).toLower();
            if (l->clipToBelow)
                row << QStringLiteral("clip");
            if (!l->visible)
                row << QStringLiteral("hidden");
            if (l->isEffectivelyLocked())
                row << QStringLiteral("locked");
            if (l->draft)
                row << QStringLiteral("draft");
            if (l->mask)
                row << QStringLiteral("mask");
            if (!l->effects.isEmpty())
                row << QStringLiteral("fx%1").arg(l->effects.size());
            if (l->drawings.size() != 1 && l->isDrawingLayer())
                row << QStringLiteral("%1cels").arg(l->drawings.size());
            rows << row.join(QLatin1Char(' '));
        }
        if (offset + 32 < count)
            rows << QStringLiteral("more %1").arg(offset + 32);
        return textResult(rows.join(layers ? QLatin1Char('\n') : QLatin1Char(' ')));
    }
    if (op == QLatin1String("frame")) {
        const Drawing *cel = doc.currentDrawing();
        const Layer *l = doc.currentLayer();
        return textResult(QStringLiteral("F%1 %2 %3 %4")
                              .arg(doc.currentFrame() + 1)
                              .arg(ids::layer(doc, doc.currentLayerUid()))
                              .arg(cel ? cel->name : QStringLiteral("-"))
                              .arg(cel && l ? contents(*cel, gridToLocal(scene, *l, doc.currentFrame(), 1000).inverted())
                                            : QStringLiteral("empty")));
    }
    if (op == QLatin1String("objs") || op == QLatin1String("obj")) {
        const Reply r = op == QLatin1String("objs") ? listObjects(doc, words, 1000)
                                                    : showObject(doc, words.value(0), 1000);
        return textResult(r.text, r.error);
    }
    if (op == QLatin1String("mem"))
        return textResult(QStringLiteral("undo %1 steps, pixels %2 MB in memory %3 MB on disk")
                              .arg(doc.undoStack()->count())
                              .arg(DrawingDelta::memoryUsed() / 1000000)
                              .arg(DrawingDelta::diskUsed() / 1000000));
    if (op == QLatin1String("caps"))
        // One key=value a line.
        return textResult(QStringLiteral("version=%1\nlanguage=2\nproject=%2\npage=0..1000 (grid), y down\n"
                                         "canvas=%3x%4\nlayers=vec,ras\nscript_letters=8000000\nmarks=250000\n"
                                         "points=6000000\nsee_size=2048\nrender_side=16384\nrender_pixels=140000000\n"
                                         "colour=sRGB 8 bit, alpha\nfiles=%5")
                              .arg(QCoreApplication::applicationVersion(), revision())
                              .arg(scene.width)
                              .arg(scene.height)
                              .arg(filesFolder().isEmpty() ? QStringLiteral("off") : filesFolder()));
    const Reply reply = inspect(m_ctx, what);
    return textResult(reply.text, reply.error);
}

QJsonObject McpSession::log(const QJsonObject &args) const
{
    const int since = args.value("since").toInt(
        args.contains("find") ? m_step - int(m_recent.size()) : std::max(0, m_step - 1));
    const int start = m_step - int(m_recent.size());
    if (since < 0 || since > m_step)
        return textResult(QStringLiteral("steps 0..%1").arg(m_step), true);
    if (since < start)
        return textResult(QStringLiteral("expired; earliest %1").arg(start + 1), true);
    if (const QString query = args.value("find").toString(); !query.isEmpty()) {
        QStringList hits;
        for (int i = since - start; i < m_recent.size() && hits.size() < 8; ++i)
            if (m_recent[i].contains(query, Qt::CaseInsensitive))
                hits << m_recent[i].section('\n', 0, 0).left(64);
        return textResult(hits.join('\n'));
    }
    const QString entry = m_recent.value(since - start);
    const int offset = args.value("offset").toInt(0);
    if (offset < 0 || offset > entry.size())
        return textResult(QStringLiteral("offset 0..%1").arg(entry.size()), true);
    const QString page = entry.mid(offset, 2000);
    return textResult(offset + page.size() < entry.size()
            ? page + QStringLiteral("\nmore %1").arg(offset + page.size())
            : page);
}

// ---- The protocol --------------------------------------------------------------------------

void McpSession::run(const QString &name, const QJsonObject &args, bool wait, Done done)
{
    if (name == QLatin1String("wp_do"))
        return edit(args, wait, std::move(done));
    if (name == QLatin1String("wp_get"))
        return done(get(args.value("what").toString()));
    if (name == QLatin1String("wp_log"))
        return done(log(args));
    if (name == QLatin1String("wp_see")) {
        m_seenProject = m_project->number;
        if (args.contains("version"))
            return done(versionPicture(*m_ctx.doc, args.value("version").toInt(), args.value("size").toInt()));
        // The same question about an unchanged project has the same answer:
        // the last few are kept, for all clients together. A file that a
        // picture is compared with may change, so those are drawn again.
        QString key;
        if (args.value("ref").toString().isEmpty())
            key = revision()
                + QStringLiteral(" %1 %2 %3 ").arg(m_ctx.doc->currentFrame()).arg(m_ctx.doc->currentPage())
                      .arg(Scene::includeCorrectionsInOutput())
                + QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Compact));
        for (const Project::Looked &before : std::as_const(m_project->pictures))
            if (!key.isEmpty() && before.key == key) {
                *m_looked = before.looked;
                return done(before.answer);
            }
        QString why;
        auto job = see(*m_ctx.doc, args, revision(), m_looked, &why);
        if (!job)
            return done(textResult(why, true));
        return start(std::move(job), wait, [this, key, done = std::move(done)](const QJsonObject &result) {
            if (!key.isEmpty() && !result.value("isError").toBool()) {
                // Small computers: eight small pictures or one large one, 16 MB in all.
                auto &kept = m_project->pictures;
                kept.append({ key, result, *m_looked });
                const auto bytes = [&kept] {
                    qint64 sum = 0;
                    for (const Project::Looked &one : std::as_const(kept))
                        sum += one.looked.picture.sizeInBytes() * 3 / 2; // and what was sent
                    return sum;
                };
                while (kept.size() > 8 || (kept.size() > 1 && bytes() > 16 * 1024 * 1024))
                    kept.removeFirst();
            }
            done(result);
        });
    }
    if (name == QLatin1String("wp_help")) {
        const QString topic = args.value("topic").toString().simplified();
        if (topic.isEmpty() || topic == QLatin1String("verbs"))
            return done(textResult(syntax()));
        if (topic == QLatin1String("3d"))
            return done(textResult(spaceHelp()));
        if (topic == QLatin1String("production"))
            return done(textResult(productionHelp()));
        if (topic == QLatin1String("nature"))
            return done(textResult(natureHelp()));
        if (const QString more = syntaxMore(topic); !more.isEmpty())
            return done(textResult(more));
        const Reply reply = reference(m_ctx, topic);
        return done(textResult(reply.text, reply.error));
    }
    done(textResult(QStringLiteral("unknown tool"), true));
}

QJsonObject McpSession::call(const QString &name, const QJsonObject &args)
{
    QJsonObject out;
    run(name, args, true, [&out](const QJsonObject &result) { out = result; });
    return out;
}

const QByteArrayList &protocolVersions()
{
    static const QByteArrayList versions { "2025-11-25", "2025-06-18", "2025-03-26" };
    return versions;
}

QByteArray McpSession::receive(const QByteArray &request)
{
    QByteArray out;
    handle(request, true, [&out](const QByteArray &reply) { out = reply; });
    return out;
}

void McpSession::receive(const QByteArray &request, Answer answer)
{
    handle(request, false, std::move(answer));
}

void McpSession::handle(const QByteArray &request, bool wait, Answer answer)
{
    QJsonParseError parse;
    const auto json = QJsonDocument::fromJson(request, &parse);
    const auto msg = json.object();
    const auto id = msg.value("id");
    const QJsonObject response { { "jsonrpc", "2.0" }, { "id", id.isUndefined() ? QJsonValue::Null : id } };
    const auto send = [response, answer](const char *key, const QJsonObject &value) {
        QJsonObject out = response;
        out[QLatin1String(key)] = value;
        answer(QJsonDocument(out).toJson(QJsonDocument::Compact) + '\n');
    };
    const auto fail = [&](int code, const QString &message) {
        send("error", QJsonObject { { "code", code }, { "message", message } });
    };
    const auto method = msg.value("method").toString();
    const auto params = msg.value("params").toObject();
    if (parse.error != QJsonParseError::NoError)
        return fail(-32700, QStringLiteral("parse"));
    if (!json.isObject() || msg.value("jsonrpc") != "2.0" || method.isEmpty()
        || (!id.isUndefined() && !id.isString() && !id.isDouble()))
        return fail(-32600, QStringLiteral("request"));
    if (id.isUndefined())
        return answer({});
    if (method == QLatin1String("initialize")) {
        m_initialized = true;
        // What the client asks for, if it is known here.
        const QByteArray asked = params.value("protocolVersion").toString().toLatin1();
        const QByteArray version = protocolVersions().contains(asked) ? asked : protocolVersions().first();
        const QString hello = QStringLiteral(
            "WiderPro draws and animates. Read wp_help once, then draw with wp_do and check with wp_see. "
            "Good pictures: curves (D paths, C lines) instead of polygons, a sketch layer first, varied "
            "shapes, brushes and ramps for shading (wp_help shading), clip layers for shadows. Open now: ")
            + text(get(QStringLiteral("scene")));
        return send("result",
            { { "protocolVersion", QString::fromLatin1(version) },
                { "capabilities", QJsonObject { { "tools", QJsonObject {} } } },
                { "serverInfo", QJsonObject { { "name", "WiderPro" }, { "version", "0.2" } } },
                { "instructions", hello } });
    }
    if (method == QLatin1String("ping"))
        return send("result", {});
    if (!m_initialized)
        return fail(-32002, QStringLiteral("initialize first"));
    if (method == QLatin1String("tools/list"))
        return send("result", { { "tools", tools() } });
    if (method != QLatin1String("tools/call"))
        return fail(-32601, QStringLiteral("method"));
    const auto name = params.value("name").toString();
    const auto args = params.value("arguments");
    QJsonObject schema;
    for (const auto &tool : tools())
        if (tool.toObject().value("name") == name)
            schema = tool.toObject().value("inputSchema").toObject();
    if (schema.isEmpty() || !(args.isUndefined() || args.isObject()))
        return fail(-32602, QStringLiteral("no tool \"%1\"").arg(name.left(40)));
    const auto properties = schema.value("properties").toObject();
    const auto given = args.toObject();
    for (const auto &key : schema.value("required").toArray())
        if (!given.contains(key.toString()))
            return fail(-32602, QStringLiteral("%1 needs \"%2\"").arg(name, key.toString()));
    for (auto it = given.begin(); it != given.end(); ++it) {
        const auto type = properties.value(it.key()).toObject().value("type").toString();
        if (!((type == QLatin1String("string") && it->isString())
                || (type == QLatin1String("integer") && it->isDouble() && it->toInt() == it->toDouble())))
            return fail(-32602,
                type.isEmpty() ? QStringLiteral("%1 has no argument \"%2\"").arg(name, it.key().left(40))
                               : QStringLiteral("%1: \"%2\" must be %3").arg(name, it.key(), type));
    }
    if (m_job) {
        const QString at = m_job->progress();
        return send("result",
            textResult(QStringLiteral("busy: the call before is still being worked on%1. Send this again in a second")
                           .arg(at.isEmpty() ? at : QStringLiteral(", at ") + at),
                true));
    }
    run(name, given, wait, [send](const QJsonObject &result) { send("result", result); });
}

} // namespace wp::agent
