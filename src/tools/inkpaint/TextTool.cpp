#include "tools/inkpaint/TextTool.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/TextSource.h"
#include "tools/ToolRegistry.h"
#include "tools/ToolSupport.h"
#include "tools/inkpaint/PaintOps.h"
#include "tools/select/SelectionSupport.h"
#include "widgets/OptionsForm.h"

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QCheckBox>
#include <QFontComboBox>
#include <QFontMetricsF>
#include <QKeyEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QTextBoundaryFinder>
#include <QTextDocument>
#include <QTextOption>

#include <algorithm>
#include <cmath>

namespace wp {

WP_REGISTER_TOOL(TextTool)

TextTool::~TextTool()
{
    if (m_editor)
        delete m_editor.data();
}

QFont TextTool::font(double pixelSize) const
{
    QFont f = m_settings.family.isEmpty() ? QApplication::font() : QFont(m_settings.family);
    f.setPixelSize(std::max(1, int(std::lround(pixelSize))));
    f.setBold(m_settings.bold);
    f.setItalic(m_settings.italic);
    return f;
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
        QJsonObject obj { { "text", text }, { "family", s.family }, { "size", s.size },
            { "bold", s.bold }, { "italic", s.italic }, { "align", s.align },
            { "spacing", s.lineSpacing }, { "vertical", s.vertical }, { "ruby", s.ruby },
            { "combineDigits", s.combineDigits } };
        typeset::setPlacement(obj, placement);
        return obj;
    }

    Settings readSettings(const QJsonObject &obj)
    {
        Settings s;
        s.family = obj.value("family").toString();
        s.size = std::clamp(obj.value("size").toDouble(48), 6., 400.);
        s.bold = obj.value("bold").toBool();
        s.italic = obj.value("italic").toBool();
        s.align = std::clamp(obj.value("align").toInt(), 0, 2);
        s.lineSpacing = std::clamp(obj.value("spacing").toDouble(1.), .5, 3.);
        s.vertical = obj.value("vertical").toBool();
        s.ruby = obj.value("ruby").toBool();
        s.combineDigits = obj.value("combineDigits").toBool(true);
        return s;
    }

    // One grapheme occupies one vertical cell. A short number is typeset
    // horizontally in that cell (tate-chu-yoko).
    double verticalRun(QPainterPath &out, const QString &str, const QFont &font, bool combine)
    {
        const double em = font.pixelSize();
        QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, str);
        double y = 0;
        for (qsizetype start = 0; start < str.size();) {
            qsizetype end = finder.toNextBoundary();
            if (end <= start)
                break;
            auto digit = [&](qsizetype i) {
                return i >= 0 && i < str.size() && str[i] >= QLatin1Char('0')
                    && str[i] <= QLatin1Char('9');
            };
            if (combine && end == start + 1 && !digit(start - 1) && digit(start) && digit(end)
                && !digit(end + 1)) {
                ++end;
                finder.setPosition(end);
            }
            QPainterPath glyph;
            glyph.addText(QPointF(), font, str.mid(start, end - start));
            const auto bounds = glyph.boundingRect();
            if (!bounds.isEmpty()) {
                const double fit = std::min(1., em / std::max(bounds.width(), bounds.height()));
                QTransform t;
                t.translate(em / 2, y + em / 2);
                t.scale(fit, fit);
                t.translate(-bounds.center().x(), -bounds.center().y());
                out.addPath(t.map(glyph));
            }
            y += em;
            start = end;
        }
        return y;
    }
}

