#include "agent/replay/Steps.h"

#include "app/CommandRegistry.h"

#include <QCoreApplication>

#include <algorithm>

namespace wp::agent {

Playtime::Playtime(const QVector<StepInfo> &steps, bool skipWaiting)
{
    m_end.reserve(steps.size());
    qint64 at = 0;
    for (const StepInfo &step : steps) {
        // A pen sample arrives about every 8 ms.
        const qint64 drawing = step.penSamples * 8;
        qint64 lasts = 0;
        if (skipWaiting) {
            if (step.penSamples)
                lasts = std::clamp<qint64>(drawing, 60, 2000);
            else if (step.changes)
                lasts = 150;
        } else {
            lasts = std::clamp<qint64>(step.ms, 0, drawing + 5000);
        }
        at += lasts;
        m_end.append(at);
    }
}

int Playtime::stepAt(double ms) const
{
    if (m_end.isEmpty())
        return 0;
    const auto it = std::upper_bound(m_end.cbegin(), m_end.cend(), qint64(ms));
    return int(std::min<qsizetype>(it - m_end.cbegin() + 1, m_end.size()));
}

qint64 Playtime::endOf(int number) const
{
    return m_end.value(std::clamp<qsizetype>(number - 1, 0, std::max<qsizetype>(0, m_end.size() - 1)));
}

double Playtime::speedFor(double seconds) const
{
    return std::max(1.0, length() / 1000.0 / seconds);
}

namespace {
    QString said(const char *text)
    {
        return QCoreApplication::translate("wp::Replay", text);
    }
    QString commandName(const QString &id)
    {
        for (const auto &command : CommandRegistry::commands())
            if (command.id == id) {
                QString name = QCoreApplication::translate("wp::Commands", command.text);
                return name.remove('&').remove("...").remove(QChar(0x2026));
            }
        return {};
    }
}

QString describeStep(const QString &action, bool byAssistant)
{
    const QString word = action.section(' ', 0, 0);
    const QString rest = action.section(' ', 1);
    QString what;
    if (action.startsWith("S#")) {
        const QString tool = rest.section(' ', 0, 0);
        what = tool == "eraser" ? said("Erased")
            : tool == "pencil"  ? said("Pencil stroke")
            : tool == "brush"   ? said("Brush stroke")
            : tool == "fill"    ? said("Filled an area")
                                : said("Used a tool on the canvas");
    } else if (word == "note") {
        what = said("Note: %1").arg(rest.left(200));
    } else if (word == "start") {
        what = said("Recording started");
    } else if (word == "resume") {
        what = said("Recording resumed");
    } else if (word == "end") {
        what = said("Recording stopped");
    } else if (word == "edit" || word == "mark") {
        what = said("Changed the drawing");
    } else if (word == "wpl") {
        what = said("A request of the assistant was done");
    } else if (word == "tool") {
        const QString name = commandName("tool." + rest);
        what = said("Chose the %1 tool").arg(name.isEmpty() ? rest.left(30) : name.toLower());
    } else if (word == "run") {
        const QString name = commandName(rest);
        what = name.isEmpty() ? said("Used a command") : name;
    } else if (word == "fr") {
        what = said("Went to frame %1").arg(rest.left(10));
    } else if (word == "ly") {
        what = said("Chose another layer");
    } else if (word == "cur") {
        what = said("Chose another colour");
    } else if (word == "art") {
        what = said("Chose another art layer");
    } else if (word == "br" || word == "brush") {
        what = said("Changed the brush");
    } else if (word == "view" || word == "onion") {
        what = said("Changed the view");
    } else if (word == "set") {
        what = said("Changed a setting");
    } else {
        what = said("Did something else");
    }
    return byAssistant && word != "wpl" ? said("Assistant: %1").arg(what) : what;
}

} // namespace wp::agent
