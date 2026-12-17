#pragma once

// Review package: one command writes a folder (or a zip) holding the line test (MP4 or an image
// sequence), the timesheet PDF, the XDTS, notes (cut information, retake marks, correction
// notes) and a review.json with approve / retake per cut. A reviewer edits review.json and
// WiderPro reads it back to mark the retakes.

#include "core/Scene.h"
#include "io/export/ExportWriters.h"
#include "io/spec/SpecCheck.h"

#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

namespace wp {
class Document;
}

namespace wp::io {

constexpr int kReviewFormatVersion = 1;

enum class LineTestKind {
    Mp4, // Falls back to an image sequence when ffmpeg is missing
    ImageSequence,
    None,
};

struct ReviewOptions {
    QString path; // Folder, or a ".zip" file
    LineTestKind lineTest = LineTestKind::Mp4;
    double lineTestScale = 0.5;
    bool timesheetPdf = true;
    bool xdts = true;
    bool runSpecCheck = false;
    SpecPreset spec;
    bool abortOnSpecErrors = false;
};

struct ReviewResult {
    bool ok = false;
    bool cancelled = false;
    QString error;
    QStringList files; // Relative paths of what was written (a zip lists its entries)
    QVector<SpecViolation> violations;
    bool lineTestIsVideo = false;
};

bool writeReviewPackage(const Scene &scene, const ReviewOptions &options, const ProgressFn &progress,
    ReviewResult *result);

// ---- Reading review.json back -------------------------------------------------

struct ReviewRetake {
    QString layer; // Layer name (empty with `frame`)
    QString drawing;
    int frame = -1; // 0-based; the drawings exposed at this frame are marked
    QString note;
};

struct ReviewCut {
    QString id;
    QString name;
    QString status; // "pending", "approved" or "retake"
    QString comment;
    QVector<ReviewRetake> retakes;
};

struct ReviewFile {
    bool ok = false;
    QString error;
    QVector<ReviewCut> cuts;
};

// Accepts review.json itself, a package folder or a package zip.
ReviewFile loadReviewFile(const QString &path);
ReviewFile parseReview(const QByteArray &json);

struct ReviewApplyResult {
    int drawingsMarked = 0;
    bool memoChanged = false;
    QStringList unmatched; // Layers or drawings the review names that the scene does not have
    bool changed() const { return drawingsMarked > 0 || memoChanged; }
};
// Marks retakes of the cut that matches this scene (by cut number or scene name; a file with
// one cut applies to it) in one undo step; nothing is pushed when nothing changes.
ReviewApplyResult applyReview(Document *doc, const ReviewFile &review);

} // namespace wp::io
