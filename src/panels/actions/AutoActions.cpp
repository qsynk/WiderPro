#include "panels/actions/AutoActions.h"

#include "app/ActionManager.h"
#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "core/Document.h"

#include <QAction>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

#include <algorithm>

namespace wp {

namespace {

    constexpr qint64 kMaxJsonBytes = 8 * 1024 * 1024;

    QString defaultStoragePath()
    {
        return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
            + QStringLiteral("/auto_actions.json");
    }

    QString stripMnemonic(QString text)
    {
        text.replace(QStringLiteral("&&"), QStringLiteral("\x01"));
        text.remove(QLatin1Char('&'));
        text.replace(QStringLiteral("\x01"), QStringLiteral("&"));
        return text.trimmed();
    }

    QString freshUuid()
    {
        return QUuid::createUuid().toString(QUuid::WithoutBraces);
    }

} // namespace

QJsonObject AutoActionStep::toJson() const
{
    QJsonObject o;
    o.insert(QStringLiteral("commandId"), commandId);
    o.insert(QStringLiteral("label"), label);
    o.insert(QStringLiteral("enabled"), enabled);
    return o;
}

std::optional<AutoActionStep> AutoActionStep::fromJson(const QJsonObject &obj)
{
    const QString cid = obj.value(QStringLiteral("commandId")).toString().trimmed();
    if (cid.isEmpty())
        return std::nullopt;
    AutoActionStep s;
    s.commandId = cid;
    s.label = obj.value(QStringLiteral("label")).toString();
    s.enabled = obj.value(QStringLiteral("enabled")).toBool(true);
    return s;
}

QJsonObject AutoAction::toJson() const
{
    QJsonObject o;
    o.insert(QStringLiteral("id"), id);
    o.insert(QStringLiteral("name"), name);
    QJsonArray arr;
    for (const AutoActionStep &s : steps)
        arr.push_back(s.toJson());
    o.insert(QStringLiteral("steps"), arr);
    return o;
}

std::optional<AutoAction> AutoAction::fromJson(const QJsonObject &obj)
{
    const QString n = obj.value(QStringLiteral("name")).toString().trimmed();
    if (n.isEmpty())
        return std::nullopt;
    AutoAction a;
    a.id = obj.value(QStringLiteral("id")).toString();
    if (a.id.isEmpty())
        a.id = freshUuid();
    a.name = n;
    const QJsonArray arr = obj.value(QStringLiteral("steps")).toArray();
    for (const QJsonValue &v : arr) {
        if (auto step = AutoActionStep::fromJson(v.toObject()))
            a.steps.push_back(std::move(*step));
    }
    return a;
}

QJsonObject AutoActionSet::toJson() const
{
    QJsonObject o;
    o.insert(QStringLiteral("id"), id);
    o.insert(QStringLiteral("name"), name);
    QJsonArray arr;
    for (const AutoAction &a : actions)
        arr.push_back(a.toJson());
    o.insert(QStringLiteral("actions"), arr);
    return o;
}

std::optional<AutoActionSet> AutoActionSet::fromJson(const QJsonObject &obj)
{
    const QString n = obj.value(QStringLiteral("name")).toString().trimmed();
    if (n.isEmpty())
        return std::nullopt;
    AutoActionSet s;
    s.id = obj.value(QStringLiteral("id")).toString();
    if (s.id.isEmpty())
        s.id = freshUuid();
    s.name = n;
    const QJsonArray arr = obj.value(QStringLiteral("actions")).toArray();
    for (const QJsonValue &v : arr) {
        if (auto act = AutoAction::fromJson(v.toObject()))
            s.actions.push_back(std::move(*act));
    }
    return s;
}

// ---------------------------------------------------------------------------

AutoActionStore::AutoActionStore(QObject *parent)
    : QObject(parent)
    , m_storagePath(defaultStoragePath())
{
    ensureDefaultSet();
}

AutoActionStore::~AutoActionStore()
{
    disconnectRecording();
}

void AutoActionStore::setStoragePath(const QString &path)
{
    m_storagePath = path;
}

void AutoActionStore::ensureDefaultSet()
{
    if (!m_sets.isEmpty())
        return;
    AutoActionSet def;
    def.id = freshUuid();
    def.name = tr("Default Set");
    m_sets.push_back(std::move(def));
}

bool AutoActionStore::validAction(int setIndex, int actionIndex) const
{
    return setIndex >= 0 && setIndex < m_sets.size() && actionIndex >= 0
        && actionIndex < m_sets[setIndex].actions.size();
}

bool AutoActionStore::load(QString *error)
{
    stopRecording();
    QFile f(m_storagePath);
    if (!f.exists()) {
        m_sets.clear();
        ensureDefaultSet();
        emit changed();
        return true;
    }
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    const QByteArray data = f.read(kMaxJsonBytes + 1);
    if (data.size() > kMaxJsonBytes) {
        if (error)
            *error = tr("Auto Actions file is too large.");
        return false;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error)
            *error = pe.errorString();
        return false;
    }
    QVector<AutoActionSet> loaded;
    const QJsonArray setsArr = doc.object().value(QStringLiteral("sets")).toArray();
    for (const QJsonValue &v : setsArr) {
        if (auto s = AutoActionSet::fromJson(v.toObject()))
            loaded.push_back(std::move(*s));
    }
    m_sets = std::move(loaded);
    ensureDefaultSet();
    emit changed();
    return true;
}

