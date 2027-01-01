#include "tools/ToolSupport.h"

#include "core/DrawingDelta.h"

#include "render/AlphaLock.h"
#include "core/CelTiming.h"
#include "core/Selection.h"
#include "core/WrapTile.h"

#include <cstring>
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

namespace {

// A copy of the painted picture being edited, kept from stroke to stroke. The
// undo step compares with it, so the picture itself is never shared and the
// first dab does not copy all of it. Only the pixels of a stroke move over to
// the copy when the stroke ends.
struct Shadow {
    QImage image;
    qint64 of = 0; // cacheKey() of the picture it equals; 0: of none
};
thread_local Shadow shadow;

const QImage &shadowOf(const QImage &picture)
{
    if (!shadow.of || shadow.of != picture.cacheKey()) {
        shadow.image = QImage(); // Let go of the old one first
        shadow.image = picture.copy();
        shadow.of = picture.cacheKey();
    }
    return shadow.image;
}

void copyPixels(QImage &to, const QImage &from, const QRect &area)
{
    if (area.isEmpty() || to.size() != from.size() || to.depth() != 32 || from.depth() != 32)
        return;
    for (int y = area.top(); y <= area.bottom(); ++y)
        std::memcpy(to.scanLine(y) + size_t(area.x()) * 4, from.constScanLine(y) + size_t(area.x()) * 4,
            size_t(area.width()) * 4);
}

// The bitmap of `d` that an edit of this art layer or sub-layer paints into.
BitmapCanvas *bitmapOf(Drawing *d, ArtLayer art, Uid sub)
{
    if (!d)
        return nullptr;
    if (!sub)
        return &d->layer(art).bitmap;
    const auto it = d->subArt.find(sub);
    return it == d->subArt.end() ? nullptr : &it->second.bitmap;
}

} // namespace

void DrawingEdit::prepare(Document *doc)
{
    if (!doc || doc->editingMask())
        return;
    Layer *l = doc->currentLayer();
    Drawing *d = l && l->isDrawingLayer() ? l->drawingAt(doc->currentFrame()) : nullptr;
    const BitmapCanvas *bm = bitmapOf(d, doc->currentArtLayer(), doc->currentSubLayer());
    if (bm && !bm->isNull() && !l->wrapAround)
        shadowOf(bm->image);
}

const BitmapCanvas &DrawingEdit::beforeBitmap() const
{
    static const BitmapCanvas none;
    if (m_maskMode)
        return m_maskBefore ? m_maskBefore->art.bitmap : none;
    if (!m_padded.isNull())
        return m_padded;
    const BitmapCanvas *bm
        = m_before ? bitmapOf(const_cast<Drawing *>(&*m_before), m_artLayer, m_subLayer) : nullptr;
    return bm ? *bm : none;
}

bool DrawingEdit::shadowedMatches() const
{
    const BitmapCanvas &was = beforeBitmap();
    const BitmapCanvas &now = art().bitmap;
    return m_shadowed && was.origin == now.origin && was.image.size() == now.image.size();
}

void DrawingEdit::restoreBitmap()
{
    if (!m_active)
        return;
    BitmapCanvas &bm = art().bitmap;
    if (m_tracking && shadowedMatches())
        copyPixels(bm.image, beforeBitmap().image, pixelsTouched(bm, m_written));
    else
        bm = beforeBitmap();
}

void DrawingEdit::keepShadow(const QRect &pixels)
{
    const Drawing *d = drawing();
    const BitmapCanvas *bm = bitmapOf(const_cast<Drawing *>(d), m_artLayer, m_subLayer);
    if (!bm || pixels.isEmpty() || shadow.image.size() != bm->image.size()) {
        shadow.of = 0; // It grew, say: copied anew while the pen hovers
        return;
    }
    copyPixels(shadow.image, bm->image, pixels);
    shadow.of = bm->image.cacheKey();
}

