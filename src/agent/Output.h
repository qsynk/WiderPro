#pragma once

#include "agent/Wpl.h"

#include <QImage>
#include <QJsonObject>

#include <atomic>
#include <functional>
#include <memory>

namespace wp::agent {

// Something that takes a while. The window goes on working in between.
class Job {
public:
    virtual ~Job() = default;
    // Works or waits for about `ms` (-1: to the end). True when finished.
    virtual bool step(int ms) = 0;
    virtual QJsonObject result() = 0;
    virtual void cancel(const QString &why) = 0;
    virtual bool editsScene() const { return false; } // The user has to wait with edits
    virtual QString progress() const { return {}; } // "120 of 500", when it can tell
};

QJsonObject textResult(const QString &text, bool error = false);

// ---- Pictures for looking (wp_see) ------------------------------------------------------
// The picture that was looked at last, for ref "last".
struct Looked {
    QString view; // Which part, layer and size it was
    QImage picture;
};
// Null with the reason in `error` for wrong arguments.
std::unique_ptr<Job> see(Document &doc, const QJsonObject &args, const QString &revision,
    const std::shared_ptr<Looked> &looked, QString *error);

// Runs `work` on another thread.
std::unique_ptr<Job> inBackground(std::function<QJsonObject(const std::atomic<bool> &stop)> work);

// ---- Files (render, save, ref, import) -------------------------------------------------------
// They live in one folder, chosen by the user in the MCP settings. Nothing outside
// is read or written, and nothing that exists is replaced.
QString filesFolder(); // Empty: the user does not allow files
void setFilesFolder(const QString &path);
// A path as a person writes it: quotes off, "~/" is the home folder.
QString userPath(QString text);
bool isFullPath(const QString &path);
// While a connection of this computer is served and the person allows it,
// pictures may be written at any place.
void setFreePaths(bool on);
bool isFileOperation(const QString &verb);
// A path in the folder that does not exist yet; empty: not possible.
QString freshPath(const QString &name, const QString &suffix);
// A file that is there, also in a folder inside; empty when there is none.
QString insideFolder(const QString &name);
std::unique_ptr<Job> files(const AppContext &ctx, const QString &line, const QString &revision, QString *error);

} // namespace wp::agent
