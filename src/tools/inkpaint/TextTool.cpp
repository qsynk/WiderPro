#include "tools/inkpaint/TextTool.h"

#include "agent/PathText.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/TextSource.h"
#include "lettering/Lettering.h"
#include "tools/ToolRegistry.h"
#include "tools/ToolSupport.h"
#include "tools/inkpaint/PaintOps.h"
#include "tools/lettering/LetterOptions.h"
#include "tools/lettering/TextBox.h"
#include "tools/select/SelectionSupport.h"
#include "widgets/OptionsForm.h"

#include <QAbstractTextDocumentLayout>
#include <QCheckBox>
#include <QKeyEvent>
#include <QLineF>
#include <QPainter>
#include <QPlainTextEdit>
#include <QTextDocument>
#include <QTextOption>

#include <algorithm>
#include <cmath>

namespace wp {

WP_REGISTER_TOOL(TextTool)

TextTool::TextTool()
{
    connect(&m_live, &LiveEdit::abandoned, this, [this]() {
        m_drag = Drag::None;
        if (m_box) {
            m_box->hide();
            m_box->deleteLater();
            m_box = nullptr;
        }
        requestRepaint();
    });
}

TextTool::~TextTool()
{
    if (m_editor)
        delete m_editor.data();
    delete m_box.data();
}

lettering::TextStyle TextTool::Settings::style() const
{
    lettering::TextStyle s;
    s.family = family;
    s.size = size;
    s.bold = bold;
    s.italic = italic;
    s.align = align;
    s.leading = lineSpacing;
    s.tracking = tracking;
    s.upper = upper;
    s.vertical = vertical;
    s.ruby = ruby;
    s.combineDigits = combineDigits;
    s.edge = edge;
    s.features = features;
    s.curve = curve;
    s.shape = shape;
    return s;
}

QFont TextTool::font(double pixelSize) const
{
    return lettering::fontFor(m_settings.style(), pixelSize);
}

namespace {
    using Settings = TextTool::Settings;

    void fitEditor(QPlainTextEdit &editor, const CanvasView &canvas, QPoint anchor, bool source)
    {
        // QPlainTextDocumentLayout reports its height in lines, not pixels.
        const auto size = editor.document()->documentLayout()->documentSize();
        const auto metrics = editor.fontMetrics();
        const double height
            = std::max(metrics.height(), metrics.lineSpacing()) * double(editor.blockCount()) + 12;
        const int w = int(std::min(double(canvas.width()), std::max(160., size.width() + 24)));
        const int h = int(std::min(double(canvas.height()), std::max(40., height)));
        const int y = source ? (anchor.y() > canvas.height() / 2 ? 4 : canvas.height() - h - 4)
                             : anchor.y() - 2;
        editor.setGeometry(std::clamp(anchor.x(), 0, canvas.width() - w),
            std::clamp(y, 0, canvas.height() - h), w, h);
        editor.ensureCursorVisible();
    }

    QJsonObject sourceFor(const Settings &s, const QString &text, const QTransform &placement)
    {
        QJsonObject obj { { "text", text } };
        lettering::writeStyle(s.style(), obj);
        typeset::setPlacement(obj, placement);
        return obj;
    }

