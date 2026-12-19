#include "agent/Journal.h"

#include "app/ActionManager.h"
#include "app/Preferences.h"
#include "canvas/CanvasView.h"
#include "core/BrushLibrary.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "tools/ToolManager.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QIODevice>
#include <QJsonDocument>
#include <QTimer>

namespace wp::agent {
namespace {
    QHash<Document *, Journal *> journals;
    QByteArray digest(const QByteArray &state)
    {
        return QCryptographicHash::hash(state, QCryptographicHash::Sha256);
    }

    // Common prefix/suffix keeps a new stroke small even when the project embeds PNGs.
    QByteArray patch(const QByteArray &before, const QByteArray &after)
    {
        if (before == after)
            return { };
        qsizetype first = 0, last = 0, limit = qMin(before.size(), after.size());
        while (first < limit && before[first] == after[first])
            ++first;
        while (last < limit - first
            && before[before.size() - 1 - last] == after[after.size() - 1 - last])
            ++last;
        QByteArray bytes;
        QDataStream stream(&bytes, QIODevice::WriteOnly);
        stream << quint32(first) << quint32(last);
        bytes.append(after.constData() + first, after.size() - first - last);
        return bytes;
    }

    QByteArray encode(const QVector<ToolEvent> &points)
    {
        QByteArray bytes;
        QDataStream s(&bytes, QIODevice::WriteOnly);
        s.setVersion(QDataStream::Qt_6_5);
        for (const auto &p : points)
            s << p.stagePos << p.viewPos << p.pressure << p.rawPressure << p.tiltX << p.tiltY
              << p.rotation << p.isTablet << p.isEraserTip << int(p.button) << int(p.buttons)
              << int(p.modifiers) << p.timestampMs;
        return bytes;
    }
}

QVector<ToolEvent> Journal::decode(const QByteArray &bytes)
{
    QDataStream s(bytes);
    s.setVersion(QDataStream::Qt_6_5);
    QVector<ToolEvent> out;
    while (!s.atEnd()) {
        ToolEvent p;
        int button = 0, buttons = 0, mods = 0;
        s >> p.stagePos >> p.viewPos >> p.pressure >> p.rawPressure >> p.tiltX >> p.tiltY
            >> p.rotation >> p.isTablet >> p.isEraserTip >> button >> buttons >> mods
            >> p.timestampMs;
        if (s.status() != QDataStream::Ok)
            return { };
        p.button = Qt::MouseButton(button);
        p.buttons = Qt::MouseButtons(buttons);
        p.modifiers = Qt::KeyboardModifiers(mods);
        out << p;
    }
    return out;
}

bool Replay::apply(const Step &s)
{
    if (s.number <= 0 || (!s.checkpoint && (s.number != m_number + 1 || !m_number)))
        return false;
    auto next = m_state;
    if (s.checkpoint)
        next = s.delta;
    else if (!s.delta.isEmpty()) {
        QDataStream stream(s.delta);
        quint32 first = 0, last = 0;
        stream >> first >> last;
        if (stream.status() != QDataStream::Ok || qint64(first) + last > next.size())
            return false;
        next = next.left(first) + s.delta.mid(8) + next.right(last);
    }
    if (next.isEmpty() || digest(next) != s.hash)
        return false;
    m_state = std::move(next);
    m_number = s.number;
    return true;
}

Journal *Journal::active(Document *doc)
{
    return journals.value(doc);
}
AgentScope::AgentScope(Document *d)
    : m_journal(Journal::active(d))
{
    if (m_journal) {
        m_previous = m_journal->ai;
        m_journal->ai = true;
    }
}
AgentScope::~AgentScope()
{
    if (m_journal)
        m_journal->ai = m_previous;
}

Journal::Journal(AppContext c, Sink sink)
    : m_doc(c.doc)
    , m_sink(std::move(sink))
{
    auto *d = c.doc;
    if (!d || !m_sink || active(d))
        return;
    m_clock.start();
    m_good = true;
    journals.insert(d, this);
    connect(d, &QObject::destroyed, this, [this, d] {
        journals.remove(d);
        m_good = false;
    });
    connect(d, &Document::documentReset, this, [this] { m_good = false; });
    checkpoint("start");
    connect(d->undoStack(), &QUndoStack::indexChanged, this, [this](int index) {
        if (!m_inTool)
            append("edit " + QString::number(index), true);
    });
    connect(d, &Document::currentFrameChanged, this,
        [this](int f) { note("fr " + QString::number(f + 1)); });
    connect(d, &Document::currentLayerChanged, this,
        [this](Uid l) { note("ly " + QString::number(l)); });
    connect(d, &Document::currentColorChanged, this,
        [this](ColorId i) { note("cur " + QString::number(i)); });
    connect(d, &Document::currentArtLayerChanged, this,
        [this](ArtLayer a) { note("art " + QString::number(int(a))); });
    connect(d, &Document::onionSkinChanged, this, [this, d] {
        auto o = d->onionSkin();
        note(
            QString("onion %1 %2 %3 %4").arg(o.enabled).arg(o.previous).arg(o.next).arg(o.opacity));
    });
    connect(d, &Document::viewOptionsChanged, this, [this, d] {
        auto v = d->viewOptions();
        note(QString("view grid %1 guides %2 light %3")
                .arg(v.showGrid)
                .arg(v.showGuides)
                .arg(v.lightTable));
    });
    if (c.canvas)
        connect(c.canvas, &CanvasView::viewChanged, this, [this, v = c.canvas] {
            if (m_clock.elapsed() - m_view < 50)
                return;
            m_view = m_clock.elapsed();
            auto xf = v->stageToView();
            note(QString("view %1 %2 %3 %4 %5")
                    .arg(xf.dx())
                    .arg(xf.dy())
                    .arg(v->zoom())
                    .arg(v->rotation())
                    .arg(v->isMirrored()));
        });
    if (c.tools)
        connect(c.tools, &ToolManager::currentToolChanged, this, [this](Tool *t) {
            if (t)
                note("tool " + t->id());
        });
    for (const auto &info : ActionManager::instance()->all())
        if (info.action)
            connect(info.action, &QAction::triggered, this,
                [this, id = info.id] { note("run " + id); });
    connect(BrushLibrary::instance(), &BrushLibrary::currentPresetChanged, this,
        [this](QString, QString id) { note("br " + id); });
    connect(BrushLibrary::instance(), &BrushLibrary::presetChanged, this, [this](QString id) {
        if (!m_good || m_paused)
            return;
        if (auto *b = BrushLibrary::instance()->preset(id)) {
            auto o = b->toJson();
            for (auto k : o.keys())
                if (!o.value(k).isDouble() && !o.value(k).isBool())
                    o.remove(k);
            note("brush " + QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)));
        }
    });
    auto *prefs = Preferences::instance();
    connect(prefs, &Preferences::changed, this, [this, prefs](QString key) {
        const auto v = prefs->value(key);
        if (key == "pen/pressureCurve")
            note("set pref.pen/pressureCurve "
                + QString::fromUtf8(
                    QJsonDocument(prefs->pressureCurve().toJson()).toJson(QJsonDocument::Compact)));
        else if (key == "appearance/theme" || key == "onion/previous" || key == "onion/next")
            note("set pref." + key + " " + v.toString());
        else if ((key.startsWith("pen/") || key.startsWith("drawing/") || key.startsWith("view/")
                     || key.startsWith("appearance/") || key.startsWith("editing/")
                     || key.startsWith("scene/"))
            && (v.typeId() == QMetaType::Double || v.typeId() == QMetaType::Int
                || v.typeId() == QMetaType::Bool))
            note("set pref." + key + " "
                + (v.typeId() == QMetaType::Bool ? QString::number(v.toBool()) : v.toString()));
    });
}

