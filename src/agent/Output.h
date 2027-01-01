#pragma once

#include "agent/Wpl.h"

#include <QJsonObject>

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
// Null with the reason in `error` for wrong arguments.
std::unique_ptr<Job> see(Document &doc, const QJsonObject &args, const QString &revision, QString *error);

// ---- Files (render, save, ref) ---------------------------------------------------------------
// They live in one folder, chosen by the user in the MCP settings. Nothing outside
// is read or written, and nothing that exists is replaced.
QString filesFolder(); // Empty: the user does not allow files
void setFilesFolder(const QString &path);
bool isFileOperation(const QString &verb);
std::unique_ptr<Job> files(const AppContext &ctx, const QString &line, const QString &revision, QString *error);

} // namespace wp::agent
