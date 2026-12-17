#pragma once

// Maps Clip Studio Paint documents to WiderPro scenes.

#include "io/clip/ClipFile.h"

#include <QString>
#include <QStringList>

#include <memory>

namespace wp {
class Document;
class Scene;
} // namespace wp

namespace wp::io {

struct ClipImportOptions {
    bool resizeScene = true; // Make the scene as large as the canvas (otherwise fit inside it)
};

struct ClipImportReport {
    int layers = 0; // Drawing layers created (placeholders included)
    int groups = 0;
    int placeholders = 0;
    QStringList warnings;
};

// Imports into the document as one undo step.
bool importClipDocument(Document *doc, const clip::ClipDocument &clip, const ClipImportOptions &options,
    ClipImportReport *report = nullptr, QString *error = nullptr);
bool importClipFile(Document *doc, const QString &path, const ClipImportOptions &options,
    ClipImportReport *report = nullptr, QString *error = nullptr);

// A new scene (no default layer) holding the file's layers; null on failure.
std::unique_ptr<Scene> sceneFromClipFile(const QString &path, ClipImportReport *report = nullptr,
    QString *error = nullptr);
std::unique_ptr<Scene> sceneFromClipDocument(const clip::ClipDocument &clip, const QString &path,
    ClipImportReport *report = nullptr, QString *error = nullptr);

} // namespace wp::io