bool DrawingEdit::begin(QString *error, bool createIfEmpty)
{
    if (m_active)
        cancel();
    if (!m_doc)
        return false;
    QString why;
    // A mask belongs to any layer type (group, peg, adjustment...): only art
    // editing requires a drawing layer.
    const Layer *cur = m_doc->currentLayer();
    bool ok = false;
    if (m_doc->editingMask() && cur && !cur->isDrawingLayer()) {
        ok = !cur->isEffectivelyLocked() && cur->isEffectivelyVisible();
        if (!ok)
            why = cur->isEffectivelyLocked()
                ? QCoreApplication::translate("wp::DrawingEdit", "The current layer is locked.")
                : QCoreApplication::translate("wp::DrawingEdit", "The current layer is hidden.");
    } else {
        ok = m_doc->canEditCurrentLayer(&why);
    }
    if (!ok) {
        if (error)
            *error = why;
        return false;
    }
    Layer *l = m_doc->currentLayer();
    const int frame = m_doc->currentFrame();
    m_artLayer = m_doc->currentArtLayer();
    m_subLayer = m_doc->currentSubLayer();
    m_maskMode = false;
    m_effectMaskIndex = -1;
    m_createdCell = false;
    m_extendFrom = -1;
    m_clippedLive = false;
    m_wrapTile = QRectF();
    if (m_doc->editingMask()) {
        const int ei = m_doc->editingEffectMask();
        LayerMask *targetMask = nullptr;
        if (ei >= 0 && ei < l->effects.size() && l->effects[ei].mask) {
            targetMask = &*l->effects[ei].mask;
            m_effectMaskIndex = ei;
        } else if (l->mask) {
            targetMask = &*l->mask;
        }
        if (targetMask) {
            // The mask belongs to the layer (or one of its effects), not to a cel: no drawing needed.
            m_maskMode = true;
            m_maskBefore = *targetMask;
            m_layer = l->uid;
            m_name.clear();
            m_before.reset();
            const QTransform maskStage = targetMask->linked ? l->worldTransform(frame) : QTransform();
            bool maskInvertible = false;
            const QTransform maskLocal = maskStage.inverted(&maskInvertible);
            if (!maskInvertible) {
                m_maskBefore.reset();
                m_maskMode = false;
                m_effectMaskIndex = -1;
                if (error)
                    *error = QCoreApplication::translate(
                        "wp::DrawingEdit", "The layer's transform is scaled to zero here.");
                return false;
            }
            m_toStage = maskStage;
            m_toLocal = maskLocal;
            m_active = true;
            return true;
        }
    }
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
    // A degenerate (zero-scale) transform cannot map the pointer to drawing space:
    // brushes would be inflated by 1e6 or more.
    bool invertible = false;
    const QTransform worldNow = l->worldTransform(frame);
    const QTransform inverse = worldNow.inverted(&invertible);
    if (!invertible) {
        if (error)
            *error = QCoreApplication::translate(
                "wp::DrawingEdit", "The layer's transform is scaled to zero here.");
        return false;
    }
    // A held frame that is to get its own drawing counts as one without.
    m_heldTo = createIfEmpty ? m_doc->newDrawingHoldEnd(l->uid, frame) : -1;
    Drawing *d = m_heldTo < 0 ? l->drawingAt(frame) : nullptr;
    if (!d && createIfEmpty && m_extendOnDraw && frame > 0 && frame < l->exposure.size()
        && l->exposure[frame].isEmpty() && timing::extendOnDraw()) {
        int previous = frame - 1;
        while (previous >= 0 && l->exposure[previous].isEmpty())
            --previous;
        if (previous >= 0 && (d = l->drawingAt(previous))) {
            // Keep a live preview without touching the undo stack until commit.
            m_extendFrom = previous + 1;
            m_createdFrame = frame;
            for (int f = m_extendFrom; f <= frame; ++f)
                l->exposure[f] = d->name;
            m_doc->notifyExposureChanged(l->uid);
        }
    }
    m_createdCell = false;
    if (!d) {
        if (!createIfEmpty || (m_heldTo < 0 && !m_doc->viewOptions().autoCreateDrawing)) {
            if (error)
                *error = QCoreApplication::translate(
                    "wp::DrawingEdit", "There is no drawing in this cell.");
            return false;
        }
        // Create the drawing without touching the undo stack: pushing anything now
        // would clear the redo history even if the stroke is cancelled. The undoable
        // "Draw" step is pushed on commit().
        if (frame >= l->exposure.size())
            return false;
        m_exposureBefore = l->exposure;
        const QString name = l->nextDrawingName();
        Drawing fresh;
        fresh.name = name;
        l->drawings[name] = fresh;
        for (int f = frame; f <= std::max(frame, m_heldTo); ++f)
            l->exposure[f] = name;
        m_createdCell = true;
        m_createdFrame = frame;
        m_doc->notifyExposureChanged(l->uid);
        d = l->findDrawing(name);
    }
    m_layer = l->uid;
    m_name = d->name;
    m_before = *d;
    m_tracking = m_shadowed = false;
    m_written = {};
    m_padded = {};
    m_toStage = worldNow;
    m_toLocal = inverse;
    m_active = true;
    m_wrapTile = m_wrapPad ? wrap::tileRect(*l, m_doc->scene()) : QRectF();
    if (!m_wrapTile.isNull() && artMode() == ArtMode::Bitmap) {
        // Wrap-around layer: edit a copy padded with the neighbouring tiles;
        // commit() folds the changes back into the tile.
        BitmapCanvas &bc = art().bitmap;
        wrap::padForWrap(bc, m_wrapTile, kWrapMargin);
        m_padded = bc;
    } else if (artMode() == ArtMode::Bitmap) {
        const BitmapCanvas *live = bitmapOf(drawing(), m_artLayer, m_subLayer);
        BitmapCanvas *kept = bitmapOf(&*m_before, m_artLayer, m_subLayer);
        if (live && kept && !live->isNull()) {
            kept->image = shadowOf(live->image);
            m_shadowed = true;
        }
    }
    return true;
}

