#include "app/space/SpaceLive.h"

#include <QElapsedTimer>

#include <utility>

namespace wp::space {

Live::Live(QObject *parent)
    : QObject(parent)
{
    m_pool.setMaxThreadCount(1);
}

Live::~Live()
{
    m_next = {};
    m_pool.waitForDone();
}

void Live::ask(const Wish &wish)
{
    if (!wish.space || wish.view.width <= 0 || wish.view.height <= 0)
        return;
    if (m_busy) {
        m_next = wish;
        return;
    }
    start(wish);
}

void Live::start(const Wish &wish)
{
    m_busy = true;
    m_pool.start([this, wish]() {
        QElapsedTimer clock;
        clock.start();
        // The colour picture alone: the other passes are several times slower.
        QImage picture(wish.view.width, wish.view.height, QImage::Format_ARGB32_Premultiplied);
        if (!picture.isNull()) {
            WpSpaceImages out {};
            out.color = reinterpret_cast<uint32_t *>(picture.bits());
            if (!wp_space_render(wish.space->handle(), &wish.view, "", &out, nullptr))
                picture = {};
        }
        const double ms = clock.nsecsElapsed() / 1e6;
        QMetaObject::invokeMethod(
            this,
            [this, picture, ms, wish]() {
                const bool draft = wish.view.flags & WP_VIEW_DRAFT;
                (draft ? m_draftMs : m_fullMs) = ms;
                m_busy = false;
                if (const Wish next = std::exchange(m_next, {}); next.space)
                    start(next);
                if (!picture.isNull())
                    emit ready(picture, draft, wish.tag);
            },
            Qt::QueuedConnection);
    });
}

} // namespace wp::space
