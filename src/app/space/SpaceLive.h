#pragma once

// Pictures of a 3D scene made on a thread of their own, never more than one at
// a time: while the hand moves, the newest wish replaces the one that waits.

#include "core/Scene3D.h"
#include "widerpro_rs.h"

#include <QImage>
#include <QObject>
#include <QThreadPool>

#include <memory>

namespace wp::space {

class Live : public QObject {
    Q_OBJECT

public:
    struct Wish {
        std::shared_ptr<const Scene3D> space;
        WpSpaceView view {};
        quint64 tag = 0; // Given back with the picture
    };

    explicit Live(QObject *parent = nullptr);
    ~Live() override;

    void ask(const Wish &wish);
    // Forgets what waits; what is being drawn is still delivered.
    void forget() { m_next = {}; }
    bool busy() const { return m_busy; }
    // Milliseconds the last picture of each kind took.
    double lastDraftMs() const { return m_draftMs; }
    double lastFullMs() const { return m_fullMs; }

signals:
    void ready(const QImage &picture, bool draft, quint64 tag);

private:
    void start(const Wish &wish);

    QThreadPool m_pool;
    Wish m_next;
    bool m_busy = false;
    double m_draftMs = 0, m_fullMs = 0;
};

} // namespace wp::space
