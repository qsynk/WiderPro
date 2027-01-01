#include "tools/lettering/BalloonTool.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "lettering/Lettering.h"
#include "tools/ToolRegistry.h"
#include "tools/ToolSupport.h"
#include "tools/lettering/LetterOptions.h"
#include "tools/lettering/TextBox.h"
#include "tools/select/SelectionSupport.h"
#include "widgets/OptionsForm.h"
#include "widgets/kit/InlineEdit.h"

#include <QApplication>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLineF>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace wp {

WP_REGISTER_TOOL(BalloonTool)

using lettering::Balloon;
using lettering::Shape;

BalloonTool::BalloonTool()
    : m_look(lettering::plainLook())
{
    m_slider.setSingleShot(true);
    m_slider.setInterval(1200);
    connect(&m_slider, &QTimer::timeout, this, &BalloonTool::endSlider);
    connect(&m_live, &LiveEdit::abandoned, this, [this]() {
        m_slider.stop();
        m_grab = {};
        if (m_box) {
            m_box->hide();
            m_box->deleteLater();
            m_box = nullptr;
        }
        requestRepaint();
    });
}

BalloonTool::~BalloonTool()
{
    delete m_box.data();
}

void BalloonTool::activate()
{
    if (!document())
        return;
    const auto over = [this]() {
        finishText(true);
        deselect();
    };
    connect(document(), &Document::currentFrameChanged, this, over);
    connect(document(), &Document::currentLayerChanged, this, [this, over](Uid layer) {
        if (layer != m_selected.layer)
            over();
    });
    connect(document(), &Document::projectReplaced, this, [this]() {
        m_selected = {};
        emit optionsChanged();
    });
    connect(document(), &Document::drawingChanged, this, [this]() { requestRepaint(); });
}

void BalloonTool::deactivate()
{
    finishText(true);
    endSlider();
    if (document())
        document()->disconnect(this);
    m_selected = {};
}

QTransform BalloonTool::toStage(const Selected &s) const
{
    const Layer *l = document() ? document()->layer(s.layer) : nullptr;
    return l ? l->worldTransform(document()->currentFrame()) : QTransform();
}

bool BalloonTool::usable() const
{
    const Document *doc = document();
    if (!doc || m_selected.id.isEmpty())
        return false;
    const Layer *l = doc->layer(m_selected.layer);
    return l && doc->currentLayerUid() == m_selected.layer && !l->isEffectivelyLocked()
        && l->isEffectivelyVisible() && l->drawingNameAt(doc->currentFrame()) == m_selected.drawing;
}

std::optional<Balloon> BalloonTool::selectedBalloon(QTransform *placement) const
{
    if (!usable())
        return std::nullopt;
    const ArtContent *art = LiveEdit::artOf(*document(), m_selected);
    return art ? lettering::balloonOf(*art, m_selected.id, placement) : std::nullopt;
}

BalloonTool::Selected BalloonTool::find(const QPointF &stagePos) const
{
    const Document *doc = document();
    if (!doc)
        return {};
    const int frame = doc->currentFrame();
    QVector<const Layer *> layers;
    if (const Layer *current = doc->currentLayer())
        layers << current;
    for (const Layer *l : doc->scene().layersInOrder())
        if (l->uid != doc->currentLayerUid())
            layers << l;
    for (const Layer *l : std::as_const(layers)) {
        if (!l->isDrawingLayer() || l->isEffectivelyLocked() || !l->isEffectivelyVisible())
            continue;
        const Drawing *d = l->drawingAt(frame);
        bool ok = false;
        const QPointF local = l->worldTransform(frame).inverted(&ok).map(stagePos);
        if (!d || !ok)
            continue;
        for (int i = kArtLayerCount; i-- > 0;) {
            const QString id = lettering::hit(d->art[size_t(i)], local);
            if (!id.isEmpty())
                return { { l->uid, d->name, ArtLayer(i), 0 }, id };
        }
    }
    return {};
}

