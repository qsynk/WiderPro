#pragma once
#include <QImage>
#include <QStringList>

#include <functional>
namespace wp::io {
struct VideoChoice {
    QString codec = "h264";
    bool hardware = false;
    static VideoChoice load();
};
struct Encoding {
    bool ok = false, cancelled = false;
    QString encoder, error;
    QStringList rejected;
};
using Stop = std::function<bool()>;
using NextFrame = std::function<QImage(int)>;
using Sent = std::function<bool(int)>;
Encoding encodeMp4(const QString &ffmpeg, const QString &path, QSize size, double fps, int count,
    const VideoChoice &choice, const NextFrame &image, const Sent &sent = { },
    const Stop &stop = { }, const QString &sound = {});
QString encoderDiagnostics(const QString &ffmpeg, const Stop &stop = { });
QString lastEncoding();
}