    Settings readSettings(const QJsonObject &obj)
    {
        const lettering::TextStyle from = lettering::readStyle(obj);
        Settings s;
        s.family = from.family;
        s.size = from.size;
        s.bold = from.bold;
        s.italic = from.italic;
        s.align = from.align;
        s.lineSpacing = from.leading;
        s.vertical = from.vertical;
        s.ruby = from.ruby;
        s.combineDigits = from.combineDigits;
        s.tracking = from.tracking;
        s.upper = from.upper;
        s.edge = from.edge;
        s.features = from.features;
        s.curve = from.curve;
        s.shape = from.shape;
        return s;
    }
}

QPainterPath TextTool::layoutText(const QString &text) const
{
    return lettering::setType(text, m_settings.style()).letters;
}

// Letters with an outline are two shapes that belong together: a balloon
// without a body.
QVector<FillRegion> TextTool::regions(
    const QString &text, const QTransform &placement, ColorId colour, bool editable) const
{
    const auto layout = layoutText(text);
    if (layout.isEmpty())
        return {};
    if (m_settings.edge <= 0) {
        FillRegion fill;
        fill.uid = newUid();
        fill.path = placement.map(layout);
        fill.color = colour;
        if (editable)
            fill.textSource = sourceFor(m_settings, text, placement);
        return { fill };
    }
    const QRectF box = layout.boundingRect();
    lettering::Balloon b;
    b.id = lettering::newId();
    b.shape = lettering::Shape::None;
    b.fit = lettering::Fit::Off;
    b.padding = 0;
    b.text = text;
    b.style = m_settings.style();
    b.ink = colour;
    b.edgeInk = freeColor(m_settings.edgeColour);
    const double room = m_settings.size + 2 * m_settings.edge;
    b.size = { box.width() + 2 * room, box.height() + 2 * room };
    ArtContent art;
    lettering::put(art, b, QTransform::fromTranslate(box.center().x(), box.center().y()) * placement);
    if (!editable)
        for (FillRegion &f : art.fills)
            f.textSource = {};
    return art.fills;
}

bool TextTool::commitText(const QString &text, const QPointF &stagePos)
{
    return writeText(text, stagePos);
}

void TextTool::followLineAt(const QPointF &stagePos)
{
    m_settings.curve.clear();
    m_settings.shape.clear();
    Document *doc = document();
    const Drawing *d = doc ? doc->currentDrawing() : nullptr;
    const Layer *layer = doc ? doc->currentLayer() : nullptr;
    if (!m_settings.follow || !d || !layer)
        return;
    bool ok = false;
    const QTransform toLocal = layer->worldTransform(doc->currentFrame()).inverted(&ok);
    if (!ok)
        return;
    const QPointF at = toLocal.map(stagePos);
    const double near = std::max(12.0, m_settings.size * 0.4);
    const VectorStroke *line = nullptr, *around = nullptr;
    double best = near, smallest = 1e300;
    for (const ArtContent &art : d->art)
        for (const VectorStroke &s : art.strokes) {
            if (s.points.size() < 2)
                continue;
            QPolygonF poly;
            for (const StrokePoint &p : s.points)
                poly << p.pos;
            for (int i = 0; i + 1 < poly.size(); ++i) {
                const QPointF v = poly[i + 1] - poly[i];
                const double n = QPointF::dotProduct(v, v);
                const double t = n > 0 ? std::clamp(QPointF::dotProduct(at - poly[i], v) / n, 0.0, 1.0) : 0;
                if (const double far = QLineF(at, poly[i] + v * t).length(); far < best) {
                    best = far;
                    line = &s;
                }
            }
            const bool closed = s.closed || QLineF(poly.first(), poly.last()).length() <= near;
            const QRectF box = poly.boundingRect();
            if (closed && poly.containsPoint(at, Qt::OddEvenFill) && box.width() * box.height() < smallest) {
                smallest = box.width() * box.height();
                around = &s;
            }
        }
    const VectorStroke *chosen = line ? line : around;
    if (!chosen)
        return;
    QPainterPath path(chosen->points.first().pos);
    // Through the middles, as the line itself is drawn.
    for (int i = 1; i < chosen->points.size(); ++i) {
        const QPointF a = chosen->points[i - 1].pos, b = chosen->points[i].pos;
        if (chosen->smooth && i + 1 < chosen->points.size())
            path.quadTo(b, (b + chosen->points[i + 1].pos) / 2);
        else
            path.lineTo(b);
        Q_UNUSED(a)
    }
    // Around the text's own origin, which is where the click was.
    const QString data = agent::writePath(path.translated(-at), 1);
    (line ? m_settings.curve : m_settings.shape) = data;
}

bool TextTool::writeText(const QString &text, const QPointF &stagePos)
{
    auto *doc = document();
    if (!doc || text.trimmed().isEmpty())
        return false;
    followLineAt(stagePos);
    QString error;
    if (!doc->canEditCurrentLayer(&error)) {
        showMessage(error);
        return false;
    }
    if (layoutText(text).isEmpty()) {
        showMessage(tr("The text has no visible shape."));
        return false;
    }
    if (const QString missing = lettering::missingGlyphs(text, m_settings.style()); !missing.isEmpty())
        showMessage(tr("The font has no letters for %1").arg(missing.left(20)), 5000);
    const auto origin = QTransform::fromTranslate(stagePos.x(), stagePos.y());
    const auto *cur = doc->currentLayer();
    const bool editable = m_settings.editable && !doc->editingMask() && !doc->hasSelection();
    // Create a fully populated vector layer in one undo step over bitmap artwork.
    if (editable && sel::currentArtMode(doc) == ArtMode::Bitmap && !doc->currentSubLayer()) {
        auto *parent = cur->parent;
        if (!parent)
            return false;
        bool ok = false;
        const auto placement = origin * parent->worldTransform(doc->currentFrame()).inverted(&ok);
        if (!ok)
            return false;
        auto layer = std::make_unique<Layer>(
            LayerType::Drawing, tr("Text — %1").arg(text.simplified().left(32)));
        layer->artMode[int(doc->currentArtLayer())] = ArtMode::Vector;
        Drawing d;
        d.name = QStringLiteral("1");
        d.layer(doc->currentArtLayer()).fills = regions(text, placement, doc->currentColor(), true);
        layer->drawings[d.name] = d;
        layer->resizeExposure(doc->scene().frameCount);
        layer->exposure[doc->currentFrame()] = d.name;
        return doc->insertLayer(
                   std::move(layer), parent->uid, cur->indexInParent(), tr("Add Text Layer"))
            != nullptr;
    }
    DrawingEdit edit(doc);
    if (!edit.begin(&error)) {
        showMessage(error);
        return false;
    }
    const auto placement = origin * edit.stageToLocal();
    if (edit.artMode() == ArtMode::Bitmap) {
        const auto parts = regions(text, placement, doc->currentColor(), false);
        for (const FillRegion &part : parts)
            paintops::paintPathIntoBitmap(edit.art(), part.path,
                doc->scene().palettes.colorOf(part.color), edit.maskInvertsPaint());
    } else {
        edit.art().fills += regions(text, placement, doc->currentColor(), editable);
    }
    edit.touch();
    edit.commit(tr("Text"));
    return true;
}

void TextTool::activate()
{
    if (!document())
        return;
    const auto over = [this]() {
        finishEditing(true);
        cancel();
    };
    connect(document(), &Document::currentArtLayerChanged, this, over);
    connect(document(), &Document::currentSubLayerChanged, this, [this, over]() {
        // Changing layer also leaves the sub-layer: that keeps the text for its own layer.
        if (document()->currentLayerUid() == (m_box ? m_live.place().layer : m_target.layer))
            over();
    });
    connect(document(), &Document::currentFrameChanged, this, [this]() { finishEditing(true); });
    connect(document(), &Document::editingMaskChanged, this, over);
    connect(document(), &Document::documentReset, this, &TextTool::cancel);
}

void TextTool::deactivate()
{
    finishEditing(true);
    if (document())
        document()->disconnect(this);
    commitEditor();
}

void TextTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton)
        return;
    m_drag = Drag::None;
    m_dragged = false;
    m_pressStage = e.stagePos;
    m_pressView = e.viewPos;
    m_offsetAtPress = m_offset;
    if (m_box) {
        if (onWidthHandle(e.viewPos)) {
            m_drag = Drag::Width;
            return;
        }
        const double room = m_settings.size * 0.25;
        if (editedBox().adjusted(-room, -room, room, room).contains(e.stagePos)) {
            m_drag = Drag::Text;
            return;
        }
        finishEditing(true);
        return;
    }
    if (m_editor) {
        // Clicking elsewhere commits the text being typed.
        commitEditor();
        return;
    }
    QString why;
    if (document() && !document()->canEditCurrentLayer(&why)) {
        showMessage(why);
        return;
    }
    if (!e.modifiers.testFlag(Qt::AltModifier) && editExisting(e))
        return;
    openEditor(e.viewPos, e.stagePos);
}