QPainterPath TextTool::layoutText(const QString &text) const
{
    QPainterPath path;
    path.setFillRule(Qt::WindingFill);
    const double k = 8.;
    const QFont f = font(m_settings.size * k);
    QFont small = f;
    small.setPixelSize(f.pixelSize() / 2);
    const QFontMetricsF fm(f);
    const auto lines = text.split(QLatin1Char('\n'));
    const bool vertical = m_settings.vertical;
    const double em = f.pixelSize();
    // Aozora-style ruby syntax: ｜漢字《かんじ》. Malformed and disabled
    // markup is retained literally.
    static const QRegularExpression ruby(QStringLiteral("[｜|]([^｜|《》]+)《([^《》]+)》"));
    const bool readings = m_settings.ruby && ruby.match(text).hasMatch();
    const double gap
        = (vertical ? em : fm.lineSpacing()) * m_settings.lineSpacing + (readings ? em * .6 : 0);
    QVector<QPair<QPainterPath, double>> runs;
    double longest = 0;
    for (const auto &line : lines) {
        QPainterPath run;
        double pos = 0;
        auto append = [&](const QString &base, const QString &reading) {
            if (base.isEmpty())
                return;
            auto shape = [&](QPainterPath &out, const QString &str, const QFont &face) {
                if (str.isEmpty())
                    return 0.;
                if (vertical)
                    return verticalRun(out, str, face, m_settings.combineDigits);
                const QFontMetricsF metrics(face);
                out.addText(QPointF(0, metrics.ascent()), face, str);
                return double(metrics.horizontalAdvance(str));
            };
            QPainterPath body, note;
            const double length = shape(body, base, f);
            const double extra = shape(note, reading, small);
            const double span = std::max(length, extra);
            const double a = pos + (span - length) / 2;
            const double b = pos + (span - extra) / 2;
            body.translate(vertical ? QPointF(0, a) : QPointF(a, readings ? em * .6 : 0));
            note.translate(vertical ? QPointF(em, b) : QPointF(b, 0));
            run.addPath(body);
            run.addPath(note);
            pos += span;
        };
        qsizetype last = 0;
        if (readings) {
            auto matches = ruby.globalMatch(line);
            while (matches.hasNext()) {
                const auto match = matches.next();
                append(line.mid(last, match.capturedStart() - last), { });
                append(match.captured(1), match.captured(2));
                last = match.capturedEnd();
            }
        }
        append(line.mid(last), { });
        runs.append(qMakePair(run, pos));
        longest = std::max(longest, pos);
    }
    for (int i = 0; i < runs.size(); ++i) {
        const double align = (longest - runs[i].second) * m_settings.align / 2.;
        const QPointF origin
            = vertical ? QPointF((runs.size() - 1 - i) * gap, align) : QPointF(align, i * gap);
        path.addPath(runs[i].first.translated(origin));
    }
    return QTransform::fromScale(1. / k, 1. / k).map(path);
}

bool TextTool::commitText(const QString &text, const QPointF &stagePos)
{
    return writeText(text, stagePos, 0);
}

bool TextTool::writeText(const QString &text, const QPointF &stagePos, Uid target)
{
    auto *doc = document();
    if (!doc || text.trimmed().isEmpty())
        return false;
    QString error;
    if (!doc->canEditCurrentLayer(&error)) {
        showMessage(error);
        return false;
    }
    const auto layout = layoutText(text);
    if (layout.isEmpty()) {
        showMessage(tr("The text has no visible shape."));
        return false;
    }
    const auto origin = QTransform::fromTranslate(stagePos.x(), stagePos.y());
    const auto *cur = doc->currentLayer();
    const bool editable = m_settings.editable && !doc->editingMask() && !doc->hasSelection();
    if (target && (!editable || sel::currentArtMode(doc) != ArtMode::Vector)) {
        showMessage(tr("Clear the selection and use editable text to revise this object."));
        return false;
    }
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
        FillRegion letters;
        letters.uid = newUid();
        letters.path = placement.map(layout);
        letters.color = doc->currentColor();
        letters.textSource = sourceFor(m_settings, text, placement);
        d.layer(doc->currentArtLayer()).fills.append(letters);
        layer->drawings[d.name] = d;
        layer->resizeExposure(doc->scene().frameCount);
        layer->exposure[doc->currentFrame()] = d.name;
        return doc->insertLayer(
                   std::move(layer), parent->uid, cur->indexInParent(), tr("Add Text Layer"))
            != nullptr;
    }
    DrawingEdit edit(doc);
    if (!edit.begin(&error, !target)) {
        showMessage(error);
        return false;
    }
    const auto placement = origin * edit.stageToLocal();
    if (target) {
        auto &fills = edit.art().fills;
        const auto it = std::find_if(
            fills.begin(), fills.end(), [=](const auto &f) { return f.uid == target; });
        if (it == fills.end() || it->textSource.isEmpty()) {
            edit.cancel();
            return false;
        }
        const auto old = typeset::placement(it->textSource);
        it->path = old.map(layout);
        it->textSource = sourceFor(m_settings, text, old);
    } else if (edit.artMode() == ArtMode::Bitmap) {
        paintops::paintPathIntoBitmap(edit.art(), placement.map(layout),
            doc->scene().palettes.colorOf(doc->currentColor()), edit.maskInvertsPaint());
    } else {
        FillRegion fill;
        fill.uid = newUid();
        fill.path = placement.map(layout);
        fill.color = doc->currentColor();
        if (editable)
            fill.textSource = sourceFor(m_settings, text, placement);
        edit.art().fills.push_back(fill);
    }
    edit.touch();
    edit.commit(target ? tr("Edit Text") : tr("Text"));
    return true;
}

void TextTool::activate()
{
    if (!document())
        return;
    connect(document(), &Document::currentArtLayerChanged, this, &TextTool::cancel);
    connect(document(), &Document::currentSubLayerChanged, this, [this]() {
        // Changing layer also leaves the sub-layer: that keeps the text for its own layer.
        if (m_editor && document()->currentLayerUid() == m_target.layer)
            cancel();
    });
    connect(document(), &Document::editingMaskChanged, this, &TextTool::cancel);
    connect(document(), &Document::documentReset, this, &TextTool::cancel);
}

