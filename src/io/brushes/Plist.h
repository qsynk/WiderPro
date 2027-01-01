#pragma once

// Property lists (binary "bplist00" and XML), and the object graphs that
// NSKeyedArchiver writes into them. The input is untrusted: sizes, counts,
// depth and the number of values made are all capped.
//
// A list becomes: bool, qlonglong, double, QString, QByteArray, QVariantList,
// QVariantMap, and PlistRef for a reference into an archive's object table.

#include <QByteArray>
#include <QMetaType>
#include <QString>
#include <QVariant>

namespace wp {

struct PlistRef {
    quint32 index = 0;
};

// An invalid value when the data is not a readable property list.
QVariant readPlist(const QByteArray &data, QString *error = nullptr);

// The root object of a keyed archive as plain maps and lists, with every
// reference followed. Plain (not archived) maps pass through unchanged.
QVariantMap readArchivedObject(const QByteArray &data, QString *error = nullptr);

} // namespace wp

Q_DECLARE_METATYPE(wp::PlistRef)