// The style a balloon looks like, or "".
static QString styleOf(const Balloon &b)
{
    const auto all = lettering::styles();
    for (const lettering::NamedStyle &style : all) {
        Balloon like = lettering::styled(b, style.look);
        if (style.look.style.family.isEmpty())
            like.style.family = b.style.family;
        like.tails = b.tails;
        if (lettering::toJson(like) == lettering::toJson(b))
            return style.id;
    }
    return {};
}

void BalloonTool::select(const Selected &s)
{
    endSlider();
    Document *doc = document();
    const bool same = s.id == m_selected.id && s.layer == m_selected.layer;
    m_selected = s;
    if (!s.id.isEmpty() && doc) {
        if (doc->currentLayerUid() != s.layer)
            doc->setCurrentLayer(s.layer);
        doc->setCurrentArtLayer(s.art);
        if (const auto b = selectedBalloon())
            m_look = *b;
    }
    if (!same) {
        m_style = styleOf(m_look);
        emit optionsChanged();
    }
    requestRepaint();
}

void BalloonTool::deselect()
{
    if (m_selected.id.isEmpty())
        return;
    m_selected = {};
    emit optionsChanged();
    requestRepaint();
}

QVector<BalloonTool::Handle> BalloonTool::handles() const
{
    QVector<Handle> out;
    QTransform placement;
    const auto b = selectedBalloon(&placement);
    if (!b)
        return out;
    const QTransform t = placement * toStage(m_selected);
    QSizeF size;
    double text = 0;
    lettering::fitted(*b, &size, &text);
    const double a = size.width() / 2, h = size.height() / 2;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
            if (x || y)
                out << Handle { Grab::Resize, 0, x, y, t.map(QPointF(x * a, y * h)) };
    for (int i = 0; i < b->tails.size(); ++i) {
        const lettering::Tail &tail = b->tails[i];
        const QPointF tip = tail.tip;
        const double length = std::hypot(tip.x(), tip.y());
        const QPointF aside = length > 0 ? QPointF(-tip.y(), tip.x()) / length : QPointF(1, 0);
        // Between the outline and the tip, where the tail swings.
        out << Handle { Grab::Bend, i, 0, 0, t.map(tip * 0.72 + aside * (tail.bend * 0.5)) };
        out << Handle { Grab::Tip, i, 0, 0, t.map(tip) };
    }
    return out;
}

BalloonTool::Handle BalloonTool::handleAt(const QPointF &viewPos) const
{
    Handle best;
    if (!canvas())
        return best;
    double nearest = kit::px(12); // Handles are twice that across
    const auto all = handles();
    for (const Handle &h : all) {
        const double d = QLineF(canvas()->mapToView(h.at), viewPos).length();
        if (d <= nearest) {
            nearest = d;
            best = h;
        }
    }
    return best;
}

void BalloonTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton || !document())
        return;
    endSlider();
    m_dragged = false;
    m_copy = e.modifiers.testFlag(Qt::AltModifier);
    m_pressStage = m_nowStage = e.stagePos;
    m_pressView = e.viewPos;
    m_grab = {};
    const bool typing = !m_box.isNull();
    if (typing)
        finishText(true);
    if (const Handle h = handleAt(e.viewPos); h.grab != Grab::None) {
        m_grab = h;
        return;
    }
    const Selected hit = find(e.stagePos);
    m_hint = m_selected.id.isEmpty() && !typing; // A click that only lets go says nothing
    // A second tap soon after is a double click: a pen sends no other sign.
    m_again = !hit.id.isEmpty() && hit.id == m_selected.id && e.timestampMs > 0 && m_tapped > 0
        && e.timestampMs - m_tapped < QApplication::doubleClickInterval();
    m_tapped = e.timestampMs;
    if (!hit.id.isEmpty()) {
        select(hit);
        m_grab.grab = Grab::Move;
        return;
    }
    if (!m_selected.id.isEmpty()) {
        deselect();
        // A click beside the words only ends typing.
        if (typing)
            return;
    } else if (typing) {
        return;
    }
    m_grab.grab = Grab::New;
}

