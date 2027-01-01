#pragma once

#include "core/Scene.h"

#include <QImage>
#include <QString>
#include <QStringList>
#include <QVector>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>

namespace wp::io {

// A webtoon's parts written out as the strip a reader sees: cut into pictures
// of one height, or as one long picture, or as a PDF. The parts lie below each
// other with their papers first and then all drawings in part order, as on the
// canvas, so that lines over an edge survive.

struct StripSettings {
    enum class Format { Png, Jpeg, Pdf };
    Format format = Format::Png;
    int sliceHeight = 1280; // Of the written pictures; 0: one long picture
    int quality = 90; // JPEG
    double scale = 1.0;
    bool quietCuts = true; // Cut where a row is of one colour, not through drawings
    int tolerance = 320; // How much shorter than asked a picture may get for that
    QString path; // "dir/name.png": pictures become "dir/name_001.png", ...
    int threads = 0; // 0: as many as are useful
};

struct StripResult {
    bool ok = false;
    bool cancelled = false;
    QString error;
    QStringList files;
    QVector<int> cuts; // Where each picture after the first begins
};

using StripProgress = std::function<void(int done, int total)>;

// Copies of these pages (all of them when `which` is empty) for use on other
// threads. They share the artwork, so this takes no time.
QVector<std::shared_ptr<Scene>> snapshotPages(const Scene &scene, const QVector<int> &which = {});

// The strip of some pages, drawn a band at a time.
class StripPicture {
public:
    StripPicture(QVector<std::shared_ptr<Scene>> pages, double scale);
    ~StripPicture();

    int width() const { return m_width; }
    int height() const { return m_height; }
    // Rows [top, top + height) into `target`, which is width() wide. Safe to
    // call from several threads at once.
    void draw(QImage &target, int top) const;
    QImage band(int top, int height) const;

private:
    struct Part {
        std::shared_ptr<Scene> scene;
        QRect paper; // In the strip
        QRect reach; // With what runs over its edges
        QTransform place; // From its stage to the strip
        bool banded = true; // Can be drawn a band at a time
    };
    QImage whole(const Part &part, int index) const;

    QVector<Part> m_parts;
    int m_width = 0, m_height = 0;
    // A part with effects has to be drawn in one piece; the last one is kept.
    mutable std::mutex m_mutex;
    mutable int m_keptIndex = -1;
    mutable QImage m_kept;
};

// Where the pictures begin: 0 first. Never further apart than `slice`.
QVector<int> stripCuts(const StripPicture &strip, int slice, bool quiet, int tolerance,
    const std::function<bool()> &stop = {});

// Writes the strip. Runs on the calling thread (draws on others).
StripResult exportStrip(const QVector<std::shared_ptr<Scene>> &pages, const StripSettings &settings,
    const std::atomic<bool> &cancel, const StripProgress &progress = {});

// The tallest picture the formats can hold here.
bool canBeOnePicture(int width, int height);

} // namespace wp::io