bool AutoActionStore::save(QString *error) const
{
    if (m_storagePath.isEmpty())
        return false;
    const QString dir = QFileInfo(m_storagePath).absolutePath();
    if (!QDir().mkpath(dir)) {
        if (error)
            *error = tr("Cannot create directory %1.").arg(dir);
        return false;
    }
    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    QJsonArray setsArr;
    for (const AutoActionSet &s : m_sets)
        setsArr.push_back(s.toJson());
    root.insert(QStringLiteral("sets"), setsArr);

    QSaveFile f(m_storagePath);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!f.commit()) {
        if (error)
            *error = f.errorString();
        return false;
    }
    return true;
}

bool AutoActionStore::exportSet(int setIndex, const QString &path, QString *error) const
{
    if (setIndex < 0 || setIndex >= m_sets.size()) {
        if (error)
            *error = tr("Invalid action set.");
        return false;
    }
    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("set"), m_sets[setIndex].toJson());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!f.commit()) {
        if (error)
            *error = f.errorString();
        return false;
    }
    return true;
}

int AutoActionStore::importSet(const QString &path, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = f.errorString();
        return -1;
    }
    const QByteArray data = f.read(kMaxJsonBytes + 1);
    if (data.size() > kMaxJsonBytes) {
        if (error)
            *error = tr("Auto Action file is too large.");
        return -1;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error)
            *error = tr("Not a valid Auto Actions JSON file.");
        return -1;
    }
    const QJsonObject root = doc.object();
    std::optional<AutoActionSet> parsed;
    if (root.contains(QStringLiteral("set")))
        parsed = AutoActionSet::fromJson(root.value(QStringLiteral("set")).toObject());
    else
        parsed = AutoActionSet::fromJson(root);
    if (!parsed) {
        if (error)
            *error = tr("The file does not contain an Auto Action set.");
        return -1;
    }
    parsed->id = freshUuid();
    for (AutoAction &a : parsed->actions)
        a.id = freshUuid();
    m_sets.push_back(std::move(*parsed));
    const int idx = int(m_sets.size()) - 1;
    save();
    emit changed();
    return idx;
}

int AutoActionStore::addSet(const QString &name)
{
    AutoActionSet s;
    s.id = freshUuid();
    s.name = name.trimmed().isEmpty() ? tr("Action Set %1").arg(m_sets.size() + 1) : name.trimmed();
    m_sets.push_back(std::move(s));
    const int idx = int(m_sets.size()) - 1;
    save();
    emit changed();
    return idx;
}

bool AutoActionStore::removeSet(int setIndex)
{
    if (setIndex < 0 || setIndex >= m_sets.size() || m_sets.size() <= 1)
        return false;
    if (m_recording && m_recSet == setIndex)
        stopRecording();
    m_sets.removeAt(setIndex);
    if (m_recording && m_recSet > setIndex)
        --m_recSet;
    save();
    emit changed();
    return true;
}

bool AutoActionStore::renameSet(int setIndex, const QString &name)
{
    const QString n = name.trimmed();
    if (setIndex < 0 || setIndex >= m_sets.size() || n.isEmpty())
        return false;
    m_sets[setIndex].name = n;
    save();
    emit changed();
    return true;
}

int AutoActionStore::addAction(int setIndex, const QString &name)
{
    if (setIndex < 0 || setIndex >= m_sets.size())
        return -1;
    AutoAction a;
    a.id = freshUuid();
    a.name = name.trimmed().isEmpty()
        ? tr("Auto Action %1").arg(m_sets[setIndex].actions.size() + 1)
        : name.trimmed();
    m_sets[setIndex].actions.push_back(std::move(a));
    const int idx = int(m_sets[setIndex].actions.size()) - 1;
    save();
    emit changed();
    return idx;
}

