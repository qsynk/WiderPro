#pragma once

#include "tools/inkpaint/FillOps.h"

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include <memory>

namespace wp {

// Shows what a click with a fill tool would change, before the click: the same
// fill, run on a copy of the current drawing on a worker thread once the
// pointer rests for a moment.
class FillPreview : public QObject {
    Q_OBJECT

public:
    explicit FillPreview(QObject *parent = nullptr);

    // The pointer is at `stage`; `op` is what a click there would do.
    void request(Document *doc, const QPointF &stage, fillops::Refer refer,
        const fillops::ItemOp &op, std::shared_ptr<QVector<QLineF>> lines = { },
        bool dragging = false);
    const QVector<QLineF> &helpers() const { return m_helpers; }
    void clear();
    // Changed pixels (tinted), placed in stage coordinates. Null: nothing.
    const QImage &image() const { return m_image; }
    QPointF origin() const { return m_origin; }
    bool isPending() const { return m_wait.isActive() || m_running; }

    struct Result {
        QImage image;
        QPointF origin;
    };

signals:
    void changed();

private:
    void start();

    QVector<QLineF> m_helpers;
    std::shared_ptr<QVector<QLineF>> m_lines;
    QTimer m_wait;
    QPointer<Document> m_doc;
    fillops::ItemOp m_op;
    fillops::Refer m_refer = fillops::Refer::Editing;
    QPointF m_at;
    QImage m_image;
    QPointF m_origin;
    quint64 m_dragEpoch = 0;
    bool m_dragging = false;
    quint64 m_generation = 0;
    quint64 m_serial = 0;
    bool m_running = false;
};

} // namespace wp
