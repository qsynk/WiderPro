#include "tools/lettering/LiveEdit.h"

#include "core/Scene.h"

#include <QUndoStack>

namespace wp {

const ArtContent *LiveEdit::artOf(const Document &doc, const Place &place)
{
    const Layer *l = doc.layer(place.layer);
    const Drawing *d = l ? l->findDrawing(place.drawing) : nullptr;
    if (!d)
        return nullptr;
    if (!place.subLayer)
        return &d->layer(place.art);
    const auto sub = d->subArt.find(place.subLayer);
    return sub == d->subArt.end() ? nullptr : &sub->second;
}

Drawing *LiveEdit::drawing() const
{
    Layer *l = m_doc ? m_doc->layer(m_place.layer) : nullptr;
    return l ? l->findDrawing(m_place.drawing) : nullptr;
}

ArtContent *LiveEdit::art(Drawing &d) const
{
    return m_place.subLayer ? &d.subArt[m_place.subLayer] : &d.layer(m_place.art);
}

bool LiveEdit::begin(Document *doc, const Place &place)
{
    cancel();
    m_doc = doc;
    m_place = place;
    Drawing *d = drawing();
    if (!d)
        return false;
    m_before = *d;
    m_written = art(*d)->fills;
    m_changed = false;
    connect(doc->undoStack(), &QUndoStack::indexChanged, this, &LiveEdit::abandon);
    connect(doc, &Document::documentReset, this, &LiveEdit::abandon);
    return true;
}

void LiveEdit::change(const std::function<void(ArtContent &)> &how)
{
    Drawing *d = drawing();
    if (!m_before || !d)
        return;
    *d = *m_before;
    ArtContent &target = *art(*d);
    how(target);
    m_written = target.fills;
    m_changed = true;
    m_doc->notifyDrawingChanged(m_place.layer, m_place.drawing);
}

void LiveEdit::end()
{
    if (m_doc) {
        m_doc->undoStack()->disconnect(this);
        m_doc->disconnect(this);
    }
    m_before.reset();
    m_written.clear();
    m_changed = false;
}

void LiveEdit::commit(const QString &text)
{
    if (!m_before)
        return;
    const Drawing before = *m_before;
    const bool changed = m_changed;
    Document *doc = m_doc;
    const Place place = m_place;
    end();
    if (changed && doc)
        doc->commitDrawing(place.layer, place.drawing, before, text);
}

void LiveEdit::cancel()
{
    Drawing *d = drawing();
    if (m_before && m_changed && d) {
        *d = *m_before;
        m_doc->notifyDrawingChanged(m_place.layer, m_place.drawing);
    }
    end();
}

void LiveEdit::abandon()
{
    // If our drawing still looks as we left it, the other change was elsewhere:
    // then what was not committed goes back.
    Drawing *d = drawing();
    bool ours = m_before && m_changed && d && art(*d)->fills.size() == m_written.size();
    for (qsizetype i = 0; ours && i < m_written.size(); ++i) {
        const FillRegion &now = art(*d)->fills[i];
        ours = now.uid == m_written[i].uid && now.path == m_written[i].path;
    }
    if (ours)
        *d = *m_before;
    const Uid layer = m_place.layer;
    const QString name = m_place.drawing;
    Document *doc = m_doc;
    end();
    if (ours && doc)
        doc->notifyDrawingChanged(layer, name);
    emit abandoned();
}

} // namespace wp
