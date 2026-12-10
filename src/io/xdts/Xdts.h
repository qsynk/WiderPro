#pragma once

#include <QByteArray>
#include <QString>

namespace wp {

class Document;
class Scene;

// eXchange Digital Timesheet (XDTS), the JSON timesheet format shared by CLIP STUDIO PAINT,
// OpenToonz and TVPaint. File = header line "exchangeDigitalTimeSheet Save Data" + JSON.
//
//   timeTables[0].fields[]: fieldId 0 = CELL tracks, 3 = DIALOG, 5 = CAMERAWORK
//   fields[].tracks[].frames[]: { frame, data: [ { id, values: [ "1" ] } ] }
//   A frame entry holds from its frame until the next entry; "SYMBOL_NULL_CELL" is an empty
//   cell, "SYMBOL_HYPHEN" continues the previous value.
namespace xdts {

constexpr int kFieldCell = 0;
constexpr int kFieldDialog = 3;
constexpr int kFieldCamera = 5;

QByteArray write(const Scene &scene);

struct ImportResult {
    bool ok = false;
    QString error;
    int layers = 0; // Cel tracks imported
    int frames = 0; // Duration of the timesheet
};
// Creates / updates drawing layers (matched by name), exposures, dialogue and camera notes in
// one undo step.
ImportResult read(Document *doc, const QByteArray &data);

bool exportFile(const Scene &scene, const QString &path, QString *error = nullptr);
ImportResult importFile(Document *doc, const QString &path);

} // namespace xdts
} // namespace wp