bool TextTool::editExisting(const ToolEvent &e)
{
    auto *doc = document();
    if (!doc || !canvas() || !doc->currentDrawing() || doc->editingMask() || doc->hasSelection()
        || sel::currentArtMode(doc) != ArtMode::Vector)
        return false;
    const ArtContent &art = sel::currentArt(doc, *doc->currentDrawing());
    const auto toStage = sel::currentLocalToStage(doc);
    const auto point = toStage.inverted().map(e.stagePos);
    QString item = lettering::hit(art, point);
    const FillRegion *found = nullptr;
    for (auto it = art.fills.crbegin(); item.isEmpty() && it != art.fills.crend(); ++it) {
        if (!lettering::balloonId(*it).isEmpty() || !it->textSource.contains("text"))
            continue;
        // A little room around the letters: a pen does not hit their edges.
        const double room = it->textSource.value("size").toDouble() * 0.25;
        if (it->path.boundingRect().adjusted(-room, -room, room, room).contains(point)) {
            item = QLatin1Char('t') + QString::number(it->uid, 36);
            found = &*it;
        }
    }
    if (item.isEmpty())
        return false;
    QString words;
    if (found) {
        m_settings = readSettings(found->textSource);
        m_width = found->textSource.value("width").toDouble();
        words = found->textSource.value("text").toString();
    } else {
        const auto b = lettering::balloonOf(art, item);
        if (!b)
            return false;
        QJsonObject source;
        lettering::writeStyle(b->style, source);
        m_settings = readSettings(source);
        if (b->edgeInk)
            m_settings.edgeColour = doc->scene().palettes.colorOf(b->edgeInk);
        m_width = 0;
        words = b->text;
    }
    if (!m_live.begin(doc, { doc->currentLayerUid(), doc->currentDrawing()->name, doc->currentArtLayer(),
            doc->currentSubLayer() }))
        return false;
    m_item = item;
    m_offset = m_offsetAtPress = {};
    m_drag = Drag::Text;
    m_box = new TextBox(canvas());
    m_box->setPlainText(words);
    m_box->selectAll();
    const QRectF box = editedBox();
    m_box->place(QRectF(canvas()->mapToView(box.topLeft()), canvas()->mapToView(box.bottomRight())).normalized());
    connect(m_box, &TextBox::done, this, &TextTool::finishEditing);
    connect(m_box, &QPlainTextEdit::textChanged, this, &TextTool::apply);
    m_box->show();
    m_box->setFocus();
    emit optionsChanged();
    requestRepaint();
    return true;
}

