#include "TimesheetCsv.h"

#include "core/Scene.h"

#include <QObject>
#include <QSaveFile>

#include <algorithm>
#include <cmath>

namespace wp::io {
TimesheetCsv::TimesheetCsv(const Scene &scene)
    : m_sheet(scene.timesheet)
    , m_frames(scene.frameCount)
    , m_fps(scene.fps)
{
    for (const auto *layer : scene.outputDrawingLayers()) {
        Column column;
        column.name = layer->name;
        column.exposure = layer->exposure;
        column.notes = layer->cellNotes;
        for (const auto &[name, drawing] : layer->drawings) {
            if (drawing.mark != DrawingMark::None)
                column.marks.insert(name, drawingMarkShortName(drawing.mark));
            if (drawing.retake)
                column.retakes.insert(name, std::max(1, drawing.retakeRound));
        }
        m_columns.append(std::move(column));
    }
}
bool TimesheetCsv::write(
    const QString &path, QString *error, const std::function<bool(int, int)> &progress) const
{
    auto fail = [&](const QString &message) {
        if (error)
            *error = message;
        return false;
    };
    if (error)
        error->clear();
    if (m_frames < 1 || !(m_fps > 0) || !std::isfinite(m_fps))
        return fail(QObject::tr("The timesheet needs a positive frame count and frame rate."));
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return fail(file.errorString());
    // Quote all fields, including empty cells. Preserve embedded CR/LF and
    // double embedded quotes. Binary mode avoids translating CRLF on Windows.
    auto writeRow = [&](const QStringList &fields) {
        QByteArray row;
        for (const auto &field : fields) {
            if (!row.isEmpty())
                row += ',';
            row += '"';
            row += field.toUtf8().replace("\"", "\"\"");
            row += '"';
        }
        row += "\r\n";
        return file.write(row) == row.size();
    };
    QStringList header { "Frame", "FPS", "Speaker", "Dialogue" };
    int index = 0;
    for (const auto &c : m_columns) {
        const auto prefix = QString::number(++index) + " " + c.name + " / ";
        header << prefix + "Cel" << prefix + "State" << prefix + "Mark" << prefix + "Retake"
               << prefix + "Note";
    }
    header << "Camera" << "Memo";
    if (!writeRow(header))
        return fail(file.errorString());
    const auto fps = QString::number(m_fps, 'g', 15);
    for (int f = 0; f < m_frames; ++f) {
        const auto *line = m_sheet.dialogueAt(f);
        QStringList fields { QString::number(f + 1), fps, line ? line->speaker : QString(),
            line ? line->text : QString() };
        for (const auto &c : m_columns) {
            const auto cel = c.exposure.value(f);
            const auto state = cel.isEmpty()
                ? "blank"
                : (f && c.exposure.value(f - 1) == cel ? "hold" : "start");
            const int round = c.retakes.value(cel);
            fields << cel << QString::fromLatin1(state) << c.marks.value(cel)
                   << (round ? QString::number(round) : QString()) << c.notes.value(f);
        }
        fields << m_sheet.cameraNotes.value(f) << m_sheet.memos.value(f);
        if (!writeRow(fields))
            return fail(file.errorString());
        if (progress && !progress(f + 1, m_frames))
            return false;
    }
    return file.commit() || fail(file.errorString());
}
}
