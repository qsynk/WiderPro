#pragma once

#include <QImage>
#include <QSaveFile>

namespace wp::io {
bool animatedWebpAvailable();
bool writeStillWebp(QIODevice &file, const QImage &image);

// Full-canvas source frames. Preserve every exposure and replace transparent pixels.
class AnimatedImage {
public:
    AnimatedImage(QSaveFile &file, bool webp, QSize size, double fps, int count, bool loop);
    bool add(const QImage &frame);
    bool finish();

private:
    bool pngFrame(const QImage &frame);
    bool webpFrame(const QImage &frame);
    bool chunk(const QByteArray &tag, const QByteArray &data);
    bool put(const QByteArray &bytes);

    QSaveFile &m_file;
    bool m_webp;
    QSize m_size;
    double m_fps;
    int m_count;
    bool m_loop;
    int m_index = 0;
    quint32 m_sequence = 0;
};
}