void TextTool::apply()
{
    if (!m_box || !m_live.isActive())
        return;
    const QString words = m_box->toPlainText().left(4000);
    const QPointF offset = m_offset;
    m_live.change([&](ArtContent &art) {
        const QTransform by = QTransform::fromTranslate(offset.x(), offset.y());
        QTransform placement;
        if (auto b = lettering::balloonOf(art, m_item, &placement)) {
            b->text = words;
            b->style = m_settings.style();
            if (m_settings.edge > 0)
                b->edgeInk = freeColor(m_settings.edgeColour);
            lettering::put(art, *b, placement * by);
            return;
        }
        for (qsizetype i = 0; i < art.fills.size(); ++i) {
            FillRegion &f = art.fills[i];
            if (QLatin1Char('t') + QString::number(f.uid, 36) != m_item)
                continue;
            const QTransform at = typeset::placement(f.textSource) * by;
            if (m_settings.edge > 0) {
                // It gets an outline: from now on it is two shapes.
                const auto parts = regions(words, at, f.color, true);
                if (parts.isEmpty())
                    return;
                art.fills.removeAt(i);
                for (qsizetype k = 0; k < parts.size(); ++k)
                    art.fills.insert(i + k, parts[k]);
                m_item = lettering::balloonId(parts.last());
                return;
            }
            const auto set = lettering::setType(words, m_settings.style(), nullptr, m_width);
            const QTransform placed = (m_width > 0 ? typeset::placement(f.textSource)
                                                   : lettering::anchored(f.textSource, m_settings.style(), set))
                * by;
            f.path = placed.map(set.letters);
            f.textSource = sourceFor(m_settings, words, placed);
            if (m_width > 0)
                f.textSource["width"] = m_width;
            return;
        }
    });
    requestRepaint();
}

