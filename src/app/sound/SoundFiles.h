#pragma once
#include "core/SoundTrack.h"

#include <functional>

class QMainWindow;
namespace wp {
class Document;
bool isSoundFile(const QString &path);
void importSound(Document *doc, QMainWindow *window, const QString &path, int frame);
QString writeSound(const QString &path, const SoundTracks &tracks, qint64 first, qint64 count,
    const std::function<bool()> &cancelled = { });
} // namespace wp