int AutoActionStore::duplicateAction(int setIndex, int actionIndex)
{
    if (!validAction(setIndex, actionIndex))
        return -1;
    AutoAction copy = m_sets[setIndex].actions[actionIndex];
    copy.id = freshUuid();
    copy.name = tr("%1 Copy").arg(copy.name);
    m_sets[setIndex].actions.insert(actionIndex + 1, std::move(copy));
    save();
    emit changed();
    return actionIndex + 1;
}

bool AutoActionStore::removeAction(int setIndex, int actionIndex)
{
    if (!validAction(setIndex, actionIndex))
        return false;
    if (m_recording && m_recSet == setIndex && m_recAction == actionIndex)
        stopRecording();
    m_sets[setIndex].actions.removeAt(actionIndex);
    if (m_recording && m_recSet == setIndex && m_recAction > actionIndex)
        --m_recAction;
    save();
    emit changed();
    return true;
}

bool AutoActionStore::renameAction(int setIndex, int actionIndex, const QString &name)
{
    const QString n = name.trimmed();
    if (!validAction(setIndex, actionIndex) || n.isEmpty())
        return false;
    m_sets[setIndex].actions[actionIndex].name = n;
    save();
    emit changed();
    return true;
}

bool AutoActionStore::appendStep(int setIndex, int actionIndex, const AutoActionStep &step)
{
    if (!validAction(setIndex, actionIndex) || step.commandId.trimmed().isEmpty())
        return false;
    AutoActionStep copy = step;
    copy.commandId = copy.commandId.trimmed();
    if (copy.label.isEmpty())
        copy.label = commandDisplayName(copy.commandId);
    m_sets[setIndex].actions[actionIndex].steps.push_back(copy);
    save();
    emit changed();
    return true;
}

bool AutoActionStore::setStepEnabled(int setIndex, int actionIndex, int stepIndex, bool enabled)
{
    if (!validAction(setIndex, actionIndex))
        return false;
    auto &steps = m_sets[setIndex].actions[actionIndex].steps;
    if (stepIndex < 0 || stepIndex >= steps.size())
        return false;
    steps[stepIndex].enabled = enabled;
    save();
    emit changed();
    return true;
}

bool AutoActionStore::moveStep(int setIndex, int actionIndex, int fromIndex, int toIndex)
{
    if (!validAction(setIndex, actionIndex))
        return false;
    auto &steps = m_sets[setIndex].actions[actionIndex].steps;
    if (fromIndex < 0 || fromIndex >= steps.size() || toIndex < 0 || toIndex >= steps.size()
        || fromIndex == toIndex)
        return false;
    const AutoActionStep s = steps.takeAt(fromIndex);
    steps.insert(toIndex, s);
    save();
    emit changed();
    return true;
}

bool AutoActionStore::removeStep(int setIndex, int actionIndex, int stepIndex)
{
    if (!validAction(setIndex, actionIndex))
        return false;
    auto &steps = m_sets[setIndex].actions[actionIndex].steps;
    if (stepIndex < 0 || stepIndex >= steps.size())
        return false;
    steps.removeAt(stepIndex);
    save();
    emit changed();
    return true;
}

bool AutoActionStore::isRecordableCommand(const QString &commandId)
{
    const QString id = commandId.trimmed();
    if (id.isEmpty())
        return false;
    static const QStringList kExcluded = {
        QStringLiteral("edit.undo"),
        QStringLiteral("edit.redo"),
        QStringLiteral("timeline.manage"),
        QStringLiteral("file.saveIncremental"),
        QStringLiteral("file.new"),
        QStringLiteral("file.open"),
        QStringLiteral("file.openPackage"),
        QStringLiteral("file.save"),
        QStringLiteral("file.saveAs"),
        QStringLiteral("file.quit"),
        QStringLiteral("file.welcome"),
        QStringLiteral("shell.palette"),
    };
    if (kExcluded.contains(id))
        return false;
    if (id.startsWith(QLatin1String("help.")) || id.startsWith(QLatin1String("autoaction.")))
        return false;
    return true;
}

QString AutoActionStore::commandDisplayName(const QString &commandId)
{
    for (const CommandInfo &cmd : CommandRegistry::commands()) {
        if (cmd.id == commandId)
            return stripMnemonic(QCoreApplication::translate("wp::Commands", cmd.text));
    }
    if (QAction *a = ActionManager::instance()->action(commandId)) {
        const QString t = stripMnemonic(a->text());
        if (!t.isEmpty())
            return t;
    }
    return commandId;
}

void AutoActionStore::disconnectRecording()
{
    for (const QMetaObject::Connection &conn : m_recordConns)
        QObject::disconnect(conn);
    m_recordConns.clear();
}

