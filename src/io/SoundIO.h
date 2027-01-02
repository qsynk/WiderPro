#pragma once

#include "core/SoundTrack.h"

#include <QJsonObject>
#include <QMap>

namespace wp::io::detail {

using Sources = QMap<QString, std::shared_ptr<const SoundSource>>;
QJsonObject soundToJson(const SoundTracks &tracks, Sources *files);
bool readSound(const QJsonObject &obj, SoundTracks &tracks, const Sources *files, QString *error);

} // namespace wp::io::detail
