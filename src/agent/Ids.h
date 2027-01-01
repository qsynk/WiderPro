#pragma once

#include "core/Types.h"

#include <QString>
#include <QVector>

namespace wp {
class Document;
}

// Short numbers for layers and objects. The real ones have twenty digits,
// which a client would pay for in every message. A number belongs to its object
// until another project is opened, for all connections.
namespace wp::agent::ids {

QString of(const Document &doc, Uid uid);
QString layer(const Document &doc, Uid uid); // "L3"
QString ranges(const Document &doc, const QVector<Uid> &uids); // "4-9,12"
// From "3", "L3" or a complete one. 0: there was none like this.
Uid find(const Document &doc, const QString &text);

} // namespace wp::agent::ids