void TextTool::deactivate()
{
    if (document())
        document()->disconnect(this);
    commitEditor();
}

void TextTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton)
        return;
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
    m_editFill = 0;
    auto *doc = document();
    if (doc && canvas() && doc->currentDrawing() && !doc->editingMask() && !doc->hasSelection()
        && !e.modifiers.testFlag(Qt::AltModifier) && sel::currentArtMode(doc) == ArtMode::Vector) {
        const auto &fills = sel::currentArt(doc, *doc->currentDrawing()).fills;
        const auto toStage = sel::currentLocalToStage(doc);
        const auto point = toStage.inverted().map(e.stagePos);
        for (auto it = fills.crbegin(); it != fills.crend(); ++it) {
            if (it->textSource.isEmpty() || !it->path.boundingRect().contains(point))
                continue;
            m_editFill = it->uid;
            m_settings = readSettings(it->textSource);
            const auto text = it->textSource.value("text").toString();
            const auto anchor = toStage.map(typeset::placement(it->textSource).map(QPointF()));
            openEditor(canvas()->mapToView(anchor), anchor);
            m_editor->setPlainText(text);
            m_editor->selectAll();
            emit optionsChanged();
            return;
        }
    }
    openEditor(e.viewPos, e.stagePos);
}

void TextTool::openEditor(const QPointF &, const QPointF &stagePos)
{
    if (!canvas())
        return;
    m_anchorStage = stagePos;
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
    const auto fill = m_editFill;
    const auto at = m_target;
    closeEditor();
    writeAtTarget(text, m_anchorStage, fill, at);
}

bool TextTool::writeAtTarget(
    const QString &text, const QPointF &stagePos, Uid fill, const Target &at)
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
        return writeText(text, stagePos, fill);
    doc->setCurrentLayer(at.layer);
    doc->setCurrentSubLayer(at.subLayer);
    doc->setCurrentFrame(frame);
    const bool written = writeText(text, stagePos, fill);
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
    m_editFill = 0;
    emit optionsChanged();
    ed->removeEventFilter(this);
    ed->hide();
    ed->deleteLater();
    if (canvas())
        canvas()->setFocus();
}

void TextTool::cancel()
{
    closeEditor();
}

bool TextTool::keyPress(QKeyEvent *e)
{
    if (m_editor && e->key() == Qt::Key_Escape) {
        closeEditor();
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
    if (!m_editor)
        return;
    // Keep IME composition horizontal and show the actual typesetting on canvas.
    if (m_settings.vertical || m_settings.ruby) {
        p.save();
        const auto path = layoutText(m_editor->toPlainText());
        auto placement = QTransform::fromTranslate(m_anchorStage.x(), m_anchorStage.y());
        if (m_editFill && document()->currentDrawing()) {
            const auto &art = sel::currentArt(document(), *document()->currentDrawing());
            for (const auto &fill : art.fills)
                if (fill.uid == m_editFill)
                    placement = typeset::placement(fill.textSource)
                        * sel::currentLocalToStage(document());
        }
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
     })->setEnabled(!m_editFill);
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
    f->addNote(tr("Ruby example: ｜東京《とうきょう》. Alt-click to start overlapping text. "
                  "Masks, selections and bitmap sub-layers use baked text."));
    f->addSection(tr("Font"));
    auto *combo = new QFontComboBox;
    if (!m_settings.family.isEmpty())
        combo->setCurrentFont(QFont(m_settings.family));
    else
        m_settings.family = combo->currentFont().family();
    connect(combo, &QFontComboBox::currentFontChanged, this, [this](const QFont &fnt) {
        m_settings.family = fnt.family();
        styleEditor();
    });
    f->addWidget(tr("Family"), combo);
    f->addSlider(
        tr("Size"), 6, 400, m_settings.size, 0,
        [this](double v) {
            m_settings.size = v;
            styleEditor();
        },
        tr(" px"));
    f->addCheck(tr("Bold"), m_settings.bold, [this](bool v) {
        m_settings.bold = v;
        styleEditor();
    });
    f->addCheck(tr("Italic"), m_settings.italic, [this](bool v) {
        m_settings.italic = v;
        styleEditor();
    });
    f->addButtonRow(
        tr("Align"), { tr("Left"), tr("Centre"), tr("Right") }, m_settings.align, [this](int i) {
            m_settings.align = i;
            styleEditor();
        });
    f->addSlider(
        tr("Line spacing"), 50, 300, m_settings.lineSpacing * 100, 0,
        [this](double v) {
            m_settings.lineSpacing = v / 100.0;
            requestRepaint();
        },
        tr(" %"));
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
}

} // namespace wp