void TextTool::finishEditing(bool keep)
{
    if (!m_box)
        return;
    TextBox *box = m_box;
    m_box = nullptr;
    const QString words = box->toPlainText();
    box->hide();
    box->deleteLater();
    m_drag = Drag::None;
    if (keep) {
        if (const QString missing = lettering::missingGlyphs(words, m_settings.style()); !missing.isEmpty())
            showMessage(tr("The font has no letters for %1").arg(missing.left(20)), 5000);
        m_live.commit(tr("Edit Text"));
    } else {
        m_live.cancel();
    }
    emit optionsChanged();
    if (canvas())
        canvas()->setFocus();
    requestRepaint();
}

QRectF TextTool::editedBox() const
{
    const ArtContent *art = document() && m_live.isActive() ? LiveEdit::artOf(*document(), m_live.place()) : nullptr;
    const Layer *layer = art ? document()->layer(m_live.place().layer) : nullptr;
    if (!layer)
        return {};
    const auto all = lettering::words(*art);
    for (const auto &w : all)
        if (w.id == m_item)
            return layer->worldTransform(document()->currentFrame()).mapRect(w.box);
    return {};
}

QPointF TextTool::widthHandle() const
{
    const QRectF box = editedBox();
    const ArtContent *art = box.isNull() ? nullptr : LiveEdit::artOf(*document(), m_live.place());
    if (!art)
        return {};
    const Layer *layer = document()->layer(m_live.place().layer);
    for (const FillRegion &f : art->fills)
        if (QLatin1Char('t') + QString::number(f.uid, 36) == m_item) {
            const QTransform at = typeset::placement(f.textSource)
                * layer->worldTransform(document()->currentFrame());
            if (m_width > 0)
                return at.map(QPointF(m_width, m_settings.size * 0.6));
        }
    return QPointF(box.right(), box.center().y());
}

bool TextTool::onWidthHandle(const QPointF &viewPos) const
{
    // Balloons have their own handles, and columns wrap only where asked.
    if (!m_box || !canvas() || !m_item.startsWith(QLatin1Char('t')) || m_settings.vertical || m_settings.ruby
        || editedBox().isNull())
        return false;
    return QLineF(canvas()->mapToView(widthHandle()), viewPos).length() <= 14;
}

void TextTool::move(const ToolEvent &e)
{
    if (m_drag == Drag::None || !m_box || !canvas())
        return;
    if (!m_dragged && QLineF(m_pressView, e.viewPos).length() < 5)
        return;
    m_dragged = true;
    const Layer *layer = document()->layer(m_live.place().layer);
    bool ok = false;
    const QTransform back = layer ? layer->worldTransform(document()->currentFrame()).inverted(&ok) : QTransform();
    if (!ok)
        return;
    if (m_drag == Drag::Text) {
        m_offset = m_offsetAtPress + back.map(e.stagePos) - back.map(m_pressStage);
    } else if (const ArtContent *art = LiveEdit::artOf(*document(), m_live.place())) {
        for (const FillRegion &f : art->fills)
            if (QLatin1Char('t') + QString::number(f.uid, 36) == m_item) {
                bool flat = false;
                const QTransform local = typeset::placement(f.textSource).inverted(&flat);
                if (flat)
                    m_width = std::max(m_settings.size, local.map(back.map(e.stagePos)).x());
            }
    }
    apply();
}

