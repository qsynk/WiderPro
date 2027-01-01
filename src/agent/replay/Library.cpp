#include "agent/replay/Library.h"

#include "agent/Store.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimeZone>

namespace wp::agent {
namespace {
    QString beside(const QString &database, const char *suffix)
    {
        const QFileInfo info(database);
        return info.absolutePath() + "/" + info.completeBaseName() + suffix;
    }
}

QString recordingsRoot()
{
    const auto path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return path.isEmpty() ? QString() : path + "/training-v1";
}

QString recordingName(const QString &database)
{
    QFile file(beside(database, ".json"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.read(65536)).object().value("name").toString();
}

bool setRecordingName(const QString &database, const QString &name)
{
    QSaveFile file(beside(database, ".json"));
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    file.write(QJsonDocument(QJsonObject { { "name", name.left(200) } }).toJson());
    return file.commit();
}

RecordingInfo recordingInfo(const QString &database)
{
    RecordingInfo info;
    info.path = database;
    info.name = recordingName(database);
    info.made = QFileInfo(database).lastModified();
    info.bytes = QFileInfo(database).size() + QFileInfo(database + "-wal").size();
    Store store(database, false);
    info.steps = store.count();
    if (!info.steps)
        return info;
    auto made = QDateTime::fromString(store.created(), "yyyy-MM-dd HH:mm:ss");
    if (made.isValid()) {
        made.setTimeZone(QTimeZone::UTC);
        info.made = made.toLocalTime();
    }
    info.drawingMs = store.drawingTime();
    const auto picture = QImage::fromData(store.lastPicture(info.steps));
    if (!picture.isNull())
        info.picture = picture.scaled(192, 192, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return info;
}

bool removeRecording(const QString &database)
{
    bool ok = true;
    const QString files[] = { database, database + "-wal", database + "-shm", database + "-journal",
        beside(database, ".json"), beside(database, ".png") };
    for (const auto &path : files)
        if (QFileInfo::exists(path) || QFileInfo(path).isSymLink())
            ok = QFile::remove(path) && ok;
    return ok;
}
}
