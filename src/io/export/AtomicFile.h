#pragma once

// Writes a file so that a crash or cancel never leaves a partial one behind: the data goes
// to "<path>.part" first and is renamed over the target when `write` succeeded.

#include <QFile>
#include <QString>

#include <functional>

namespace wp::io {

inline QString partFileName(const QString &path)
{
    return path + QStringLiteral(".part");
}

inline bool writeFileAtomic(const QString &path, const std::function<bool(const QString &)> &write)
{
    const QString tmp = partFileName(path);
    QFile::remove(tmp);
    if (!write(tmp)) {
        QFile::remove(tmp);
        return false;
    }
    QFile::remove(path);
    if (!QFile::rename(tmp, path)) {
        QFile::remove(tmp);
        return false;
    }
    return true;
}

} // namespace wp::io
