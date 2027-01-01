#pragma once

#include <QCryptographicHash>
#include <QDir>
#include <QString>

namespace wp::agent {

// The name of the local connection that every start of WiderPro listens on, and
// that the helper looks for. Another one for each user of the computer.
inline QString localName()
{
    return QStringLiteral("local-")
        + QString::fromLatin1(
            QCryptographicHash::hash(QDir::homePath().toUtf8(), QCryptographicHash::Sha256).toHex().left(12));
}

} // namespace wp::agent
