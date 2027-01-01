#include "agent/replay/Player.h"

#include "core/Scene.h"
#include "render/Renderer.h"

#include <QMutex>
#include <QPainter>
#include <QTimer>

#include <algorithm>
#include <map>

namespace wp::agent {
namespace {
    // Changes between two remembered states: seeking applies at most so many.
    constexpr int kEvery = 250;
    constexpr int kMostStates = 160;
}

// Lives in the player's thread.
class Player::Worker : public QObject {
public:
    Worker(Player *owner, QString path)
        : m_owner(owner)
        , m_path(std::move(path))
    {
    }

    // Called on the window's thread.
    void wish(int step, QSize size)
    {
        bool idle = false;
        {
            const QMutexLocker lock(&m_mutex);
            idle = !m_wanted;
            m_wanted = step;
            m_size = size;
        }
        if (idle)
            QMetaObject::invokeMethod(this, [this] { serve(); }, Qt::QueuedConnection);
    }

    void open()
    {
        m_store = std::make_unique<Store>(m_path, false);
        const int count = m_store->count();
        if (count) {
            const auto first = QImage::fromData(m_store->lastPicture(count));
            if (!first.isNull())
                emit m_owner->preview(first);
        }
        m_steps = m_store->index();
        m_replay.setSource([this](const QByteArray &id) { return m_store->picture(id); });
        emit m_owner->opened(m_steps);
        // Goes through the recording when there is nothing else to do, to
        // remember states along the way. Seeking is then quick everywhere.
        auto *timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, [this, timer] {
            if (!readAhead())
                timer->stop();
        });
        timer->start(0);
    }

private:
    bool readAhead()
    {
        {
            const QMutexLocker lock(&m_mutex);
            if (m_wanted)
                return true; // The window comes first
        }
        if (m_ahead >= m_steps.size())
            return false;
        if (!m_states.empty())
            m_ahead = std::max(m_ahead, m_states.rbegin()->first);
        // From the furthest state known, without losing where the window is.
        Replay replay = m_ahead && m_states.count(m_ahead) ? m_states.at(m_ahead) : Replay();
        replay.setSource([this](const QByteArray &id) { return m_store->picture(id); });
        int changes = 0;
        const int from = replay.number() + 1;
        int reached = int(m_steps.size());
        m_store->forEach(from, [&](const Step &step, const QString &, bool whole) {
            if (!step.delta.isEmpty() || step.checkpoint) {
                if (whole && replay.applyChange(step) && ++changes >= kEvery) {
                    reached = step.number;
                    return false;
                }
            }
            return true;
        });
        m_ahead = reached;
        if (replay.number())
            remember(replay);
        return m_ahead < m_steps.size();
    }

    void remember(const Replay &replay)
    {
        m_states.insert_or_assign(replay.number(), replay);
        if (int(m_states.size()) <= kMostStates)
            return;
        // Too much to keep: every other one goes.
        bool drop = false;
        for (auto it = m_states.begin(); it != m_states.end();) {
            it = drop ? m_states.erase(it) : std::next(it);
            drop = !drop;
        }
        m_every *= 2;
    }

    // Brings the state to `target`.
    void seek(int target)
    {
        // Where to go on from: where we are, a remembered state, or a full
        // copy in the recording, whichever is nearest before the target.
        int checkpoint = m_store->checkpoint(target);
        auto state = m_states.upper_bound(target);
        const int remembered = state == m_states.begin() ? 0 : std::prev(state)->first;
        const int here = m_at <= target ? m_at : 0;
        int from = here + 1;
        if (remembered > here && remembered >= checkpoint) {
            m_replay = std::prev(state)->second;
            from = remembered + 1;
        } else if (checkpoint > here) {
            from = checkpoint;
        } else if (!here) {
            from = 1;
        }
        int changes = 0;
        for (int n = from; n <= target; ++n) {
            const StepInfo &info = m_steps.at(n - 1);
            if (!info.changes && !info.checkpoint)
                continue;
            if (m_replay.applyChange(m_store->read(n)) && ++changes % m_every == 0)
                remember(m_replay);
        }
        m_at = target;
    }

