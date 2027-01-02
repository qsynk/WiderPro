#include "render/PixelKeeper.h"

#include "core/Document.h"
#include "core/PixelHolder.h"
#include "core/ProjectSession.h"
#include "core/Scene.h"
#include "render/MachineMemory.h"

#include <QAbstractEventDispatcher>
#include <QApplication>
#include <QEvent>
#include <QThread>
#include <QUndoStack>
#include <QtConcurrent/QtConcurrentMap>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace wp {

namespace {

    constexpr int kRoundMs = 250;
    constexpr int kFar = 1 << 20; // On no frame
    constexpr int kNear = 4; // Frames round the playhead that stay unpacked
    constexpr quint32 kRecent = 8; // Rounds
    constexpr int kAhead = 8; // Frames unpacked before they are shown
    constexpr qint64 kSmall = 64 * 1024; // Not worth the trouble
    constexpr qint64 kBatch = 96 << 20; // Packed in one go

} // namespace

qint64 PixelKeeper::defaultLimit()
{
    bool set = false;
    const int mib = qEnvironmentVariableIntValue("WIDERPRO_PICTURE_MB", &set);
    if (set)
        return qint64(std::max(0, mib)) << 20;
    return std::clamp(machine::memoryBytes() / 64, qint64(128) << 20, qint64(1) << 30);
}

PixelKeeper::PixelKeeper(Document *doc, QObject *parent)
    : QObject(parent)
    , m_doc(doc)
    , m_limit(defaultLimit())
{
    m_timer.setInterval(kRoundMs);
    connect(&m_timer, &QTimer::timeout, this, [this] { m_due = true; });
    // Only when the program has nothing to do. Code that lets events through in
    // the middle of its work (a progress bar) may hold a picture; then the loop
    // never waits, and this is not called.
    if (auto *loop = QAbstractEventDispatcher::instance())
        connect(loop, &QAbstractEventDispatcher::aboutToBlock, this, [this] {
            if (std::exchange(m_due, false))
                round();
        });
    connect(doc, &Document::currentFrameChanged, this, [this] { frameShown(m_doc->currentFrame()); });
    connect(doc, &Document::documentReset, this, [this] {
        m_hopeless.clear();
        m_ahead.clear();
    });
    connect(&m_packing, &QFutureWatcherBase::finished, this, [this] {
        m_due = true; // Put in place by the next round
    });
    if (qApp)
        qApp->installEventFilter(this);
    m_timer.start();
}

PixelKeeper::~PixelKeeper()
{
    m_packing.waitForFinished();
    m_preparing.waitForFinished();
}

bool PixelKeeper::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::TabletPress:
        m_penDown = true;
        m_lastInput.start();
        break;
    case QEvent::TabletRelease:
        m_penDown = false;
        m_lastInput.start();
        break;
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::KeyPress:
    case QEvent::Wheel:
    case QEvent::TouchBegin:
        m_lastInput.start();
        break;
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

bool PixelKeeper::busy() const
{
    // A dialog or a loop of its own may have been started by code that still
    // holds a picture: wait until it is gone.
    return m_penDown || QGuiApplication::mouseButtons() != Qt::NoButton
        || QApplication::activeModalWidget() || QThread::currentThread()->loopLevel() > 1
        || (m_lastInput.isValid() && m_lastInput.elapsed() < 400);
}

