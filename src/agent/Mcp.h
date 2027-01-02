#pragma once

#include "agent/Output.h"
#include "agent/Wpl.h"
#include "panels/PanelRegistry.h"

#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QTimer>

#include <functional>
#include <memory>

namespace wp::agent {

struct Looked; // Output.h

// One client. Long work is done in slices, so the window stays usable.
class McpSession : public QObject {
public:
    explicit McpSession(AppContext context);
    ~McpSession() override;

    // One newline-delimited JSON-RPC message. `answer` is called once, now or
    // later; with nothing for a notification.
    using Answer = std::function<void(const QByteArray &)>;
    void receive(const QByteArray &request, Answer answer);
    // The same at once.
    QByteArray receive(const QByteArray &request);
    // One tool call without the protocol around it, at once.
    QJsonObject call(const QString &name, const QJsonObject &args);

    bool isBusy() const { return bool(m_job); }
    // The client went away: what of it still waits in line is dropped.
    void leave();
    // The client came through the public internet address: it stays inside the
    // files folder, whatever it sends.
    void setRemote(bool remote) { m_remote = remote; }

private:
    using Done = std::function<void(const QJsonObject &)>;
    // Answers through `done`. With `wait` it is called before this returns.
    void handle(const QByteArray &request, bool wait, Answer answer);
    void run(const QString &name, const QJsonObject &args, bool wait, Done done);
    void edit(const QJsonObject &args, bool wait, Done done);
    void start(std::unique_ptr<Job> job, bool wait, Done done);
    void work();
    void finishJob();
    bool eventFilter(QObject *watched, QEvent *event) override; // While a job edits
    QString revision() const;
    // What a call has to wait for, in the order of patience.
    enum class Wait { No, Script, Pen, Playing, CommandDialog, PersonDialog };
    Wait blocker() const;
    QString busyReason() const;
    void pump(); // Takes the calls that wait in line
    QJsonObject get(const QString &what);
    QJsonObject log(const QJsonObject &args) const;
    QString checkpoint(const QString &op, const QString &name, bool *error);
    Reply project(const QString &op, QStringList words); // new, open
    Reply tab(const QString &op, QString rest); // tab, close
    Reply bring(const QString &words); // Pages of another project

    AppContext m_ctx;
    bool m_initialized = false;
    bool m_remote = false;
    bool m_resumed = false; // Its turn has come
    bool mayUseAnyPlace() const;
    QStringList m_recent;
    int m_step = 0;
    Memory m_memory;
    std::shared_ptr<Looked> m_looked; // The last picture, for ref "last"
    class Project; // Shared by all connections to the document
    Project *m_project = nullptr;
    int m_seenProject = 0; // The last one this client has looked at
    std::unique_ptr<Job> m_job;
    Done m_done;
    QTimer m_timer;
};

// The versions of the protocol that are spoken, the newest first.
const QByteArrayList &protocolVersions();

// Clients that start the helper program connect under this name.
bool listen(const AppContext &ctx, const QString &endpoint);
void stopListening(const AppContext &ctx, const QString &endpoint);

} // namespace wp::agent
