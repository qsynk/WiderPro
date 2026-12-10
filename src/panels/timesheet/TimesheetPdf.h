#pragma once

#include <QString>

namespace wp {

class Scene;

// Prints the timesheet as A4 portrait pages that look like a paper timesheet (cut information
// header, frame / dialogue / cel / camera / memo columns). Each page holds half a sheet
// (Timesheet::framesPerSheet / 2 frames); scenes with many layers continue on further pages.
bool exportTimesheetPdf(const Scene &scene, const QString &path, QString *error = nullptr);

// Number of pages exportTimesheetPdf() writes.
int timesheetPdfPageCount(const Scene &scene);

} // namespace wp
