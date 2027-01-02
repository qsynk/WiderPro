#pragma once

#include "core/Types.h"

#include <QMap>
#include <QString>
#include <QVector>

namespace wp {

// One line of dialogue on the timesheet, spanning frames [start, end].
struct DialogueEntry {
    Uid uid = 0;
    int start = 0;
    int end = 0;
    QString speaker;
    QString text; // Written down the dialogue column, one character per frame or so
};

// Scene-wide columns of the exposure sheet (タイムシート) besides the cels.
struct Timesheet {
    QVector<DialogueEntry> dialogue; // Dialogue (セリフ) column
    QMap<int, QString> cameraNotes; // Camera work column: "PAN →", "T.U.", "T.B.", "Follow"...
    QMap<int, QString> memos; // Memo / instructions column
    int framesPerSheet = 144; // 6 seconds at 24 fps (one paper sheet)

    const DialogueEntry *dialogueAt(int frame) const;
};

// Production information of the cut (shot), shown on the layout paper
// template and on the burned-in slate of renders.
struct CutInfo {
    QString title; // Production title
    QString episode; // Episode number
    QString part; // A / B part
    QString scene; // S.
    QString cut; // C. (cut number, e.g. "068")
    QString artist; // Assigned animator
    QString memo;
    bool slateOnRenders = false; // Burn the slate into exported frames
    // The cut has its length: nothing makes it longer or shorter (set in Scene Settings).
    bool lengthLocked = false;
    // Time spent working on this timeline, in seconds (Information panel).
    qint64 workSeconds = 0;

    bool isEmpty() const
    {
        return title.isEmpty() && episode.isEmpty() && part.isEmpty() && scene.isEmpty()
            && cut.isEmpty() && artist.isEmpty() && memo.isEmpty();
    }
};

// Formats a frame count the Japanese way: seconds + frames, e.g. "3+12".
QString secondsPlusFrames(int frames, double fps);

} // namespace wp