Journal::~Journal()
{
    if (active(m_doc) == this)
        journals.remove(m_doc);
}

void Journal::pause(bool on)
{
    if (on == m_paused)
        return;
    m_points.clear();
    m_paused = on;
    if (!on)
        checkpoint("resume");
}
void Journal::note(QString action)
{
    append(action);
}
void Journal::checkpoint(QString action)
{
    append(action, true, true);
}

void Journal::append(QString action, bool changed, bool full, QByteArray pen)
{
    if (!m_good || m_paused || !m_doc)
        return;
    const auto now = m_clock.elapsed();
    full |= now - m_full >= 600000;
    Step step;
    step.number = ++m_count;
    step.frame = m_doc->currentFrame();
    step.undo = m_doc->undoStack()->index();
    step.ms = now - m_last;
    step.ai = ai;
    step.action = action;
    step.checkpoint = full;
    step.pen = std::move(pen);
    m_last = now;
    if (changed || full) {
        auto bytes
            = QJsonDocument(io::replayCheckpoint(m_doc->scene())).toJson(QJsonDocument::Compact);
        if (full) {
            step.delta = bytes;
            m_full = now;
        } else
            step.delta = patch(m_state, bytes);
        m_state = std::move(bytes);
        m_hash = digest(m_state);
    }
    step.hash = m_hash;
    m_good = m_sink(step);
}

void Journal::dispatch(Tool *tool, void (Tool::*method)(const ToolEvent &), const ToolEvent &e)
{
    QPointer<Journal> j = active(tool->document());
    if (!j || !j->m_good || j->m_paused) {
        (tool->*method)(e);
        return;
    }
    if (method == &Tool::press || method == &Tool::doubleClick)
        j->m_points.clear();
    j->m_points.append(e);
    auto id = tool->id();
    j->m_inTool = true;
    (tool->*method)(e);
    if (!j)
        return;
    j->m_inTool = false;
    if (method == &Tool::release || method == &Tool::doubleClick) {
        auto points = std::exchange(j->m_points, { });
        if (points.isEmpty())
            return;
        const auto curve = Preferences::instance()->pressureCurve().toJson();
        j->append(QString("S#%1 %2 seed=12345 curve=").arg(j->m_count + 1).arg(id)
                + QString::fromUtf8(QJsonDocument(curve).toJson(QJsonDocument::Compact)),
            true, false, encode(points));
    }
}
} // namespace wp::agent