void BalloonTool::move(const ToolEvent &e)
{
    if (m_grab.grab == Grab::None || !canvas())
        return;
    m_nowStage = e.stagePos;
    if (!m_dragged && QLineF(m_pressView, e.viewPos).length() < 5)
        return;
    const bool first = !m_dragged;
    m_dragged = true;
    if (m_grab.grab == Grab::New) {
        requestRepaint();
        return;
    }
    if (first && (!usable() || !m_live.begin(document(), m_selected))) {
        m_grab = {};
        return;
    }
    drag(e);
}

void BalloonTool::drag(const ToolEvent &e)
{
    bool ok = false;
    const QTransform back = toStage(m_selected).inverted(&ok);
    if (!ok)
        return;
    const QPointF from = back.map(m_pressStage), to = back.map(e.stagePos);
    const Handle grab = m_grab;
    const bool copy = m_copy;
    const bool even = e.modifiers.testFlag(Qt::ShiftModifier);
    m_live.change([&](ArtContent &art) {
        QTransform placement;
        auto b = lettering::balloonOf(art, m_selected.id, &placement);
        if (!b)
            return;
        bool flat = false;
        const QTransform local = placement.inverted(&flat);
        if (!flat)
            return;
        if (grab.grab == Grab::Move) {
            const QTransform by = QTransform::fromTranslate(to.x() - from.x(), to.y() - from.y());
            if (copy) {
                lettering::duplicate(art, m_selected.id, by);
                return;
            }
            lettering::put(art, *b, placement * by);
            return;
        }
        const QPointF at = local.map(to);
        if (grab.grab == Grab::Tip) {
            b->tails[grab.tail].tip = at;
        } else if (grab.grab == Grab::Bend) {
            lettering::Tail &tail = b->tails[grab.tail];
            const double length = std::max(1.0, std::hypot(tail.tip.x(), tail.tip.y()));
            const QPointF aside = QPointF(-tail.tip.y(), tail.tip.x()) / length;
            const QPointF off = at - tail.tip * 0.72;
            tail.bend = std::clamp(2 * (off.x() * aside.x() + off.y() * aside.y()), -length, length);
        } else {
            QSizeF size;
            double text = 0;
            lettering::fitted(*b, &size, &text);
            QRectF box(-size.width() / 2, -size.height() / 2, size.width(), size.height());
            // The opposite side stays where it is.
            if (grab.x < 0)
                box.setLeft(std::min(at.x(), box.right() - 24));
            if (grab.x > 0)
                box.setRight(std::max(at.x(), box.left() + 24));
            if (grab.y < 0)
                box.setTop(std::min(at.y(), box.bottom() - 24));
            if (grab.y > 0)
                box.setBottom(std::max(at.y(), box.top() + 24));
            if (even && grab.x && grab.y) {
                const double ratio = size.height() / size.width();
                const double height = box.width() * ratio;
                if (grab.y < 0)
                    box.setTop(box.bottom() - height);
                else
                    box.setBottom(box.top() + height);
            }
            const QPointF shift = box.center();
            b->size = box.size();
            for (lettering::Tail &tail : b->tails)
                tail.tip -= shift; // The tips stay
            placement = QTransform::fromTranslate(shift.x(), shift.y()) * placement;
        }
        lettering::put(art, *b, placement);
    });
    requestRepaint();
}

void BalloonTool::release(const ToolEvent &e)
{
    const Handle grab = m_grab;
    m_grab = {};
    // The release after a double click must not end the typing it started.
    if (grab.grab == Grab::None)
        return;
    if (m_again && !m_dragged && grab.grab == Grab::Move) {
        m_again = false;
        editText();
        return;
    }
    if (grab.grab == Grab::New) {
        if (m_dragged)
            create(QRectF(m_pressStage, e.stagePos).normalized());
        else if (m_hint)
            showMessage(tr("Drag to make a balloon."));
    } else if (m_live.isActive()) {
        const bool copied = grab.grab == Grab::Move && m_copy;
        m_live.commit(copied ? tr("Copy Balloon")
                : grab.grab == Grab::Move ? tr("Move Balloon")
                                          : tr("Shape Balloon"));
        if (copied) {
            if (const ArtContent *art = LiveEdit::artOf(*document(), m_selected)) {
                const QStringList all = lettering::balloons(*art);
                if (!all.isEmpty())
                    m_selected.id = all.last();
            }
        }
        if (const auto b = selectedBalloon())
            m_look = *b;
        emit optionsChanged();
    }
    m_dragged = false;
    requestRepaint();
}