void TextTool::release(const ToolEvent &)
{
    const Drag drag = m_drag;
    m_drag = Drag::None;
    // A moved text is done; one that was only clicked stays open for typing.
    if (drag == Drag::Text && m_dragged)
        finishEditing(true);
}

void TextTool::openEditor(const QPointF &, const QPointF &stagePos)
{
    if (!canvas())
        return;
    m_anchorStage = stagePos;
    m_settings.curve.clear();
    m_settings.shape.clear();
    if (auto *doc = document()) {
        const Layer *l = doc->currentLayer();
        m_target = { doc->currentLayerUid(), doc->currentSubLayer(), doc->currentFrame(),
            l ? l->drawingNameAt(doc->currentFrame()) : QString() };
    }
    auto *ed = new QPlainTextEdit(canvas());
    m_editor = ed;
    ed->setFrameShape(QFrame::NoFrame);
    ed->setLineWrapMode(QPlainTextEdit::NoWrap);
    ed->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ed->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ed->document()->setDocumentMargin(2);
    ed->installEventFilter(this);
    ed->setPlaceholderText(tr("Type..."));
    styleEditor();
    connect(ed, &QPlainTextEdit::textChanged, this, [this]() {
        if (!m_editor)
            return;
        requestRepaint();
        if (canvas())
            fitEditor(*m_editor, *canvas(), canvas()->mapToView(m_anchorStage).toPoint(),
                m_settings.vertical || m_settings.ruby);
    });
    ed->show();
    ed->setFocus();
}

void TextTool::styleEditor()
{
    apply(); // Text that is there shows the change itself
    if (!m_editor)
        return;
    const double vs = canvas() ? canvas()->viewScale() : 1.0;
    const bool source = m_settings.vertical || m_settings.ruby;
    m_editor->setFont(font(source ? 16. : std::clamp(m_settings.size * vs, 8., 512.)));
    requestRepaint();
    QTextOption opt;
    opt.setAlignment(m_settings.align == 1
            ? Qt::AlignHCenter
            : (m_settings.align == 2 ? Qt::AlignRight : Qt::AlignLeft));
    m_editor->document()->setDefaultTextOption(opt);
    QColor c = QColor(Qt::black);
    if (document())
        c = document()->scene().palettes.colorOf(document()->currentColor());
    const ThemeColors &t = Theme::colors();
    QColor bg = t.pasteboard;
    bg.setAlpha(120);
    m_editor->setStyleSheet(QStringLiteral("QPlainTextEdit { background: rgba(%1,%2,%3,%4); "
                                           "color: %5; border: 1px dashed %6; }")
            .arg(bg.red())
            .arg(bg.green())
            .arg(bg.blue())
            .arg(bg.alpha())
            .arg(c.name())
            .arg(t.accent.name()));
    if (canvas())
        fitEditor(*m_editor, *canvas(), canvas()->mapToView(m_anchorStage).toPoint(), source);
}

void TextTool::commitEditor()
{
    if (!m_editor)
        return;
    const QString text = m_editor->toPlainText();
    const auto at = m_target;
    closeEditor();
    writeAtTarget(text, m_anchorStage, at);
}