bool AutoActionStore::startRecording(int setIndex, int actionIndex)
{
    if (m_playing || !validAction(setIndex, actionIndex))
        return false;
    stopRecording();
    m_recording = true;
    m_recSet = setIndex;
    m_recAction = actionIndex;

    const QList<ActionManager::Info> actions = ActionManager::instance()->all();
    for (const ActionManager::Info &info : actions) {
        if (!info.action || !isRecordableCommand(info.id))
            continue;
        const QString id = info.id;
        const QString label = stripMnemonic(info.action->text());
        QMetaObject::Connection c = connect(info.action, &QAction::triggered, this,
            [this, id, label]() { recordCommand(id, label); });
        m_recordConns.push_back(std::move(c));
    }

    emit recordingChanged(true);
    return true;
}

void AutoActionStore::stopRecording()
{
    if (!m_recording)
        return;
    disconnectRecording();
    m_recording = false;
    m_recSet = -1;
    m_recAction = -1;
    save();
    emit recordingChanged(false);
}

bool AutoActionStore::recordCommand(const QString &commandId, const QString &label)
{
    if (!m_recording || m_playing || !validAction(m_recSet, m_recAction))
        return false;
    if (!isRecordableCommand(commandId))
        return false;
    AutoActionStep step;
    step.commandId = commandId;
    step.label = label.isEmpty() ? commandDisplayName(commandId) : label;
    step.enabled = true;
    m_sets[m_recSet].actions[m_recAction].steps.push_back(step);
    emit stepRecorded(m_recSet, m_recAction, step);
    emit changed();
    return true;
}

int AutoActionStore::play(
    int setIndex, int actionIndex, const AppContext &ctx, QStringList *errors)
{
    if (!validAction(setIndex, actionIndex))
        return 0;
    const AutoAction snapshot = m_sets[setIndex].actions[actionIndex];
    return play(snapshot, ctx, errors);
}

int AutoActionStore::play(const AutoAction &action, const AppContext &ctx, QStringList *errors)
{
    if (m_playing)
        return 0;
    if (m_recording)
        stopRecording();

    // Count enabled steps first so we never create an empty undo macro.
    const bool hasEnabled = std::any_of(action.steps.cbegin(), action.steps.cend(),
        [](const AutoActionStep &s) { return s.enabled; });
    if (!hasEnabled)
        return 0;

    m_playing = true;
    int executed = 0;

    const QVector<CommandInfo> commands = CommandRegistry::commands();
    auto findCommand = [&](const QString &id) -> const CommandInfo * {
        for (const CommandInfo &cmd : commands)
            if (cmd.id == id)
                return &cmd;
        return nullptr;
    };

    // A command that replaces the document also clears the undo stack and our open macro.
    bool replaced = false;
    QMetaObject::Connection resetConn;
    if (ctx.doc)
        resetConn
            = connect(ctx.doc, &Document::documentReset, this, [&replaced]() { replaced = true; });

    bool started = false;
    const auto start = [&] {
        if (ctx.doc && !started) {
            ctx.doc->beginMacro(tr("Auto Action: %1").arg(action.name));
            started = true;
        }
    };

    for (const AutoActionStep &step : action.steps) {
        if (replaced) {
            if (errors)
                *errors << tr("Stopped: the document was replaced.");
            break;
        }
        if (!step.enabled)
            continue;
        // Imported JSON and manually added steps bypass the recorder.
        if (!isRecordableCommand(step.commandId)) {
            if (errors)
                *errors << tr("Skipped excluded command %1.").arg(step.commandId);
            continue;
        }
        if (const CommandInfo *cmd = findCommand(step.commandId)) {
            if (cmd->enabled && !cmd->enabled(ctx)) {
                if (errors)
                    *errors << tr("Skipped \"%1\" (currently unavailable).")
                                   .arg(step.label.isEmpty() ? step.commandId : step.label);
                continue;
            }
            if (cmd->run) {
                start();
                cmd->run(ctx);
                ++executed;
            }
            continue;
        }
        if (QAction *a = ActionManager::instance()->action(step.commandId)) {
            if (a->isEnabled()) {
                start();
                a->trigger();
                ++executed;
            } else if (errors) {
                *errors << tr("Skipped \"%1\" (action is disabled).")
                               .arg(step.label.isEmpty() ? step.commandId : step.label);
            }
            continue;
        }
        if (errors)
            *errors << tr("Command \"%1\" was not found.").arg(step.commandId);
    }

    disconnect(resetConn);
    if (started && !replaced)
        ctx.doc->endMacro();
    if (auto *mw = qobject_cast<MainWindow *>(ctx.window))
        mw->updateAllMenuStates();

    m_playing = false;
    return executed;
}

} // namespace wp
