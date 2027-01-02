#pragma once
#include "app/sound/SoundFiles.h"
#include "core/Scene.h"

#include <QStringList>
#include <QTemporaryDir>

#include <memory>

namespace wp::io {

// One temporary input survives every encoder retry. Qt reads the same range
// directly from the mixer, without a temporary WAV.
class MovieSound {
public:
    QString prepare(
        const Scene &scene, int first, int last, const std::function<bool()> &stop = { })
    {
        if (scene.sound.isEmpty())
            return { };
        m_dir = std::make_unique<QTemporaryDir>();
        if (!m_dir->isValid())
            return m_dir->errorString();
        m_path = m_dir->filePath("mix.wav");
        const auto at = soundSample(first, scene.fps);
        return writeSound(m_path, scene.sound, at, soundSample(last + 1, scene.fps) - at, stop);
    }
    QString path() const { return m_path; }
    static QStringList attach(QStringList args, const QString &path, const QString &codec)
    {
        if (!path.isEmpty()) {
            int i = int(args.indexOf("-")) + 1;
            args.insert(i++, "-i");
            args.insert(i++, path);
            args.insert(i++, "-c:a");
            args.insert(i, codec);
        }
        return args;
    }

private:
    std::unique_ptr<QTemporaryDir> m_dir;
    QString m_path;
};
} // namespace wp::io