void DrawingEdit::foldWrap()
{
    if (m_wrapTile.isNull() || m_maskMode || !m_before)
        return;
    Layer *l = layer();
    Drawing *d = drawing();
    if (!l || !d)
        return;
    auto fold = [&](BitmapCanvas &now, const BitmapCanvas &was) {
        if (now.isNull())
            return;
        if (!was.isNull() && now.image.cacheKey() == was.image.cacheKey())
            return; // Untouched
        wrap::foldToTile(now, was, m_wrapTile);
    };
    for (int a = 0; a < kArtLayerCount; ++a)
        if (l->artMode[size_t(a)] == ArtMode::Bitmap)
            fold(d->art[size_t(a)].bitmap, m_before->art[size_t(a)].bitmap);
    static const BitmapCanvas none;
    for (auto &[uid, art] : d->subArt) {
        const SubLayerDef *def = l->subLayer(uid);
        if (def && def->mode != ArtMode::Bitmap)
            continue;
        const auto it = m_before->subArt.find(uid);
        fold(art.bitmap, it != m_before->subArt.end() ? it->second.bitmap : none);
    }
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

LayerMask *DrawingEdit::activeMask() const
{
    if (!m_maskMode)
        return nullptr;
    Layer *l = layer();
    if (!l)
        return nullptr;
    if (m_effectMaskIndex >= 0) {
        // An effect can disappear during a stroke. Never redirect it to the layer mask.
        if (m_effectMaskIndex >= l->effects.size() || !l->effects[m_effectMaskIndex].mask)
            return nullptr;
        return &*l->effects[m_effectMaskIndex].mask;
    }
    return l->mask ? &*l->mask : nullptr;
}

ArtContent &DrawingEdit::art() const
{
    if (m_maskMode) {
        static ArtContent dummy;
        LayerMask *m = activeMask();
        return m ? m->art : dummy;
    }
    if (m_subLayer) {
        static ArtContent dummy;
        Drawing *d = drawing();
        return d ? d->subArt[m_subLayer] : dummy;
    }
    return art(m_artLayer);
}

ArtContent &DrawingEdit::art(ArtLayer a) const
{
    if (m_maskMode)
        return art();
    static ArtContent dummy;
    Drawing *d = drawing();
    return d ? d->layer(a) : dummy;
}

bool DrawingEdit::maskInvertsPaint() const
{
    const LayerMask *m = activeMask();
    return m && m->outsideVisible;
}

bool DrawingEdit::locksAlpha() const
{
    const Layer *l = layer();
    return !m_maskMode && l && l->lockAlpha && artMode() == ArtMode::Bitmap;
}

void DrawingEdit::enforceAlphaLock()
{
    // Safety net for every bitmap tool (fills, shapes, text...): the brush
    // engine already keeps alpha live while painting. Lock Transparent Pixels
    // is a layer property, so every bitmap of the drawing is checked: a tool
    // may touch several art layers (eraser on all art layers) or a sub-layer.
    Layer *l = layer();
    Drawing *d = drawing();
    if (m_maskMode || !l || !l->lockAlpha || !m_before || !d)
        return;
    auto enforce = [](BitmapCanvas &now, const ArtContent *was) {
        if (now.isNull())
            return;
        if (!was || was->bitmap.isNull()) {
            now.image.fill(Qt::transparent); // Nothing was there, so nothing may appear
            return;
        }
        if (std::abs(was->bitmap.scale - now.scale) > 1e-9)
            return;
        const QPointF off = (now.origin - was->bitmap.origin) / now.scale;
        const QPoint offset(int(std::lround(off.x())), int(std::lround(off.y())));
        restoreAlpha(now.image, now.image.rect(), was->bitmap.image, offset);
    };
    for (int a = 0; a < kArtLayerCount; ++a) {
        if (l->artMode[size_t(a)] != ArtMode::Bitmap)
            continue;
        enforce(d->art[size_t(a)].bitmap, &m_before->art[size_t(a)]);
    }
    for (auto &[uid, art] : d->subArt) {
        const SubLayerDef *def = l->subLayer(uid);
        if (def && def->mode != ArtMode::Bitmap)
            continue;
        const auto it = m_before->subArt.find(uid);
        enforce(art.bitmap, it != m_before->subArt.end() ? &it->second : nullptr);
    }
}

namespace {

// No vector content and no non-transparent bitmap pixel.
bool drawingIsBlank(const Drawing &d)
{
    auto blank = [](const ArtContent &a) {
        if (!a.fills.isEmpty() || !a.strokes.isEmpty())
            return false;
        const QImage &img = a.bitmap.image;
        if (img.isNull())
            return true;
        const QImage argb = img.format() == QImage::Format_ARGB32_Premultiplied
            ? img : img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < argb.height(); ++y) {
            const QRgb *row = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
            for (int x = 0; x < argb.width(); ++x)
                if (qAlpha(row[x]))
                    return false;
        }
        return true;
    };
    for (const ArtContent &a : d.art)
        if (!blank(a))
            return false;
    for (const auto &kv : d.subArt)
        if (!blank(kv.second))
            return false;
    return true;
}

} // namespace