void PixelKeeper::forEachPixels(const std::function<void(Pixels &, int)> &visit) const
{
    const int frame = m_doc->currentFrame();
    const auto scene = [&](auto &&self, Scene &s, bool shown) -> void {
        const int frames = std::max(1, s.frameCount);
        s.forEachLayer([&](Layer *l) {
            QHash<QString, int> nearest;
            if (shown && l->isEffectivelyVisible())
                for (int f = 0; f < l->exposure.size(); ++f) {
                    const QString &name = l->exposure.at(f);
                    if (name.isEmpty())
                        continue;
                    // Behind the playhead counts four times: it is wanted later.
                    const int along = ((f - frame) * m_direction % frames + frames) % frames;
                    const int distance = std::min(along, (frames - along) * 4);
                    const auto it = nearest.find(name);
                    if (it == nearest.end())
                        nearest.insert(name, distance);
                    else
                        *it = std::min(*it, distance);
                }
            for (auto &[name, drawing] : l->drawings) {
                const int distance = nearest.value(name, kFar);
                for (ArtContent &art : drawing.art)
                    visit(art.bitmap.pixels, distance);
                for (auto &[uid, art] : drawing.subArt)
                    visit(art.bitmap.pixels, distance);
            }
            if (l->mask)
                visit(l->mask->art.bitmap.pixels, shown && l->isEffectivelyVisible() ? 0 : kFar);
        });
        for (auto &[name, other] : s.otherTimelines)
            if (other)
                self(self, *other, false);
    };
    const auto command = [&](auto &&self, const QUndoCommand *c) -> void {
        // The stack hands out const commands; they are ours to keep small.
        if (auto *holder = dynamic_cast<PixelHolder *>(const_cast<QUndoCommand *>(c)))
            holder->visitPixels([&](Pixels &p) { visit(p, kFar); });
        for (int i = 0; i < c->childCount(); ++i)
            self(self, c->child(i));
    };
    const auto history = [&](const QUndoStack *stack) {
        for (int i = 0; i < stack->count(); ++i)
            command(command, stack->command(i));
    };

    scene(scene, m_doc->scene(), true);
    history(m_doc->undoStack());
    if (!m_others)
        return;
    const QVector<ProjectSession *> others = m_others();
    for (ProjectSession *other : others) {
        if (other->scene)
            scene(scene, *other->scene, false);
        if (other->undo)
            history(other->undo.get());
    }
}

// Every unpacked picture, by what it shares.
QHash<qint64, PixelKeeper::Group> PixelKeeper::gather() const
{
    QHash<qint64, Group> groups;
    forEachPixels([&](Pixels &p, int distance) {
        if (p.isPacked() || p.isNull())
            return;
        const QImage held = p.held();
        Group &g = groups[held.cacheKey()];
        if (g.holders.isEmpty()) {
            g.bytes = held.sizeInBytes();
            g.distance = distance;
        }
        g.distance = std::min(g.distance, distance);
        g.used = std::max(g.used, p.lastUsed());
        g.holders.append(&p);
    });
    return groups;
}

qint64 PixelKeeper::unpackedBytes() const
{
    qint64 bytes = 0;
    for (const Group &g : gather())
        bytes += g.bytes;
    return bytes;
}

QVector<PixelKeeper::Job> PixelKeeper::trim()
{
    // Unpacked for a copy that was made elsewhere: not kept for the next.
    forEachPixels([&](Pixels &p, int) {
        if (p.isPacked() && !m_ahead.contains(p.packed().get()))
            p.packed()->letGo();
    });
    const QHash<qint64, Group> groups = gather();
    qint64 total = 0;
    QVector<const Group *> far;
    for (const Group &g : groups) {
        total += g.bytes;
        if (g.distance > kNear && g.bytes >= kSmall)
            far.append(&g);
    }
    const qint64 limit = machine::isLow() ? m_limit / 2 : m_limit;
    if (total <= limit)
        return {};
    // Lately looked at last, then the farthest first.
    const quint32 now = Pixels::now();
    std::sort(far.begin(), far.end(), [&](const Group *a, const Group *b) {
        const bool ra = now - a->used < kRecent, rb = now - b->used < kRecent;
        if (ra != rb)
            return rb;
        if (a->distance != b->distance)
            return a->distance > b->distance;
        return a->used < b->used;
    });
    QVector<Job> jobs;
    qint64 batch = 0;
    for (const Group *g : std::as_const(far)) {
        if (total <= limit || batch >= kBatch)
            break;
        Pixels *first = g->holders.first();
        // Unpacked before and unchanged: letting go costs nothing.
        const auto kept = std::find_if(g->holders.begin(), g->holders.end(),
            [](const Pixels *p) { return p->packed() != nullptr; });
        if (kept != g->holders.end()) {
            const PackedPtr packed = (*kept)->packed();
            bool all = true;
            for (Pixels *p : g->holders)
                all = (p->packed() ? p->release() : p->adopt(packed)) && all;
            if (all) {
                total -= g->bytes;
                continue;
            }
        }
        const auto hot = std::find_if(
            g->holders.begin(), g->holders.end(), [](const Pixels *p) { return !p->isPacked(); });
        if (hot == g->holders.end() || m_hopeless.contains(first->key()))
            continue;
        jobs.append({ (*hot)->held(), first->key(), {} });
        total -= g->bytes;
        batch += g->bytes;
    }
    return jobs;
}

