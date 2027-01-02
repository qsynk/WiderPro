#pragma once

#include "core/Scene.h"

#include <QString>

#include <functional>
#include <memory>

namespace wp {

class Document;

namespace comic {

    // A comic as one file for readers: CBZ (pictures in a ZIP) or EPUB with
    // fixed pages.
    struct BookSettings {
        bool epub = false;
        bool rightToLeft = false; // Read from the right, as manga is
        bool jpeg = false;
        int quality = 92;
        double scale = 1.0;
        int sliceHeight = 1600; // A webtoon's strip is cut into pictures of this height
        QString title;
        QString path;
    };

    // `progress` returns false to stop. Returns what is wrong, or nothing;
    // `pictures` gets how many were written.
    QString writeBook(const Scene &scene, const BookSettings &settings, int *pictures = nullptr,
        const std::function<bool(int done, int total)> &progress = {});

    // Puts the pictures of a CBZ on pages after the current one (the current
    // one first, when it is empty), one undo step. Returns what is wrong.
    QString readBook(Document &doc, const QString &path, int *pages = nullptr,
        const std::function<bool(int done, int total)> &progress = {});

} // namespace comic
} // namespace wp
