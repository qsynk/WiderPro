#pragma once

#include "core/Types.h"

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>

namespace wp {

class Document;

// Opening a project again goes back to the frame and colour it was left at
// (kept beside the preferences, for the last 50 projects).
class ResumeState : public QObject {
    Q_OBJECT

public:
    ResumeState(Document *doc, QObject *parent);
    ~ResumeState() override;

private:
    void opened();
    void noted();
    void flush();

    Document *m_doc;
    QTimer m_later;
    QString m_path; // The project being watched; empty while another comes in
    int m_frame = 0;
    ColorId m_colour = 0;
    bool m_fresh = false; // A project just came: its path says what to restore
};

// Counts the seconds somebody works on the project: while there was input in
// the last minute. The count is kept in the project (CutInfo::workSeconds).
class WorkClock : public QObject {
    Q_OBJECT

public:
    WorkClock(Document *doc, QObject *parent);

    static constexpr int kStep = 10; // Seconds
    // One step passed; `worked` says whether anything was done in it.
    void step(bool worked);
    // "1h 05m", "12m".
    static QString text(qint64 seconds);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    Document *m_doc;
    QTimer m_timer;
    QElapsedTimer m_lastInput;
};

// The time of every timeline of the project together.
qint64 workedSeconds(const Document &doc);

} // namespace wp