void PixelKeeper::install(const QVector<Job> &jobs)
{
    QHash<qint64, PackedPtr> packed;
    for (const Job &job : jobs) {
        if (job.packed)
            packed.insert(job.packed->source(), job.packed);
        else
            m_hopeless.insert(job.key);
    }
    if (packed.isEmpty())
        return;
    forEachPixels([&](Pixels &p, int) {
        if (p.isPacked() || p.isNull())
            return;
        // A picture edited meanwhile has another cacheKey and stays.
        const auto it = packed.constFind(p.held().cacheKey());
        if (it != packed.constEnd())
            p.adopt(*it);
    });
}

void PixelKeeper::keepNow()
{
    m_packing.waitForFinished();
    m_preparing.waitForFinished();
    if (m_jobs) {
        install(*m_jobs);
        m_jobs.reset();
    }
    Pixels::tick();
    for (;;) {
        QVector<Job> jobs = trim();
        if (jobs.isEmpty())
            break;
        QtConcurrent::blockingMap(jobs, [](Job &job) { job.packed = Pixels::pack(job.image, job.key); });
        for (const Job &job : std::as_const(jobs))
            if (!job.packed)
                m_hopeless.insert(job.key);
        // The jobs hold the pictures: installing must see the same ones.
        install(jobs);
    }
}

void PixelKeeper::round()
{
    Pixels::tick();
    if (busy() || m_packing.isRunning())
        return;
    if (m_jobs) {
        install(*m_jobs);
        m_jobs.reset();
        return;
    }
    QVector<Job> jobs = trim();
    m_ahead.clear();
    if (jobs.isEmpty())
        return;
    m_jobs = std::make_shared<QVector<Job>>(std::move(jobs));
    m_packing.setFuture(QtConcurrent::run([work = m_jobs] {
        for (Job &job : *work) {
            job.packed = Pixels::pack(job.image, job.key);
            if (job.packed)
                job.image = QImage();
        }
    }));
}

void PixelKeeper::frameShown(int frame)
{
    if (frame != m_frame) {
        // A jump to the start while playing forwards is a step forwards.
        const int frames = std::max(1, m_doc->scene().frameCount);
        const int ahead = ((frame - m_frame) % frames + frames) % frames;
        m_direction = ahead <= frames / 2 ? 1 : -1;
        m_frame = frame;
        prepareAhead();
    }
}

void PixelKeeper::prepareAhead()
{
    if (m_preparing.isRunning())
        return;
    QVector<PackedPtr> wanted;
    const Scene &scene = m_doc->scene();
    const int frames = std::max(1, scene.frameCount);
    scene.forEachLayer([&](Layer *l) {
        if (!l->isDrawingLayer() || !l->isEffectivelyVisible())
            return;
        const Drawing *last = nullptr;
        for (int step = 0; step <= kAhead; ++step) {
            const Drawing *d
                = l->drawingAt(((m_frame + step * m_direction) % frames + frames) % frames);
            if (!d || d == last)
                continue;
            last = d;
            const auto add = [&](const ArtContent &a) {
                const Pixels &p = a.bitmap.pixels;
                if (p.isPacked())
                    wanted.append(p.packed());
            };
            for (const ArtContent &a : d->art)
                add(a);
            for (const auto &[uid, a] : d->subArt)
                add(a);
        }
    });
    if (wanted.isEmpty())
        return;
    m_ahead.clear();
    for (const PackedPtr &p : std::as_const(wanted))
        m_ahead.insert(p.get());
    m_preparing.setFuture(QtConcurrent::run([wanted] {
        for (const PackedPtr &p : wanted)
            p->prepare();
    }));
}

} // namespace wp
