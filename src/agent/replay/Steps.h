// What is known about every step of a recording without reading its contents,
// and how a recording becomes something to play: how long each step lasts.
#pragma once

#include "agent/Store.h"

#include <QString>
#include <QVector>

namespace wp::agent {

// Which step is shown at which time.
class Playtime {
public:
    // Without waiting: a step lasts about as long as its drawing took, and
    // looking around or thinking takes no time. Otherwise the recorded times,
    // with long breaks cut to five seconds.
    Playtime() = default;
    Playtime(const QVector<StepInfo> &steps, bool skipWaiting);
    qint64 length() const { return m_end.isEmpty() ? 0 : m_end.last(); } // ms
    // The step that is shown after `ms`: 1-based.
    int stepAt(double ms) const;
    // When step `number` is done.
    qint64 endOf(int number) const;
    // The speed at which all of it takes `seconds`, never below 1.
    double speedFor(double seconds) const;

private:
    QVector<qint64> m_end; // By step: when it is done
};

// A step in plain words: "Pencil stroke", "Chose the eraser". No ids or code.
QString describeStep(const QString &action, bool byAssistant);

} // namespace wp::agent
