#pragma once

// Studio spec checker: validates a cut against a studio preset before hand-off (export or
// review package). Presets are JSON files in an editable folder; two ship with the app.

#include "core/Scene.h"

#include <QImage>
#include <QJsonObject>
#include <QPoint>
#include <QString>
#include <QStringList>
#include <QVector>

namespace wp::io {

enum class SpecSeverity { Error, Warning };

struct SpecViolation {
    QString rule; // Stable id: "canvas", "fps", "frames", "layerName", "emptyCel", "hiddenLayer",
                  // "draftLayer", "palette", "lineGap", "cutField"
    SpecSeverity severity = SpecSeverity::Error;
    QString message;
    Uid layer = 0; // 0 = the scene as a whole
    int frame = -1; // 0-based frame to go to, -1 = none
    QString drawing;
};

struct SpecPreset {
    QString name;
    QString description;
    int width = 0; // 0 = any (this and the rules below that are 0 / empty / false are off)
    int height = 0;
    double fps = 0;
    int minFrames = 0;
    int maxFrames = 0;
    QString layerNamePattern; // Regular expression every (non-draft) drawing layer name must match
    bool noEmptyCels = false; // Exposed cells point at real, non-empty drawings; no blank holes
    bool noHiddenLayers = false; // Hidden layers that are not flagged draft or reference
    bool noDraftLayers = false; // Draft layers still in the file
    bool paletteOnly = false; // Paint layers use palette colours only
    int maxGapPx = 0; // Line art: gaps wider than this between a line end and other lines
    QStringList requiredCutFields; // title, episode, part, scene, cut, artist, memo

    QJsonObject toJson() const;
    // Null name = invalid (message in *error). Unknown keys are ignored.
    static SpecPreset fromJson(const QJsonObject &obj, QString *error = nullptr);
    static const QStringList &cutFieldKeys();
};

QVector<SpecPreset> builtinSpecPresets();
QString specPresetDirectory(); // <app data>/specs
QString specPresetFileName(const SpecPreset &preset); // "tv-1920x1080-24fps.json"
bool saveSpecPreset(const SpecPreset &preset, const QString &dir, QString *error = nullptr);
// Loads every *.json of `dir` (empty = specPresetDirectory()). When the folder holds none, the
// built-in presets are written there first so users can edit them.
QVector<SpecPreset> loadSpecPresets(const QString &dir = {});

QVector<SpecViolation> checkSpec(const Scene &scene, const SpecPreset &preset);

struct LineGap {
    QPoint end; // The open end of a line (mask pixel)
    QPoint other; // The nearest other line
    double width = 0; // Approximate gap in pixels
};
// Open line ends in `mask` (Alpha8, >= 128 is line) that stop `maxGap` to about 3 x `maxGap`
// pixels short of another line: leaks a paint bucket would flood through. Heuristic and
// approximate (about +-2 px); gaps at or below `maxGap` are fine (the fill closes them).
QVector<LineGap> findLineGaps(const QImage &mask, int maxGap);

} // namespace wp::io