std::function<double(const QPointF &)> DrawingEdit::selectionClip() const
{
    if (!m_doc || !m_doc->hasSelection() || artMode() != ArtMode::Bitmap)
        return {};
    const SelectionMask sel = m_doc->selection();
    const QTransform toStage = m_toStage;
    return [sel, toStage](const QPointF &local) { return sel.coverageAt(toStage.map(local)); };
}

void DrawingEdit::enforceSelection()
{
    // Safety net for every bitmap tool: only pixels inside the selection may
    // change. Brush strokes clip live and skip it.
    if (m_clippedLive || !m_doc || !m_doc->hasSelection() || (!m_maskMode && !m_before))
        return;
    const SelectionMask &sel = m_doc->selection();
    if (m_maskMode) {
        if (LayerMask *m = activeMask())
            clipBitmapToSelection(
                m->art.bitmap, m_maskBefore ? &m_maskBefore->art.bitmap : nullptr, sel, m_toStage);
        return;
    }
    Layer *l = layer();
    Drawing *d = drawing();
    if (!l || !d)
        return;
    // A tool may touch several art layers (eraser on all layers) or a
    // sub-layer: check every bitmap of the drawing.
    for (int a = 0; a < kArtLayerCount; ++a) {
        if (l->artMode[size_t(a)] != ArtMode::Bitmap)
            continue;
        clipBitmapToSelection(d->art[size_t(a)].bitmap, &m_before->art[size_t(a)].bitmap, sel, m_toStage);
    }
    for (auto &[uid, art] : d->subArt) {
        const SubLayerDef *def = l->subLayer(uid);
        if (def && def->mode != ArtMode::Bitmap)
            continue;
        const auto it = m_before->subArt.find(uid);
        clipBitmapToSelection(art.bitmap, it != m_before->subArt.end() ? &it->second.bitmap : nullptr,
            sel, m_toStage);
    }
}