void BalloonTool::create(const QRectF &stageBox)
{
    Document *doc = document();
    if (!doc || stageBox.width() < 8 || stageBox.height() < 8)
        return;
    Balloon b = m_look;
    b.id = lettering::newId();
    b.link.clear();
    b.text.clear();
    const bool macro = lettering::needsLetteringLayer(*doc);
    if (macro)
        doc->beginMacro(tr("Balloon"));
    QString why;
    const Uid layer = lettering::useLetteringLayer(*doc, &why);
    DrawingEdit edit(doc);
    if (!layer || !edit.begin(&why)) {
        if (macro)
            doc->endMacro();
        showMessage(why);
        return;
    }
    const QRectF box = edit.stageToLocal().mapRect(stageBox);
    b.size = { std::max(24.0, box.width()), std::max(24.0, box.height()) };
    b.tails = lettering::startTails(b.shape, b.size);
    lettering::put(edit.art(), b, QTransform::fromTranslate(box.center().x(), box.center().y()));
    edit.touch();
    Selected s;
    s.layer = layer;
    s.art = doc->currentArtLayer();
    s.subLayer = doc->currentSubLayer();
    s.drawing = edit.drawing()->name;
    s.id = b.id;
    edit.commit(tr("Balloon"));
    if (macro)
        doc->endMacro();
    select(s);
    editText();
}

QRectF BalloonTool::viewBounds() const
{
    const ArtContent *art = document() ? LiveEdit::artOf(*document(), m_selected) : nullptr;
    if (!art || !canvas())
        return {};
    const QRectF stage = toStage(m_selected).mapRect(lettering::bounds(*art, m_selected.id));
    return QRectF(canvas()->mapToView(stage.topLeft()), canvas()->mapToView(stage.bottomRight())).normalized();
}

void BalloonTool::editText()
{
    const auto b = selectedBalloon();
    if (!b || !canvas() || m_box || !m_live.begin(document(), m_selected))
        return;
    m_box = new TextBox(canvas());
    m_box->setPlainText(b->text);
    m_box->selectAll();
    m_box->place(viewBounds());
    connect(m_box, &TextBox::done, this, &BalloonTool::finishText);
    connect(m_box, &QPlainTextEdit::textChanged, this, [this]() {
        if (!m_box)
            return;
        const QString text = m_box->toPlainText().left(4000);
        m_live.change([&](ArtContent &art) { lettering::setWords(art, m_selected.id, text); });
        m_box->place(viewBounds());
        requestRepaint();
    });
    m_box->show();
    m_box->setFocus();
}

void BalloonTool::finishText(bool keep)
{
    if (!m_box)
        return;
    TextBox *box = m_box;
    m_box = nullptr;
    const QString text = box->toPlainText();
    box->hide();
    box->deleteLater();
    if (keep) {
        if (const auto b = selectedBalloon()) {
            QSizeF size;
            double at = 0;
            lettering::fitted(*b, &size, &at);
            const lettering::Region region = lettering::textRegion(*b, size);
            lettering::TextStyle style = b->style;
            style.size = at;
            const QString missing = lettering::missingGlyphs(text, style);
            if (!missing.isEmpty())
                showMessage(tr("The font has no letters for %1").arg(missing.left(20)), 5000);
            else if (!lettering::fits(text, style, region))
                showMessage(tr("The words do not fit into the balloon."), 4000);
        }
        m_live.commit(tr("Balloon Text"));
    } else {
        m_live.cancel();
    }
    if (canvas())
        canvas()->setFocus();
    requestRepaint();
}