bool TextTool::writeAtTarget(const QString &text, const QPointF &stagePos, const Target &at)
{
    auto *doc = document();
    if (!doc || text.trimmed().isEmpty())
        return false;
    const Layer *l = doc->scene().findLayer(at.layer);
    if (!l) {
        showMessage(tr("The layer of this text no longer exists."));
        return false;
    }
    const Uid layerBefore = doc->currentLayerUid();
    const Uid subBefore = doc->currentSubLayer();
    const int frameBefore = doc->currentFrame();
    int frame = at.frame;
    // The timing may have changed: follow the drawing that was being edited.
    if (!at.drawing.isEmpty() && l->drawingNameAt(frame) != at.drawing) {
        for (int i = 0; i < doc->scene().frameCount; ++i)
            if (l->drawingNameAt(i) == at.drawing) {
                frame = i;
                break;
            }
    }
    const bool sameCel = layerBefore == at.layer && subBefore == at.subLayer
        && (frameBefore == frame
            || (!at.drawing.isEmpty() && l->drawingNameAt(frameBefore) == at.drawing));
    if (sameCel)
        return writeText(text, stagePos);
    doc->setCurrentLayer(at.layer);
    doc->setCurrentSubLayer(at.subLayer);
    doc->setCurrentFrame(frame);
    const bool written = writeText(text, stagePos);
    doc->setCurrentLayer(layerBefore);
    doc->setCurrentSubLayer(subBefore);
    doc->setCurrentFrame(frameBefore);
    return written;
}

void TextTool::closeEditor()
{
    if (!m_editor)
        return;
    QPlainTextEdit *ed = m_editor.data();
    m_editor = nullptr;
    ed->removeEventFilter(this);
    ed->hide();
    ed->deleteLater();
    if (canvas())
        canvas()->setFocus();
}

void TextTool::cancel()
{
    m_drag = Drag::None;
    closeEditor();
    finishEditing(false);
}

bool TextTool::keyPress(QKeyEvent *e)
{
    if ((m_editor || m_box) && e->key() == Qt::Key_Escape) {
        cancel();
        return true;
    }
    return false;
}

bool TextTool::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_editor.data()) {
        if (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) {
            auto *ke = static_cast<QKeyEvent *>(event);
            const bool ctrlEnter = (ke->modifiers() & Qt::ControlModifier)
                && (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter);
            const bool esc = ke->key() == Qt::Key_Escape;
            if (ctrlEnter || esc) {
                if (event->type() == QEvent::ShortcutOverride) {
                    event->accept();
                    return true;
                }
                if (ctrlEnter)
                    commitEditor();
                else
                    closeEditor();
                return true;
            }
        }
    }
    return Tool::eventFilter(watched, event);
}

void TextTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (m_box) {
        const QRectF box = editedBox();
        if (box.isNull())
            return;
        const ThemeColors &t = Theme::colors();
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(t.accent, 1, Qt::DashLine));
        p.drawRect(QRectF(view.mapToView(box.topLeft()), view.mapToView(box.bottomRight())).normalized());
        if (m_item.startsWith(QLatin1Char('t')) && !m_settings.vertical && !m_settings.ruby) {
            p.setPen(QPen(t.accent, 1.5));
            p.setBrush(Qt::white);
            p.drawEllipse(view.mapToView(widthHandle()), 6, 6);
        }
        p.restore();
        return;
    }
    if (!m_editor)
        return;
    // Keep IME composition horizontal and show the actual typesetting on canvas.
    if (m_settings.vertical || m_settings.ruby) {
        p.save();
        const auto path = layoutText(m_editor->toPlainText());
        const auto placement = QTransform::fromTranslate(m_anchorStage.x(), m_anchorStage.y());
        p.fillPath((placement * view.stageToView()).map(path), Theme::colors().accent);
        p.restore();
    }
    // Anchor marker at the text origin.
    const QPointF v = view.stageToView().map(m_anchorStage);
    p.save();
    p.setPen(QPen(Theme::colors().accent, 1));
    p.drawLine(v - QPointF(5, 0), v + QPointF(5, 0));
    p.drawLine(v - QPointF(0, 5), v + QPointF(0, 5));
    p.restore();
}