ArtMode DrawingEdit::artMode() const
{
    if (m_maskMode)
        return ArtMode::Bitmap;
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

void DrawingEdit::touch(const QRectF &area)
{
    if (!m_doc || !m_active)
        return;
    wrote(area);
    if (m_maskMode)
        m_doc->notifyLayerChanged(m_layer);
    else
        // Wrapped art shows again far from where it was painted.
        m_doc->notifyDrawingChanged(m_layer, m_name,
            area.isEmpty() || m_wrapTile.isValid() ? QRectF() : m_toStage.mapRect(area));
}

void DrawingEdit::restoreGap()
{
    if (m_extendFrom < 0)
        return;
    if (Layer *l = layer()) {
        for (int f = m_extendFrom; f <= m_createdFrame && f < l->exposure.size(); ++f)
            if (l->exposure[f] == m_name)
                l->exposure[f].clear();
        m_doc->notifyExposureChanged(m_layer);
    }
    m_extendFrom = -1;
}

void DrawingEdit::removeCreatedCell()
{
    Layer *l = layer();
    if (!l)
        return;
    l->drawings.erase(m_name);
    const int to = std::max(m_createdFrame, m_heldTo);
    for (int f = std::max(0, m_createdFrame); f <= to && f < l->exposure.size(); ++f)
        if (l->exposure[f] == m_name)
            l->exposure[f] = m_exposureBefore.value(f);
    m_doc->notifyExposureChanged(m_layer);
}

void DrawingEdit::commit(const QString &text)
{
    if (!m_active)
        return;
    if (m_maskMode) {
        if (!activeMask()) {
            abandon();
            return;
        }
        enforceSelection();
        m_active = false;
        m_maskMode = false;
        const int ei = m_effectMaskIndex;
        m_effectMaskIndex = -1;
        if (ei >= 0)
            m_doc->commitEffectMask(m_layer, ei, m_maskBefore, text);
        else
            m_doc->commitMask(m_layer, m_maskBefore, text);
        m_maskBefore.reset();
        return;
    }
    foldWrap();
    enforceAlphaLock();
    enforceSelection();
    m_active = false;
    if (m_createdCell) {
        m_createdCell = false;
        Layer *l = layer();
        const Drawing *cur = l ? l->findDrawing(m_name) : nullptr;
        if (!l || !cur)
            return;
        const Drawing after = *cur;
        removeCreatedCell();
        if (m_doc->hasSelection() && drawingIsBlank(after)) {
            // The selection clipped the whole edit away: no cell, no undo step.
            m_doc->notifyDrawingChanged(m_layer, m_name);
            return;
        }
        m_doc->beginMacro(QCoreApplication::translate("wp::DrawingEdit", "Draw"));
        QString name;
        if (m_heldTo >= 0 && m_doc->startDrawingOnHold(m_layer, m_createdFrame))
            name = layer()->exposure.value(m_createdFrame);
        else
            name = m_doc->createDrawing(m_layer, m_createdFrame);
        // Normally the same name as the temporary drawing; if not, the
        // stroke still goes into the drawing that was just created.
        if (Layer *l2 = layer()) {
            if (Drawing *created = l2->findDrawing(name)) {
                const std::optional<Drawing> empty = *created;
                Drawing content = after;
                content.name = name;
                *created = content;
                m_name = name;
                m_doc->commitDrawing(m_layer, m_name, empty, text);
            }
        }
        m_doc->endMacro();
        return;
    }
    // Where the pixels changed, if the tool kept track of it.
    QRectF written;
    QRect pixels;
    if (m_shadowed && m_tracking && m_wrapTile.isNull()) {
        const BitmapCanvas &bm = art().bitmap;
        pixels = pixelsTouched(bm, m_written);
        if (!pixels.isEmpty())
            written = m_written;
        if (!shadowedMatches())
            pixels = {};
    }
    const bool shadowed = m_shadowed;
    m_padded = {};
    const bool extended = m_extendFrom >= 0;
    if (extended) {
        restoreGap();
        m_doc->beginMacro(text);
        m_doc->extendExposure(m_layer, m_createdFrame);
    }
    m_doc->commitDrawing(m_layer, m_name, m_before, text, written,
        written.isEmpty() ? QRectF() : m_toStage.mapRect(written));
    if (extended)
        m_doc->endMacro();
    m_before.reset(); // Lets go of the copy, so that it can follow in place
    if (shadowed)
        keepShadow(pixels);
}

void DrawingEdit::abandon()
{
    if (!m_active)
        return;
    m_active = false;
    restoreGap();
    m_before.reset();
    m_padded = {};
    m_maskMode = false;
    m_effectMaskIndex = -1;
    m_maskBefore.reset();
    if (m_createdCell) {
        m_createdCell = false;
        removeCreatedCell();
    }
}

void DrawingEdit::cancel()
{
    if (!m_active)
        return;
    m_active = false;
    if (m_maskMode) {
        if (LayerMask *mask = activeMask())
            *mask = *m_maskBefore;
        m_maskMode = false;
        m_effectMaskIndex = -1;
        m_maskBefore.reset();
        m_doc->notifyLayerChanged(m_layer);
        return;
    }
    if (m_createdCell) {
        m_createdCell = false;
        removeCreatedCell();
    } else if (Layer *l = layer(); l && m_before) {
        BitmapCanvas *live = bitmapOf(drawing(), m_artLayer, m_subLayer);
        BitmapCanvas *was = bitmapOf(&*m_before, m_artLayer, m_subLayer);
        if (live && was && m_tracking && shadowedMatches()) {
            // Only what the stroke painted goes back, in place.
            copyPixels(live->image, was->image, pixelsTouched(*live, m_written));
            was->image = live->image;
            shadow.of = live->image.cacheKey();
        } else if (m_shadowed) {
            shadow.of = 0; // The drawing takes the copy itself
        }
        l->drawings[m_name] = *m_before;
        m_before.reset();
        restoreGap();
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
    // Without catching up the line ends where it is (for the string: a clean end).
    if (!m_catchUp.value_or(m_mode == Mode::Average))
        return out;
    // Ease into the final pen position.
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