void BalloonTool::doubleClick(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton)
        return;
    const Selected hit = find(e.stagePos);
    if (hit.id.isEmpty())
        return;
    if (m_live.isActive() && !m_box)
        m_live.cancel();
    m_grab = {};
    select(hit);
    editText();
}

void BalloonTool::report(const lettering::Made &made)
{
    if (!made.missing.isEmpty())
        showMessage(tr("The font has no letters for %1").arg(made.missing.left(20)), 5000);
    else if (made.overflow)
        showMessage(tr("The words do not fit into the balloon."), 4000);
}

void BalloonTool::modify(
    const QString &text, const std::function<void(ArtContent &, Balloon &, QTransform &)> &change)
{
    if (!selectedBalloon())
        return;
    endSlider();
    if (!m_box && !m_live.begin(document(), m_selected))
        return;
    m_live.change([&](ArtContent &art) {
        QTransform placement;
        if (auto b = lettering::balloonOf(art, m_selected.id, &placement))
            change(art, *b, placement);
    });
    if (!m_box)
        m_live.commit(text);
    requestRepaint();
}

void BalloonTool::lookChanged(bool more)
{
    if (!selectedBalloon()) {
        requestRepaint();
        return;
    }
    if (!m_live.isActive() && !m_live.begin(document(), m_selected))
        return;
    lettering::Made made;
    const QString words = m_box ? m_box->toPlainText() : QString();
    m_live.change([&](ArtContent &art) {
        QTransform placement;
        auto b = lettering::balloonOf(art, m_selected.id, &placement);
        if (!b)
            return;
        Balloon now = lettering::styled(*b, m_look);
        if (m_box)
            now.text = words;
        made = lettering::put(art, now, placement);
    });
    if (m_box)
        m_box->place(viewBounds());
    else if (more)
        m_slider.start();
    else {
        m_slider.stop();
        m_live.commit(tr("Balloon Options"));
        report(made);
    }
    requestRepaint();
}

void BalloonTool::endSlider()
{
    m_slider.stop();
    if (!m_box && m_grab.grab == Grab::None && m_live.isActive())
        m_live.commit(tr("Balloon Options"));
}

void BalloonTool::useStyle(const lettering::NamedStyle &style)
{
    m_look = lettering::styled(m_look, style.look);
    m_look.size = style.look.size;
    m_style = style.id;
    lookChanged();
    if (const auto b = selectedBalloon())
        m_look = *b;
    emit optionsChanged();
}

bool BalloonTool::wantsKey(const QKeyEvent *e) const
{
    if (!selectedBalloon())
        return false;
    const auto plain = e->modifiers() & ~Qt::KeypadModifier;
    return !plain && (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace || e->key() == Qt::Key_Return
        || e->key() == Qt::Key_Enter || e->key() == Qt::Key_Escape);
}

bool BalloonTool::keyPress(QKeyEvent *e)
{
    if (!wantsKey(e))
        return false;
    if (e->key() == Qt::Key_Escape)
        deselect();
    else if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter)
        editText();
    else
        handleEditAction(EditAction::Delete);
    return true;
}

bool BalloonTool::handleEditAction(EditAction action)
{
    if (action != EditAction::Delete || !selectedBalloon())
        return false;
    finishText(true);
    const QString id = m_selected.id;
    modify(tr("Delete Balloon"), [&](ArtContent &art, Balloon &, QTransform &) { lettering::remove(art, id); });
    deselect();
    return true;
}

void BalloonTool::cancel()
{
    m_grab = {};
    m_dragged = false;
    if (m_box)
        finishText(true);
    else
        m_live.cancel();
    requestRepaint();
}

void BalloonTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    const ThemeColors &t = Theme::colors();
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    if (m_grab.grab == Grab::New && m_dragged) {
        const QRectF box = QRectF(view.mapToView(m_pressStage), view.mapToView(m_nowStage)).normalized();
        const QPainterPath body = lettering::bodyPath(m_look.shape == Shape::None ? Shape::Box : m_look.shape,
            box.size(), {});
        p.setPen(QPen(t.accent, 1.5, Qt::DashLine));
        p.drawPath(body.translated(box.center()));
    }
    const auto all = handles();
    if (!all.isEmpty()) {
        p.setPen(QPen(t.accent, 1, Qt::DashLine));
        QPolygonF frame;
        for (const Handle &h : all)
            if (h.grab == Grab::Resize && h.x && h.y)
                frame << view.mapToView(h.at);
        if (frame.size() == 4) {
            std::swap(frame[2], frame[3]);
            p.drawPolygon(frame);
        }
        const double r = kit::px(5);
        for (const Handle &h : all) {
            const QPointF at = view.mapToView(h.at);
            p.setPen(QPen(t.accent, 1.5));
            p.setBrush(h.grab == Grab::Tip ? t.accent : QColor(Qt::white));
            if (h.grab == Grab::Resize)
                p.drawRect(QRectF(at.x() - r * 0.8, at.y() - r * 0.8, r * 1.6, r * 1.6));
            else
                p.drawEllipse(at, r, r);
        }
    }
    p.restore();
}