    void serve()
    {
        int step;
        QSize size;
        {
            const QMutexLocker lock(&m_mutex);
            step = m_wanted;
            size = m_size;
            m_wanted = 0;
        }
        if (!step || m_steps.isEmpty())
            return;
        step = std::clamp(step, 1, int(m_steps.size()));
        seek(step);
        emit m_owner->shot(draw(step, size));
    }

    Shot draw(int number, QSize size)
    {
        const StepInfo &info = m_steps.at(number - 1);
        Shot shot;
        shot.step = number;
        const Step step = m_store->read(number);
        shot.action = step.action;
        shot.ai = info.ai;
        if (!m_replay.number() || size.isEmpty())
            return shot;
        auto scene = m_replay.scene(info.frame);
        if (!scene)
            return shot;
        const int frame = std::clamp(info.frame, 0, std::max(0, scene->frameCount - 1));
        const double scale = std::min({ 1.0, double(size.width()) / scene->width,
            double(size.height()) / scene->height });
        shot.picture = Renderer::renderFrame(*scene, frame, scale);
        if (shot.picture.isNull())
            return shot;
        const QTransform toPicture = scene->cameraToOutput(frame, scale);
        // Strokes of an assistant whose artwork arrives with a later step are
        // traced, so that it can be seen drawing.
        int pen = number;
        QPainter painter;
        for (int looked = 0; pen >= 1 && looked < 400; --pen, ++looked) {
            const StepInfo &before = m_steps.at(pen - 1);
            if (before.changes)
                break;
            if (!before.penSamples || !before.ai)
                continue;
            const auto points = Journal::decode(m_store->read(pen).pen);
            if (points.size() < 2)
                continue;
            if (!painter.isActive()) {
                painter.begin(&shot.picture);
                painter.setRenderHint(QPainter::Antialiasing);
                painter.setPen(QPen(QColor(90, 90, 90, 170), 1.5, Qt::SolidLine, Qt::RoundCap));
            }
            QPolygonF line;
            for (const auto &p : points)
                line << toPicture.map(p.stagePos);
            painter.drawPolyline(line);
        }
        if (painter.isActive())
            painter.end();
        for (int n = number, looked = 0; n >= 1 && looked < 2000; --n, ++looked) {
            if (!m_steps.at(n - 1).penSamples)
                continue;
            const auto points = Journal::decode(m_store->read(n).pen);
            if (!points.isEmpty()) {
                const QPointF at = toPicture.map(points.last().stagePos);
                shot.pen = { at.x() / shot.picture.width(), at.y() / shot.picture.height() };
                shot.hasPen = true;
            }
            break;
        }
        return shot;
    }

    Player *m_owner;
    QString m_path;
    std::unique_ptr<Store> m_store;
    QVector<StepInfo> m_steps;
    Replay m_replay;
    int m_at = 0; // The step m_replay is at
    int m_ahead = 0; // How far states are remembered
    int m_every = kEvery;
    std::map<int, Replay> m_states;
    QMutex m_mutex;
    int m_wanted = 0;
    QSize m_size;
};

Player::Player(const QString &database, QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<wp::agent::Shot>();
    qRegisterMetaType<QVector<wp::agent::StepInfo>>();
    m_worker = new Worker(this, database);
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    m_thread.setObjectName("wpReplay");
    m_thread.start();
}

void Player::open()
{
    QMetaObject::invokeMethod(m_worker, [w = m_worker] { w->open(); }, Qt::QueuedConnection);
}

Player::~Player()
{
    m_thread.quit();
    m_thread.wait();
}

void Player::show(int step, QSize size)
{
    m_worker->wish(step, size);
}

} // namespace wp::agent
