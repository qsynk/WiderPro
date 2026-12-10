#pragma once

// OpenToonz scene (.tnz) import: scene properties, xsheet columns with their
// cells, and levels. Raster levels saved as image files (png/tif/... sequences)
// are loaded as bitmap drawings; vector (PLI) and Toonz raster (TLV) levels
// cannot be read, so empty placeholder drawings with the right names are made.

#include <QMap>
#include <QString>
#include <QStringList>
#include <QVector>

namespace wp {
class Document;
}

namespace wp::io {

struct OtzLevel {
    QString id;
    QString name;
    QString path; // As stored, e.g. "+drawings/A.pli" or "+inputs/bg..png"
    QString type; // "s" = scan (TLV) from the info tag, if present
};

// One run of cells: `count` frames starting at `row`, frame ids start at `fid` and advance by `inc`.
struct OtzCellRun {
    int row = 0;
    int count = 1;
    QString levelId;
    QString fid; // "12", "3a"
    int inc = 1;
};

struct OtzColumn {
    QString kind = QStringLiteral("level"); // "level", "sound", "fx", ...
    QVector<OtzCellRun> runs;
};

struct OtzScene {
    int width = 1920;
    int height = 1080;
    double fps = 24.0;
    int frameCount = 0;
    QMap<QString, OtzLevel> levels;
    QVector<OtzColumn> columns; // Left to right (the leftmost column is the bottom layer)
    QStringList warnings;
};

bool parseTnz(const QByteArray &xml, OtzScene *out, QString *error = nullptr);

struct OtzImportReport {
    int layers = 0; // Drawing layers created
    int drawings = 0; // Drawings created
    int loaded = 0; // Drawings loaded from image files
    QStringList placeholders; // "A (+drawings/A.pli): 1, 2, 3" - unreadable levels
    QStringList warnings;
};

// Resolves a level path (+drawings/..., $scenefolder/..., relative or absolute) to a directory
// and file name pattern near the scene file. Returns the existing candidate files by frame number
// (key -1 for a single image shared by all frames). Exposed for tests.
QMap<int, QString> findLevelFiles(const QString &levelPath, const QString &sceneFile);

// Imports into `doc` as one undo step. The scene size, fps and length follow the
// OpenToonz scene.
bool importOpenToonzScene(Document *doc, const QString &tnzPath, OtzImportReport *report = nullptr,
    QString *error = nullptr);

} // namespace wp::io
