#pragma once

#include <QDateTime>
#include <QImage>
#include <QString>

namespace wp::agent {
// Local recordings are SQLite files in one folder. What the artist adds to one
// (its name) is kept beside it; the recording itself is never rewritten.
QString recordingsRoot(); // Empty when there is no place for them
QString recordingName(const QString &database);
bool setRecordingName(const QString &database, const QString &name);
// The recording and everything kept beside it.
bool removeRecording(const QString &database);

// What the list of recordings shows. Reading it takes a moment for a large
// recording: do it off the window's thread.
struct RecordingInfo {
    QString path;
    QString name; // Empty when it has none
    QDateTime made; // Local time
    qint64 drawingMs = 0; // Without the long breaks
    int steps = 0; // 0: cannot be read
    qint64 bytes = 0;
    QImage picture; // The last state, small
};
RecordingInfo recordingInfo(const QString &database);
}