QWidget *TextTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    f->addSection(tr("Text"));
    f->addCheck(tr("Keep editable"), m_settings.editable, [this](bool on) {
         m_settings.editable = on;
     })->setEnabled(!m_box);
    f->addCheck(tr("Vertical (right to left)"), m_settings.vertical, [this](bool on) {
        m_settings.vertical = on;
        styleEditor();
    });
    f->addCheck(tr("Ruby readings"), m_settings.ruby, [this](bool on) {
        m_settings.ruby = on;
        styleEditor();
    });
    f->addCheck(tr("Tate-chu-yoko (two digits)"), m_settings.combineDigits, [this](bool on) {
        m_settings.combineDigits = on;
        styleEditor();
    });
    f->addCheck(tr("Follow lines"), m_settings.follow, [this](bool on) { m_settings.follow = on; },
        tr("A click on a line writes along it; a click inside a closed line fills the shape."));
    f->addNote(tr("Ruby example: ｜東京《とうきょう》. Alt-click to start overlapping text. "
                  "Masks, selections and bitmap sub-layers use baked text."));
    f->addSection(tr("Font"));
    // The rows edit a style that lives as long as they do.
    auto style = std::make_shared<lettering::TextStyle>(m_settings.style());
    addLetterRows(*f, *style, [this, style](bool) {
        m_settings.family = style->family;
        m_settings.size = style->size;
        m_settings.bold = style->bold;
        m_settings.italic = style->italic;
        m_settings.align = style->align;
        m_settings.upper = style->upper;
        m_settings.lineSpacing = style->leading;
        m_settings.tracking = style->tracking;
        m_settings.edge = style->edge;
        m_settings.features = style->features;
        styleEditor();
    });
    if (m_settings.family.isEmpty())
        m_settings.family = style->family;
    f->addColor(tr("Letter outline colour"), m_settings.edgeColour, [this](const QColor &c) {
        m_settings.edgeColour = c;
        styleEditor();
    });
    f->addStretch();
    return f;
}

void TextTool::saveSettings(QSettings &s) const
{
    s.setValue("editable", m_settings.editable);
    s.setValue("vertical", m_settings.vertical);
    s.setValue("ruby", m_settings.ruby);
    s.setValue("combineDigits", m_settings.combineDigits);
    s.setValue("family", m_settings.family);
    s.setValue("size", m_settings.size);
    s.setValue("bold", m_settings.bold);
    s.setValue("italic", m_settings.italic);
    s.setValue("align", m_settings.align);
    s.setValue("lineSpacing", m_settings.lineSpacing);
    s.setValue("tracking", m_settings.tracking);
    s.setValue("upper", m_settings.upper);
    s.setValue("edge", m_settings.edge);
    s.setValue("edgeColour", m_settings.edgeColour.name(QColor::HexArgb));
    s.setValue("follow", m_settings.follow);
    s.setValue("features", m_settings.features);
}

void TextTool::loadSettings(QSettings &s)
{
    m_settings.editable = s.value("editable", true).toBool();
    m_settings.vertical = s.value("vertical", false).toBool();
    m_settings.ruby = s.value("ruby", false).toBool();
    m_settings.combineDigits = s.value("combineDigits", true).toBool();
    m_settings.family = s.value("family", m_settings.family).toString();
    m_settings.size = std::clamp(s.value("size", m_settings.size).toDouble(), 6.0, 400.0);
    m_settings.bold = s.value("bold", m_settings.bold).toBool();
    m_settings.italic = s.value("italic", m_settings.italic).toBool();
    m_settings.align = std::clamp(s.value("align", m_settings.align).toInt(), 0, 2);
    m_settings.lineSpacing
        = std::clamp(s.value("lineSpacing", m_settings.lineSpacing).toDouble(), 0.5, 3.0);
    m_settings.tracking = std::clamp(s.value("tracking", 0).toDouble(), -20.0, 100.0);
    m_settings.upper = s.value("upper", false).toBool();
    m_settings.edge = std::clamp(s.value("edge", 0).toDouble(), 0.0, 40.0);
    if (const QColor c(s.value("edgeColour").toString()); c.isValid())
        m_settings.edgeColour = c;
    m_settings.follow = s.value("follow", false).toBool();
    m_settings.features = s.value("features").toString();
}

} // namespace wp
