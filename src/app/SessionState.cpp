#include "app/SessionState.h"

#include "app/Preferences.h"
#include "core/Document.h"
#include "core/Scene.h"

#include <QApplication>
#include <QEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace wp {

namespace {
    const char *const kKey = "interface/resume";
    constexpr int kKept = 50;

    QJsonArray kept()
    {
        return QJsonDocument::fromJson(
            Preferences::instance()->value(QString::fromLatin1(kKey), QString()).toString().toUtf8())
            .array();
    }
}

ResumeState::ResumeState(Document *doc, QObject *parent)
    : QObject(parent)
    , m_doc(doc)
{
    m_later.setSingleShot(true);
    m_later.setInterval(1500);
    connect(&m_later, &QTimer::timeout, this, &ResumeState::flush);
    // Before the new path is set: what is noted from here on is not this one's.
    connect(doc, &Document::projectAboutToBeReplaced, this, [this] {
        flush();
        m_path.clear();
        m_fresh = true;
    });
    // The last thing said about a new project. At once, so that whoever opened it
    // (a connected app as well) is told the frame it is at.
    connect(doc, &Document::pagesChanged, this, [this] {
        if (m_fresh)
            opened();
    });
    connect(doc, &Document::filePathChanged, this, [this](const QString &path) {
        if (!m_fresh)
            m_path = path, noted(); // Saved under a (new) name
    });
    connect(doc, &Document::currentFrameChanged, this, &ResumeState::noted);
    connect(doc, &Document::currentColorChanged, this, &ResumeState::noted);
    m_path = doc->filePath();
}

ResumeState::~ResumeState()
{
    flush();
}

void ResumeState::opened()
{
    m_fresh = false;
    const QString path = m_doc->filePath();
    for (const QJsonValue &v : kept()) {
        const QJsonObject o = v.toObject();
        if (!path.isEmpty() && o.value("path").toString() == path) {
            const int frame = o.value("frame").toInt();
            const ColorId colour = o.value("colour").toString().toULongLong();
            if (frame > 0 && frame < m_doc->scene().frameCount)
                m_doc->setCurrentFrame(frame);
            if (colour)
                m_doc->setCurrentColor(colour);
            break;
        }
    }
    m_path = path;
}

void ResumeState::noted()
{
    if (m_path.isEmpty() || m_fresh)
        return;
    m_frame = m_doc->currentFrame();
    m_colour = m_doc->currentColor();
    if (!m_later.isActive())
        m_later.start();
}

void ResumeState::flush()
{
    if (!m_later.isActive() && sender() != &m_later)
        return;
    m_later.stop();
    if (m_path.isEmpty())
        return;
    QJsonArray out { QJsonObject { { "path", m_path }, { "frame", m_frame },
        { "colour", QString::number(m_colour) } } };
    for (const QJsonValue &v : kept())
        if (out.size() < kKept && v.toObject().value("path").toString() != m_path)
            out.append(v);
    Preferences::instance()->setValue(QString::fromLatin1(kKey),
        QString::fromUtf8(QJsonDocument(out).toJson(QJsonDocument::Compact)));
}

WorkClock::WorkClock(Document *doc, QObject *parent)
    : QObject(parent)
    , m_doc(doc)
{
    m_timer.setInterval(kStep * 1000);
    connect(&m_timer, &QTimer::timeout, this, [this] {
        step(m_lastInput.isValid() && m_lastInput.elapsed() < 60000
            && QApplication::applicationState() == Qt::ApplicationActive);
    });
    m_timer.start();
    qApp->installEventFilter(this);
}

bool WorkClock::eventFilter(QObject *, QEvent *event)
{
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseMove:
    case QEvent::KeyPress:
    case QEvent::Wheel:
    case QEvent::TabletPress:
    case QEvent::TabletMove:
    case QEvent::TouchBegin:
        m_lastInput.start();
        break;
    default:
        break;
    }
    return false;
}

void WorkClock::step(bool worked)
{
    // Looking after the time is no change to the project: it goes along with
    // the next save.
    if (worked)
        m_doc->scene().cut.workSeconds += kStep;
}

QString WorkClock::text(qint64 seconds)
{
    const qint64 minutes = seconds / 60;
    return minutes < 60 ? QStringLiteral("%1m").arg(minutes)
                        : QStringLiteral("%1h %2m").arg(minutes / 60).arg(minutes % 60, 2, 10, QLatin1Char('0'));
}

qint64 workedSeconds(const Document &doc)
{
    qint64 all = doc.scene().cut.workSeconds;
    for (const auto &other : doc.scene().otherTimelines)
        all += other.second->cut.workSeconds;
    return all;
}

} // namespace wp
