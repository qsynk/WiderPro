#include "tools/ToolSupport.h"

#include <QCoreApplication>
#include <QLineF>
#include <QUndoCommand>
#include <QUndoStack>

#include <cmath>

namespace wp {

DrawingEdit::~DrawingEdit()
{
    if (m_active)
        cancel();
}

bool DrawingEdit::begin(QString *error, bool createIfEmpty)
{
    if (m_active)
        cancel();
    if (!m_doc)
        return false;
    QString why;
    if (!m_doc->canEditCurrentLayer(&why)) {
        if (error)
            *error = why;
        return false;
    }
    Layer *l = m_doc->currentLayer();
    const int frame = m_doc->currentFrame();
    m_artLayer = m_doc->currentArtLayer();
    m_subLayer = m_doc->currentSubLayer();
    if (const SubLayerDef *def = l->subLayer(m_subLayer); def && !def->visible) {
        if (error)
            *error = QCoreApplication::translate(
                "wp::DrawingEdit", "The sub-layer \"%1\" is hidden.")
                         .arg(def->name);
        return false;
    }
    if (const SubLayerDef *def = l->subLayer(m_subLayer); def && def->locked) {
        if (error)
            *error
                = QCoreApplication::translate("wp::DrawingEdit", "The sub-layer \"%1\" is locked.")
                      .arg(def->name);
        return false;
    }
    Drawing *d = l->drawingAt(frame);
    m_macroOpen = false;
    if (!d) {
        if (!createIfEmpty || !m_doc->viewOptions().autoCreateDrawing) {
            if (error)
                *error = QCoreApplication::translate(
                    "wp::DrawingEdit", "There is no drawing in this cell.");
            return false;
        }
        m_doc->beginMacro(QCoreApplication::translate("wp::DrawingEdit", "Draw"));
        m_macroOpen = true;
        const QString name = m_doc->createDrawing(l->uid, frame);
        d = l->findDrawing(name);
        if (!d) {
            m_doc->endMacro();
            m_macroOpen = false;
            return false;
        }
    }
    m_layer = l->uid;
    m_name = d->name;
    m_before = *d;
    m_toStage = l->worldTransform(frame);
    m_toLocal = m_toStage.inverted();
    m_active = true;
    return true;
}

Layer *DrawingEdit::layer() const
{
    return m_doc ? m_doc->scene().findLayer(m_layer) : nullptr;
}

Drawing *DrawingEdit::drawing() const
{
    Layer *l = layer();
    return l ? l->findDrawing(m_name) : nullptr;
}

ArtContent &DrawingEdit::art() const
{
    if (m_subLayer) {
        static ArtContent dummy;
        Drawing *d = drawing();
        return d ? d->subArt[m_subLayer] : dummy;
    }
    return art(m_artLayer);
}

ArtContent &DrawingEdit::art(ArtLayer a) const
{
    static ArtContent dummy;
    Drawing *d = drawing();
    return d ? d->layer(a) : dummy;
}

ArtMode DrawingEdit::artMode() const
{
    Layer *l = layer();
    if (!l)
        return ArtMode::Vector;
    if (const SubLayerDef *def = l->subLayer(m_subLayer))
        return def->mode;
    return l->artMode[size_t(int(m_artLayer))];
}

double DrawingEdit::stageScale() const
{
    return std::max(1e-6, std::sqrt(std::abs(m_toStage.determinant())));
}

void DrawingEdit::touch()
{
    if (m_doc && m_active)
        m_doc->notifyDrawingChanged(m_layer, m_name);
}

void DrawingEdit::commit(const QString &text)
{
    if (!m_active)
        return;
    m_active = false;
    m_doc->commitDrawing(m_layer, m_name, m_before, text);
    if (m_macroOpen) {
        m_doc->endMacro();
        m_macroOpen = false;
    }
}

void DrawingEdit::abandon()
{
    if (!m_active)
        return;
    m_active = false;
    m_before.reset();
    if (m_macroOpen) {
        m_doc->endMacro();
        m_macroOpen = false;
    }
}

void DrawingEdit::cancel()
{
    if (!m_active)
        return;
    m_active = false;
    if (Layer *l = layer(); l && m_before)
        l->drawings[m_name] = *m_before;
    if (m_macroOpen) {
        m_doc->endMacro();
        m_macroOpen = false;
        m_doc->undoStack()->undo(); // Removes the drawing created for this edit
        // The undone macro would stay on the stack as a redoable "Draw" step. Pushing an
        // obsolete command drops it (Qt deletes obsolete commands right after clearing redo).
        auto *dropRedo = new QUndoCommand;
        dropRedo->setObsolete(true);
        m_doc->undoStack()->push(dropRedo);
    }
    m_doc->notifyDrawingChanged(m_layer, m_name);
}

// ---------------------------------------------------------------------------

void Stabilizer::begin(const StrokePoint &first, double stagePerPixel)
{
    m_stagePerPixel = stagePerPixel > 0 ? stagePerPixel : 1.0;
    m_window.clear();
    m_window.push_back(first);
    m_anchor = first;
    m_lastRaw = first;
}

QVector<StrokePoint> Stabilizer::add(const StrokePoint &raw)
{
    m_lastRaw = raw;
    QVector<StrokePoint> out;
    switch (m_mode) {
    case Mode::None:
        out.push_back(raw);
        break;
    case Mode::Average: {
        const int window = 1 + int(std::lround(std::clamp(m_amount, 0.0, 1.0) * 15));
        m_window.push_back(raw);
        while (m_window.size() > window)
            m_window.removeFirst();
        StrokePoint avg = raw;
        QPointF sum;
        for (const StrokePoint &p : m_window)
            sum += p.pos;
        avg.pos = sum / double(m_window.size());
        out.push_back(avg);
        m_anchor = avg;
        break;
    }
    case Mode::PullString: {
        const double length = std::clamp(m_amount, 0.0, 1.0) * 60.0 * m_stagePerPixel;
        const QLineF line(m_anchor.pos, raw.pos);
        if (line.length() > length) {
            const double t = (line.length() - length) / line.length();
            StrokePoint p = raw;
            p.pos = m_anchor.pos + (raw.pos - m_anchor.pos) * t;
            m_anchor = p;
            out.push_back(p);
        }
        break;
    }
    }
    return out;
}

QVector<StrokePoint> Stabilizer::finish()
{
    QVector<StrokePoint> out;
    if (m_mode == Mode::None)
        return out;
    if (m_mode == Mode::PullString) {
        // The string snaps back: end where the stroke anchor is (clean end).
        return out;
    }
    // Average: ease into the final pen position.
    const QPointF from = m_anchor.pos, to = m_lastRaw.pos;
    const double dist = QLineF(from, to).length();
    if (dist < 0.5 * m_stagePerPixel)
        return out;
    const int steps = std::clamp(int(dist / (2 * m_stagePerPixel)), 1, 8);
    for (int i = 1; i <= steps; ++i) {
        StrokePoint p = m_lastRaw;
        p.pos = from + (to - from) * (double(i) / steps);
        out.push_back(p);
    }
    return out;
}

QPointF snapToGrid(const Document &doc, const QPointF &stage)
{
    const ViewOptions &v = doc.viewOptions();
    if (!v.snapToGrid || v.gridSpacing <= 0)
        return stage;
    const double s = v.gridSpacing;
    return QPointF(std::round(stage.x() / s) * s, std::round(stage.y() / s) * s);
}

} // namespace wp
