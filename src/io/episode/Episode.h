#pragma once

// Episode and cut manager (roadmap G185).
//
// An episode (.wpep, UTF-8 JSON) lists the project files of its cuts in order
// with a cut number, a status and notes. Single-cut .wpro files are not
// changed. Everything here is plain data and file IO, so it can run on a
// worker thread (it never touches a live Document).

#include "io/export/ExportWriters.h"

#include <QImage>
#include <QString>
#include <QStringList>
#include <QVector>

#include <atomic>
#include <functional>

namespace wp::io {

inline constexpr const char *kEpisodeExtension = "wpep";
constexpr int kEpisodeFormatVersion = 1;
constexpr int kMaxEpisodeCuts = 5000;

struct EpisodeCut {
    QString file; // Project file; relative to the episode file's folder when saved
    QString cutNumber; // "001", "12A"...
    QString status; // Free text: "Layout", "Genga", "Douga", "Done"...
    QString notes;
};

struct Episode {
    QString title;
    QVector<EpisodeCut> cuts; // Order = order in the episode

    int indexOfFile(const QString &file) const;
    // A cut number nobody uses yet: one more than the highest number-only cut number (3 digits).
    QString nextCutNumber() const;
};

// Standard cut statuses offered by the manager (free text is allowed too).
QStringList episodeStatuses();

// Absolute path of a cut file given the folder of the episode file.
QString resolveCutPath(const QString &episodeDir, const QString &file);

QJsonObject episodeToJson(const Episode &ep, const QString &episodeDir);
// Hostile-input safe: at most kMaxEpisodeCuts cuts, bounded strings.
bool episodeFromJson(const QJsonObject &obj, Episode *out, QString *error = nullptr);
bool saveEpisode(const Episode &ep, const QString &path, QString *error = nullptr);
bool loadEpisode(const QString &path, Episode *out, QString *error = nullptr);

// What the manager shows for one cut (read from its project file).
struct EpisodeCutInfo {
    bool ok = false;
    QString error;
    QString name; // Scene name, may be empty
    int frames = 0;
    double fps = 24.0;
    int width = 0;
    int height = 0;
    QImage thumbnail; // First frame (if requested)
    double seconds() const { return fps > 0 ? frames / fps : 0.0; }
};
// Loads the project and measures it; renders frame 0 into `thumbSize` when it is valid.
EpisodeCutInfo inspectCut(const QString &path, const QSize &thumbSize = QSize());

// "1:05+12" style duration: minutes:seconds+frames.
QString formatDuration(int frames, double fps);

// Summary sheet: one row per cut (number, file name, status, frames, seconds,
// duration, notes) and a total row. `infos` runs parallel to `ep.cuts`.
QString summaryCsv(const Episode &ep, const QVector<EpisodeCutInfo> &infos);
QString summaryText(const Episode &ep, const QVector<EpisodeCutInfo> &infos);

// ---- Batch rendering ---------------------------------------------------------

struct EpisodeRenderSettings {
    enum class Mode {
        OneVideo, // Every cut in order into one video file (`output` is the file)
        PerCut, // Each cut to its own file or sequence in `output` (a folder)
    };
    Mode mode = Mode::OneVideo;
    // OneVideo: a video format. PerCut: any format of exportScene.
    ExportFormat format = ExportFormat::VideoMp4;
    double scale = 1.0;
    QString output;
    // Optional: frame count and fps of every cut (parallel to the episode's cuts,
    // e.g. from inspectCut). When complete and valid the render skips its own
    // measuring pass and loads each cut only once.
    QVector<EpisodeCutInfo> known;
};

struct EpisodeRenderResult {
    bool ok = false;
    bool cancelled = false;
    QString error;
    int cutsDone = 0;
    int framesWritten = 0;
    QStringList files; // Files written (PerCut: the base path of each cut)
};

// Called with (frames done, total frames of the episode); return false to cancel.
// Renders from the cut files on disk, so it can run on a worker thread.
EpisodeRenderResult renderEpisode(const Episode &ep, const QString &episodeDir,
    const EpisodeRenderSettings &settings, const ProgressFn &progress = {});

} // namespace wp::io
