#pragma once

#include "core/Timesheet.h"

#include <functional>

namespace wp {
class Scene;
namespace io {
    // A value snapshot of just the sheet data. Never retain live layer pointers
    // or copy art into the export worker.
    class TimesheetCsv {
    public:
        explicit TimesheetCsv(const Scene &scene);
        // Return false from progress to cancel before replacing the destination.
        bool write(const QString &path, QString *error,
            const std::function<bool(int, int)> &progress = { }) const;

    private:
        struct Column {
            QString name;
            QVector<QString> exposure;
            QMap<int, QString> notes;
            QMap<QString, QString> marks;
            QMap<QString, int> retakes;
        };
        QVector<Column> m_columns;
        Timesheet m_sheet;
        int m_frames;
        double m_fps;
    };
}
}