QWidget *BalloonTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    const auto changed = [this](bool more) {
        m_style.clear();
        lookChanged(more);
    };
    const auto slider = [f, changed](const QString &label, double min, double max, double value,
                            const QString &suffix, const std::function<void(double)> &set) {
        SliderSpin *s = f->addSlider(label, min, max, value, 0,
            [set, changed](double v) {
                set(v);
                changed(true);
            },
            suffix);
        connect(s, &kit::SliderBar::editingFinished, f, [changed]() { changed(false); });
    };

    const auto all = lettering::styles();
    QStringList names;
    int current = -1;
    for (int i = 0; i < all.size(); ++i) {
        names << all[i].name;
        if (all[i].id == m_style)
            current = i;
    }
    f->addSection(tr("Style"));
    QComboBox *style = f->addCombo(tr("Style"), names, current, [this, all](int i) {
        if (i >= 0 && i < all.size())
            useStyle(all[i]);
    });
    style->setPlaceholderText(tr("Own"));
    const bool own = current >= 0 && !all[current].builtIn;
    QStringList actions { tr("Save as style") };
    if (own)
        actions << tr("Remove style");
    f->addFullWidthWidget(sel::actionRow(f, actions, {}, [this, f, own](int i) {
        if (i == 1 && own) {
            lettering::removeStyle(m_style);
            m_style.clear();
            emit optionsChanged();
            return;
        }
        kit::InlineEdit::open(f, QRect(0, 0, f->width(), kit::rowHeight()), tr("My style"),
            [this](const QString &name) {
                if (name.trimmed().isEmpty() || !document())
                    return;
                lettering::saveStyle(name.trimmed(), m_look, document()->scene().palettes);
                m_style = name.trimmed();
                emit optionsChanged();
            });
    }));

    f->addSection(tr("Balloon"));
    QStringList shapes;
    for (int i = 0; i <= int(Shape::None); ++i)
        shapes << lettering::shapeName(Shape(i));
    f->addCombo(tr("Shape"), shapes, int(m_look.shape), [this, changed](int i) {
        m_look.shape = Shape(i);
        changed(false);
    });
    const auto colour = [this, f, changed](const QString &label, ColorId Balloon::*field) {
        const ColorId id = m_look.*field;
        const QColor now = id && document() ? document()->scene().palettes.colorOf(id) : QColor(0, 0, 0, 0);
        f->addColor(label, now, [this, field, changed](const QColor &c) {
            // Fully transparent: none of it.
            m_look.*field = c.alpha() == 0 ? 0 : freeColor(c);
            changed(false);
        });
    };
    colour(tr("Text"), &Balloon::ink);
    colour(tr("Fill"), &Balloon::fill);
    colour(tr("Line"), &Balloon::line);
    colour(tr("Letter outline colour"), &Balloon::edgeInk);
    slider(tr("Line width"), 0, 30, m_look.lineWidth, tr(" px"), [this](double v) { m_look.lineWidth = v; });
    slider(tr("Padding"), 0, 100, m_look.padding, tr(" px"), [this](double v) { m_look.padding = v; });
    f->addButtonRow(tr("Fit"), { tr("Off"), tr("Balloon"), tr("Text") }, int(m_look.fit),
        [this, changed](int i) {
            m_look.fit = lettering::Fit(i);
            changed(false);
            emit optionsChanged();
        });
    if (m_look.fit == lettering::Fit::Text)
        slider(tr("Smallest size"), 4, 100, m_look.smallest, tr(" px"), [this](double v) { m_look.smallest = v; });

    f->addSection(tr("Text"));
    // The font rows write into the look; edge colour is needed for an outline.
    addLetterRows(*f, m_look.style, [this, changed](bool more) {
        if (m_look.style.edge > 0 && !m_look.edgeInk)
            m_look.edgeInk = freeColor(Qt::white);
        changed(more);
    });

    if (const auto b = selectedBalloon()) {
        f->addSection(tr("Tail"));
        if (!b->tails.isEmpty())
            slider(tr("Tail width"), 4, 200, b->tails.first().width, tr(" px"), [this](double v) {
                for (lettering::Tail &t : m_look.tails)
                    t.width = v;
            });
        const ArtContent *art = LiveEdit::artOf(*document(), m_selected);
        const QString beside = art ? lettering::overlapping(*art, m_selected.id) : QString();
        QStringList texts;
        QVector<int> what;
        if (b->shape != Shape::Box && b->shape != Shape::None) {
            texts << tr("Add tail");
            what << 0;
            if (!b->tails.isEmpty()) {
                texts << tr("Remove tail");
                what << 1;
            }
        }
        if (!beside.isEmpty()) {
            texts << tr("Link");
            what << 2;
        }
        if (!b->link.isEmpty()) {
            texts << tr("Unlink");
            what << 3;
        }
        f->addFullWidthWidget(sel::actionRow(f, texts, {}, [this, what, beside](int i) {
            const QString id = m_selected.id;
            const int action = what.value(i);
            modify(action == 2 ? tr("Link Balloons") : action == 3 ? tr("Unlink Balloons") : tr("Balloon Tail"),
                [&](ArtContent &art, Balloon &now, QTransform &placement) {
                    if (action == 2) {
                        lettering::link(art, beside, id);
                        return;
                    }
                    if (action == 3) {
                        lettering::unlink(art, id);
                        return;
                    }
                    if (action == 0) {
                        lettering::Tail t = lettering::startTails(now.shape, now.size).value(0);
                        // The next one points the other way.
                        if (!now.tails.isEmpty())
                            t.tip = { -now.tails.last().tip.x(), now.tails.last().tip.y() };
                        now.tails << t;
                    } else if (!now.tails.isEmpty()) {
                        now.tails.removeLast();
                    }
                    lettering::put(art, now, placement);
                });
            if (const auto now = selectedBalloon())
                m_look = *now;
            emit optionsChanged();
        }));
    }
    f->addStretch();
    return f;
}

void BalloonTool::saveSettings(QSettings &s) const
{
    Balloon b = m_look;
    b.text.clear();
    b.id.clear();
    b.link.clear();
    s.setValue("look", QString::fromUtf8(QJsonDocument(lettering::toJson(b)).toJson(QJsonDocument::Compact)));
    s.setValue("style", m_style);
}

void BalloonTool::loadSettings(QSettings &s)
{
    const auto json = QJsonDocument::fromJson(s.value("look").toString().toUtf8()).object();
    if (!json.isEmpty())
        m_look = lettering::balloonFromJson(json);
    if (m_look.tails.isEmpty())
        m_look.tails = lettering::startTails(m_look.shape, m_look.size);
    m_style = s.value("style", m_style).toString();
}

} // namespace wp
