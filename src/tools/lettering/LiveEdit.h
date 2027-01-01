#pragma once

#include "core/Document.h"

#include <QObject>
#include <QPointer>

#include <functional>
#include <optional>

namespace wp {

// One change of a drawing that shows while it is made (typing, dragging a
// handle) and becomes one undo step when it is done.
class LiveEdit : public QObject {
    Q_OBJECT

public:
    struct Place {
        Uid layer = 0;
        QString drawing;
        ArtLayer art = ArtLayer::Line;
        Uid subLayer = 0;
    };

    explicit LiveEdit(QObject *parent = nullptr)
        : QObject(parent)
    {
    }

    static const ArtContent *artOf(const Document &doc, const Place &place);

    bool begin(Document *doc, const Place &place);
    bool isActive() const { return m_before.has_value(); }
    const Place &place() const { return m_place; }
    // Applies `change` to the art as it was at begin().
    void change(const std::function<void(ArtContent &)> &change);
    void commit(const QString &text);
    void cancel();

signals:
    // Something else changed the project (undo, another project): the edit is over.
    void abandoned();

private:
    Drawing *drawing() const;
    ArtContent *art(Drawing &d) const;
    void end();
    void abandon();

    QPointer<Document> m_doc;
    Place m_place;
    std::optional<Drawing> m_before;
    QVector<FillRegion> m_written;
    bool m_changed = false;
};

} // namespace wp
