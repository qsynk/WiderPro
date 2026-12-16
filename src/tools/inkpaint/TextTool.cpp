#include "tools/inkpaint/TextTool.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "tools/ToolRegistry.h"
#include "tools/ToolSupport.h"
#include "tools/inkpaint/PaintOps.h"
#include "widgets/OptionsForm.h"

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QFontComboBox>
#include <QFontMetricsF>
#include <QKeyEvent>
#include <QPainter>
#include <QPlainTextEdit>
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

QPainterPath TextTool::layoutText(const QString &text) const
{
    QPainterPath path;
    path.setFillRule(Qt::WindingFill);
    // Lay out at 8x the size for sub-pixel accurate outlines, then scale back.
    const double k = 8.0;
    const QFont f = font(m_settings.size * k);
    const QFontMetricsF fm(f);
    const QStringList lines = text.split(QLatin1Char('\n'));
    const double lineHeight = fm.lineSpacing() * std::max(0.2, m_settings.lineSpacing);
    double width = 0;
    for (const QString &l : lines)
        width = std::max(width, fm.horizontalAdvance(l));
    for (int i = 0; i < lines.size(); ++i) {
        const double lw = fm.horizontalAdvance(lines[i]);
        double x = 0;
        if (m_settings.align == 1)
            x = (width - lw) / 2;
        else if (m_settings.align == 2)
            x = width - lw;
        path.addText(QPointF(x, fm.ascent() + i * lineHeight), f, lines[i]);
    }
    return QTransform::fromScale(1.0 / k, 1.0 / k).map(path);
}

bool TextTool::commitText(const QString &text, const QPointF &stagePos)
{
    Document *doc = document();
    if (!doc || text.trimmed().isEmpty())
        return false;
    DrawingEdit edit(doc);
    QString error;
    if (!edit.begin(&error)) {
        showMessage(error);
        return false;
    }
    QPainterPath stagePath = layoutText(text);
    stagePath.translate(stagePos);
    const QPainterPath local = edit.stageToLocal().map(stagePath);
    if (local.isEmpty()) {
        edit.cancel();
        showMessage(tr("The text has no visible shape."));
        return false;
    }
    if (edit.artMode() == ArtMode::Bitmap) {
        paintops::paintPathIntoBitmap(
            edit.art(), local, doc->scene().palettes.colorOf(doc->currentColor()),
            edit.maskInvertsPaint());
    } else {
        FillRegion f;
        f.uid = newUid();
        f.path = local;
        f.color = doc->currentColor();
        edit.art().fills.push_back(f);
    }
    edit.touch();
    edit.commit(tr("Text"));
    return true;
}

void TextTool::activate() { }

void TextTool::deactivate()
{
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
    openEditor(e.viewPos, e.stagePos);
}

void TextTool::openEditor(const QPointF &viewPos, const QPointF &stagePos)
{
    if (!canvas())
        return;
    m_anchorStage = stagePos;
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
    ed->move(viewPos.toPoint() - QPoint(2, 2));
    ed->resize(160, 40);
    connect(ed, &QPlainTextEdit::textChanged, this, [this]() {
        if (!m_editor)
            return;
        const QSizeF s = m_editor->document()->documentLayout()->documentSize();
        m_editor->resize(int(std::max(120.0, s.width() + 24)), int(std::max(30.0, s.height() + 8)));
    });
    ed->show();
    ed->setFocus();
}

void TextTool::styleEditor()
{
    if (!m_editor)
        return;
    const double vs = canvas() ? canvas()->viewScale() : 1.0;
    m_editor->setFont(font(std::max(8.0, m_settings.size * vs)));
    QTextOption opt;
    opt.setAlignment(m_settings.align == 1 ? Qt::AlignHCenter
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
}

void TextTool::commitEditor()
{
    if (!m_editor)
        return;
    const QString text = m_editor->toPlainText();
    closeEditor();
    commitText(text, m_anchorStage);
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
        [this](double v) { m_settings.lineSpacing = v / 100.0; }, tr(" %"));
    f->addStretch();
    return f;
}

void TextTool::saveSettings(QSettings &s) const
{
    s.setValue("family", m_settings.family);
    s.setValue("size", m_settings.size);
    s.setValue("bold", m_settings.bold);
    s.setValue("italic", m_settings.italic);
    s.setValue("align", m_settings.align);
    s.setValue("lineSpacing", m_settings.lineSpacing);
}

void TextTool::loadSettings(QSettings &s)
{
    m_settings.family = s.value("family", m_settings.family).toString();
    m_settings.size = std::clamp(s.value("size", m_settings.size).toDouble(), 6.0, 400.0);
    m_settings.bold = s.value("bold", m_settings.bold).toBool();
    m_settings.italic = s.value("italic", m_settings.italic).toBool();
    m_settings.align = std::clamp(s.value("align", m_settings.align).toInt(), 0, 2);
    m_settings.lineSpacing = std::clamp(s.value("lineSpacing", m_settings.lineSpacing).toDouble(), 0.5, 3.0);
}

} // namespace wp
