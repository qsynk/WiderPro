// The ruler's flags and the handles of the play range.

#include "panels/timeline/TimelinePanel.h"
#include <QInputDialog>
#include "panels/timesheet/TimesheetOps.h"

#include "app/PlaybackController.h"
#include "app/CelRangeOps.h"
#include "app/Theme.h"
#include "panels/timeline/MultiFrame.h"
#include "widgets/OptionsForm.h"
#include "widgets/kit/Kit.h"
#include "widgets/kit/Panel.h"

#include <QColorDialog>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QUndoStack>

#include <memory>

#include <algorithm>

namespace wp {

namespace {

    const QColor kFlagColours[] = { QColor(224, 93, 93), QColor(232, 145, 58), QColor(224, 192, 64),
        QColor(95, 184, 106), QColor(76, 143, 224), QColor(155, 111, 224) };

    QColor shownColour(const FrameFlag &f) { return f.colour.isValid() ? f.colour : kFlagColours[0]; }

    int flagIndex(const Scene &scene, int frame)
    {
        for (int i = 0; i < scene.marks.flags.size(); ++i)
            if (scene.marks.flags[i].frame == frame)
                return i;
        return -1;
    }

    QIcon swatch(const QColor &colour)
    {
        QPixmap pm(12, 12);
        pm.fill(colour);
        return QIcon(pm);
    }

} // namespace

namespace flags {

    bool add(Document &doc, int frame)
    {
        if (frame < 0 || flagIndex(doc.scene(), frame) >= 0)
            return false;
        const auto &list = doc.scene().marks.flags;
        const QString name
            = QCoreApplication::translate("wp::TimelineView", "Flag %1").arg(list.size() + 1);
        const QColor colour = kFlagColours[list.size() % int(std::size(kFlagColours))];
        doc.modifyFlags(QCoreApplication::translate("wp::TimelineView", "Add Flag"),
            [&](QVector<FrameFlag> &all) { all.push_back({ frame, name, colour }); });
        return true;
    }

    void remove(Document &doc, int frame)
    {
        doc.modifyFlags(QCoreApplication::translate("wp::TimelineView", "Delete Flag"),
            [frame](QVector<FrameFlag> &all) {
                all.removeIf([frame](const FrameFlag &f) { return f.frame == frame; });
            });
    }

    // The frame of the flag after (direction 1) or before (-1) `frame`, or -1.
    int next(const Scene &scene, int frame, int direction)
    {
        int found = -1;
        for (const FrameFlag &f : scene.marks.flags) {
            if (direction > 0 && f.frame > frame)
                return f.frame;
            if (direction < 0 && f.frame < frame)
                found = f.frame;
        }
        return found;
    }

} // namespace flags

QRect TimelineView::flagRect(int index) const
{
    const auto &list = m_doc->scene().marks.flags;
    if (index < 0 || index >= list.size())
        return {};
    QFont f = font();
    f.setPixelSize(kit::px(10));
    const int x = frameX(list[index].frame);
    int width = kit::px(10) + QFontMetrics(f).horizontalAdvance(list[index].name) + 8;
    if (index + 1 < list.size())
        width = std::min(width, frameX(list[index + 1].frame) - x - 1);
    return QRect(x, 1, std::max(kit::px(9), width), rulerHeight() / 2 - 1);
}

int TimelineView::flagAt(const QPoint &pos) const
{
    if (!m_doc || pos.x() < m_treeWidth)
        return -1;
    for (int i = 0; i < m_doc->scene().marks.flags.size(); ++i)
        if (flagRect(i).contains(pos))
            return i;
    return -1;
}

// First and last frame that play, whether or not a range was chosen.
std::pair<int, int> TimelineView::playSpan() const
{
    const int last = m_doc->scene().frameCount - 1;
    int a = m_playback ? m_playback->rangeStart() : -1;
    int b = m_playback ? m_playback->rangeEnd() : -1;
    a = a < 0 ? 0 : std::min(a, last);
    b = b < 0 ? last : std::clamp(b, a, last);
    return { a, b };
}

int TimelineView::rangeHandleX(bool start) const
{
    const auto [a, b] = playSpan();
    return frameX(start ? a : b + 1);
}

void TimelineView::paintInstructions(QPainter &p) const
{
    // The camera column of the timesheet: frames in a row with the same words
    // are one instruction over that stretch.
    const QMap<int, QString> &notes = m_doc->scene().timesheet.cameraNotes;
    if (notes.isEmpty())
        return;
    const ThemeColors &c = Theme::colors();
    QFont f = font();
    f.setPixelSize(kit::px(10));
    p.save();
    p.setFont(f);
    p.setRenderHint(QPainter::Antialiasing);
    for (auto it = notes.cbegin(); it != notes.cend();) {
        const int from = it.key();
        const QString text = it.value();
        int to = from;
        for (++it; it != notes.cend() && it.key() == to + 1 && it.value() == text; ++it)
            ++to;
        const QRectF band(frameX(from), 1, frameX(to + 1) - frameX(from) - 1, rulerHeight() / 2 - 2);
        if (band.right() < m_treeWidth || band.left() > width())
            continue;
        p.setPen(Qt::NoPen);
        p.setBrush(c.window);
        p.drawRoundedRect(band, 3, 3);
        QColor fill = c.warning;
        fill.setAlpha(90);
        p.setBrush(fill);
        p.drawRoundedRect(band, 3, 3);
        p.setPen(c.text);
        p.drawText(band.adjusted(4, 0, -2, 0), Qt::AlignLeft | Qt::AlignVCenter,
            p.fontMetrics().elidedText(text, Qt::ElideRight, std::max(0, int(band.width()) - 6)));
    }
    p.restore();
}

void TimelineView::addInstructionMenu(QMenu &menu, int frame)
{
    Document *doc = m_doc;
    // The frames chosen in the sheet, or half a second from where was clicked.
    const CellSelection sel = doc->effectiveCellSelection();
    const bool chosen = sel.to > sel.from && frame >= sel.from && frame <= sel.to;
    const int from = chosen ? sel.from : frame;
    const int to = chosen
        ? sel.to
        : std::min(doc->scene().frameCount - 1, frame + std::max(1, int(doc->scene().fps / 2)) - 1);
    QMenu *notes = menu.addMenu(tr("Camera Instruction"));
    const auto set = [doc, from, to](const QString &text) {
        timesheet::setNote(doc, timesheet::NoteColumn::Camera, from, to, text);
    };
    for (const char *name : { "PAN", "T.U.", "T.B.", "Follow", "F.I.", "F.O.", "O.L.", "Shake" })
        notes->addAction(QString::fromLatin1(name), this, [set, name] { set(QString::fromLatin1(name)); });
    notes->addSeparator();
    notes->addAction(tr("Other..."), this, [this, set] {
        const QString text = QInputDialog::getText(this, tr("Camera Instruction"), tr("Words:"));
        if (!text.trimmed().isEmpty())
            set(text.trimmed());
    });
    const QString here = doc->scene().timesheet.cameraNotes.value(frame);
    if (!here.isEmpty())
        notes->addAction(tr("Remove \"%1\"").arg(here), this, [doc, frame, here] {
            const QMap<int, QString> &all = doc->scene().timesheet.cameraNotes;
            int a = frame, b = frame;
            while (all.value(a - 1) == here)
                --a;
            while (all.value(b + 1) == here)
                ++b;
            timesheet::setNote(doc, timesheet::NoteColumn::Camera, a, b, QString());
        });
}

void TimelineView::paintMarks(QPainter &p) const
{
    const ThemeColors &c = Theme::colors();
    const int h = rulerHeight();
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    if (m_playback) {
        const auto [a, b] = playSpan();
        const int x0 = frameX(a), x1 = frameX(b + 1);
        const bool set = a > 0 || b < m_doc->scene().frameCount - 1;
        QColor band = c.accent;
        band.setAlpha(set ? 170 : 60);
        p.fillRect(QRect(x0, h - 3, x1 - x0, 3), band);
        // A bracket at each end, to drag.
        p.setPen(Qt::NoPen);
        p.setBrush(set ? c.accent : c.textDim);
        p.drawRoundedRect(QRectF(x0, h - 9, 3, 9), 1.5, 1.5);
        p.drawRoundedRect(QRectF(x1 - 3, h - 9, 3, 9), 1.5, 1.5);
    }
    if (multiframe::isOn(*m_doc)) {
        const int x0 = multiHandleX(true), x1 = multiHandleX(false);
        p.setPen(QPen(c.warning, 2));
        p.drawLine(x0, h - 2, x1, h - 2);
        p.setPen(Qt::NoPen);
        p.setBrush(c.warning);
        for (int x : { x0, x1 })
            p.drawPolygon(QPolygonF({ QPointF(x, h - 11), QPointF(x + 5, h - 6), QPointF(x, h - 1),
                QPointF(x - 5, h - 6) }));
    }
    QFont f = font();
    f.setPixelSize(kit::px(10));
    p.setFont(f);
    const auto &list = m_doc->scene().marks.flags;
    for (int i = 0; i < list.size(); ++i) {
        const QRect r = flagRect(i);
        if (r.right() < m_treeWidth || r.left() > width())
            continue;
        const int x = r.left();
        const double s = kit::px(8);
        p.setPen(Qt::NoPen);
        p.setBrush(c.window);
        p.drawRect(r);
        QPainterPath flag;
        flag.moveTo(x + 1, 2);
        flag.lineTo(x + 1 + s, 2 + s * 0.4);
        flag.lineTo(x + 1, 2 + s * 0.8);
        flag.closeSubpath();
        p.setBrush(shownColour(list[i]));
        p.drawPath(flag);
        p.drawRect(QRectF(x, 2, 1.5, h / 2.0 - 1));
        const QRect text(x + kit::px(10), r.top(), r.right() - x - kit::px(10), r.height());
        if (text.width() > 8) {
            p.setPen(c.text);
            p.drawText(text, Qt::AlignLeft | Qt::AlignVCenter,
                p.fontMetrics().elidedText(list[i].name, Qt::ElideRight, text.width()));
        }
    }
    p.restore();
}

int TimelineView::multiHandleX(bool start) const
{
    const ViewOptions &view = m_doc->viewOptions();
    const int last = m_doc->scene().frameCount - 1;
    const int frame = m_doc->currentFrame();
    return frameX(start ? std::max(0, frame - view.multiBefore)
                        : std::min(last, frame + view.multiAfter) + 1);
}

bool TimelineView::rulerPress(const QPoint &pos)
{
    if (multiframe::isOn(*m_doc) && pos.y() >= rulerHeight() / 2 - 2) {
        const int a = std::abs(pos.x() - multiHandleX(true)), b = std::abs(pos.x() - multiHandleX(false));
        if (std::min(a, b) <= 6) {
            m_drag = a <= b ? Drag::MultiStart : Drag::MultiEnd;
            return true;
        }
    }
    if (const int i = flagAt(pos); i >= 0) {
        const int frame = m_doc->scene().marks.flags[i].frame;
        m_doc->setCurrentFrame(frame);
        m_dragFlag = frame;
        m_flagGrab = pos.x() - flagRect(i).left();
        ++m_flagDrags;
        m_drag = Drag::Flag;
        return true;
    }
    if (m_playback && pos.y() >= rulerHeight() - 9) {
        // The nearer handle wins when the range is one frame long.
        const int a = std::abs(pos.x() - rangeHandleX(true)), b = std::abs(pos.x() - rangeHandleX(false));
        if (std::min(a, b) <= 5) {
            m_drag = a <= b ? Drag::RangeStart : Drag::RangeEnd;
            return true;
        }
    }
    return false;
}

void TimelineView::setRangeEdge(bool start, int frame)
{
    if (!m_playback)
        return;
    const int last = m_doc->scene().frameCount - 1;
    auto [a, b] = playSpan();
    if (start)
        a = std::clamp(frame, 0, b);
    else
        b = std::clamp(frame, a, last);
    // Moving the start leaves an end that follows the drawings alone.
    const bool follow = m_playback->rangeFollowsContent() && start;
    m_doc->setPlayRange(a == 0 ? -1 : a, follow || b == last ? -1 : b, follow);
}

void TimelineView::rulerDrag(const QPoint &pos)
{
    int frame = clampFrame(frameAtX(pos.x()));
    if (m_drag == Drag::Flag) {
        // A flag is wider than its frame: it follows its own left edge.
        frame = clampFrame(frameAtX(pos.x() - m_flagGrab + m_frameWidth / 2));
        if (frame == m_dragFlag || flagIndex(m_doc->scene(), frame) >= 0)
            return;
        const int from = m_dragFlag;
        m_doc->modifyFlags(tr("Move Flag"), [from, frame](QVector<FrameFlag> &all) {
            for (FrameFlag &f : all)
                if (f.frame == from)
                    f.frame = frame;
        }, QStringLiteral("flag%1").arg(m_flagDrags));
        m_dragFlag = frame;
        m_doc->setCurrentFrame(frame);
    } else if (m_drag == Drag::MultiStart || m_drag == Drag::MultiEnd) {
        const ViewOptions &view = m_doc->viewOptions();
        const int now = m_doc->currentFrame();
        if (m_drag == Drag::MultiStart)
            multiframe::setReach(*m_doc, now - clampFrame(frameAtX(pos.x() + m_frameWidth / 2)),
                view.multiAfter);
        else
            multiframe::setReach(*m_doc, view.multiBefore,
                clampFrame(frameAtX(pos.x() - m_frameWidth / 2)) - now);
    } else if (m_drag == Drag::RangeStart) {
        setRangeEdge(true, clampFrame(frameAtX(pos.x() + m_frameWidth / 2)));
    } else if (m_drag == Drag::RangeEnd) {
        setRangeEdge(false, clampFrame(frameAtX(pos.x() - m_frameWidth / 2)));
    }
}

void TimelineView::beginRenameFlag(int frame)
{
    const int i = m_doc ? flagIndex(m_doc->scene(), frame) : -1;
    if (i < 0)
        return;
    QRect r = flagRect(i);
    r.setWidth(std::max(r.width(), kit::px(90)));
    r.setHeight(rulerHeight() - 4);
    startEdit(EditMode::FlagName, r, m_doc->scene().marks.flags[i].name);
    m_editFlag = frame;
}

void TimelineView::addFlag(int frame, bool rename)
{
    if (!m_doc)
        return;
    flags::add(*m_doc, frame);
    if (rename)
        beginRenameFlag(frame);
}

void TimelineView::showRulerMenu(const QPoint &globalPos, const QPoint &pos)
{
    QMenu menu(this);
    Document *doc = m_doc;
    const int hit = flagAt(pos);
    const int frame = hit >= 0 ? doc->scene().marks.flags[hit].frame : clampFrame(frameAtX(pos.x()));
    if (flagIndex(doc->scene(), frame) >= 0) {
        menu.addAction(tr("Rename Flag"), this, [this, frame]() { beginRenameFlag(frame); });
        QMenu *colours = menu.addMenu(tr("Flag Colour"));
        static const char *names[] = { QT_TR_NOOP("Red"), QT_TR_NOOP("Orange"),
            QT_TR_NOOP("Yellow"), QT_TR_NOOP("Green"), QT_TR_NOOP("Blue"), QT_TR_NOOP("Purple") };
        auto paint = [doc, frame](const QColor &colour) {
            doc->modifyFlags(tr("Flag Colour"), [frame, colour](QVector<FrameFlag> &all) {
                for (FrameFlag &f : all)
                    if (f.frame == frame)
                        f.colour = colour;
            });
        };
        for (int i = 0; i < int(std::size(kFlagColours)); ++i)
            colours->addAction(swatch(kFlagColours[i]), tr(names[i]), this,
                [paint, i]() { paint(kFlagColours[i]); });
        colours->addAction(tr("Other..."), this, [this, paint]() {
            const QColor colour = QColorDialog::getColor(kFlagColours[0], this, tr("Flag Colour"));
            if (colour.isValid())
                paint(colour);
        });
        menu.addAction(tr("Delete Flag"), this, [doc, frame]() { flags::remove(*doc, frame); });
    } else {
        menu.addAction(tr("Add Flag"), this, [this, frame]() { addFlag(frame, true); });
    }
    menu.addAction(tr("All Flags..."), this, [this]() { openFlagList(); });
    const bool locked = doc->scene().marks.locked;
    QAction *lock = menu.addAction(tr("Lock Flags"), this, [doc, locked] { doc->setFlagsLocked(!locked); });
    lock->setCheckable(true);
    lock->setChecked(locked);
    // Locked: they can be looked at and gone to, not changed.
    if (locked)
        for (QAction *a : menu.actions())
            if (a != lock && (a->text() == tr("Rename Flag") || a->text() == tr("Delete Flag")
                    || a->text() == tr("Add Flag") || a->text() == tr("Flag Colour")))
                a->setEnabled(false);
    menu.addSeparator();
    addInstructionMenu(menu, frame);
    if (m_playback) {
        menu.addSeparator();
        menu.addAction(tr("Start Playing Here"), this, [this, frame]() { setRangeEdge(true, frame); });
        menu.addAction(tr("Stop Playing Here"), this, [this, frame]() { setRangeEdge(false, frame); });
        QAction *follow = menu.addAction(tr("End With the Last Drawing"), this,
            [this](bool on) { m_playback->setRangeFollowsContent(on); });
        follow->setCheckable(true);
        follow->setChecked(m_playback->rangeFollowsContent());
        menu.addAction(tr("Play Everything"), this, [this]() { m_playback->setRange(-1, -1); });
    }
    menu.exec(globalPos);
}

void TimelineView::openMultiTransform()
{
    if (!m_doc || multiframe::cells(*m_doc).isEmpty())
        return;
    struct Preview {
        CellSelection cells;
        CelTransform change;
        quint64 applied = 0; // The document's edit count right after the preview
    };
    auto state = std::make_shared<Preview>();
    state->cells = multiframe::cells(*m_doc);
    Document *doc = m_doc;
    auto revert = [doc, state]() {
        if (state->applied && doc->editSerial() == state->applied)
            doc->undoStack()->undo();
        state->applied = 0;
    };
    auto apply = [doc, state, revert]() {
        revert();
        const int before = doc->undoStack()->index();
        if (!state->change.isIdentity())
            transformCels(*doc, state->cells.layers, state->cells.from, state->cells.to, state->change);
        if (doc->undoStack()->index() > before)
            state->applied = doc->editSerial();
    };
    auto *form = new OptionsForm;
    form->setMinimumWidth(kit::px(260));
    form->addSlider(tr("Across"), -1000, 1000, 0, 0, [state, apply](double v) {
        state->change.offset.setX(v);
        apply();
    });
    form->addSlider(tr("Down"), -1000, 1000, 0, 0, [state, apply](double v) {
        state->change.offset.setY(v);
        apply();
    });
    form->addSlider(
        tr("Size"), 10, 400, 100, 0,
        [state, apply](double v) {
            state->change.scaleX = state->change.scaleY = v / 100.0;
            apply();
        },
        QStringLiteral("%"));
    form->addSlider(
        tr("Turn"), -180, 180, 0, 0,
        [state, apply](double v) {
            state->change.rotation = v;
            apply();
        },
        QStringLiteral("\u00b0"));
    auto *back = new QPushButton(tr("Put Back"));
    back->setObjectName(QStringLiteral("multiPutBack"));
    form->addFullWidthWidget(back);
    const QPoint at(std::clamp(multiHandleX(true), m_treeWidth, std::max(m_treeWidth, width() - 8)), 0);
    showCard(form, QRect(mapTo(window(), at), QSize(m_frameWidth, rulerHeight())));
    connect(back, &QPushButton::clicked, m_card, [revert, card = m_card]() {
        revert();
        card->dismiss();
    });
}

void TimelineView::openFlagList()
{
    if (!m_doc)
        return;
    auto *box = new QListWidget;
    box->setItemDelegate(new kit::RowDelegate(box));
    box->setFrameShape(QFrame::NoFrame);
    box->setMinimumWidth(kit::px(220));
    Document *doc = m_doc;
    for (const FrameFlag &f : doc->scene().marks.flags) {
        auto *item = new QListWidgetItem(swatch(shownColour(f)),
            tr("%1   %2").arg(f.frame + 1).arg(f.name), box);
        item->setData(Qt::UserRole, f.frame);
    }
    if (box->count() == 0) {
        auto *item = new QListWidgetItem(tr("No flags yet. Press M to add one."), box);
        item->setFlags(Qt::NoItemFlags);
    }
    box->setFixedHeight(std::min(8, box->count()) * kit::rowHeight() + 8);
    connect(box, &QListWidget::itemClicked, doc, [doc](QListWidgetItem *item) {
        if (const QVariant frame = item->data(Qt::UserRole); frame.isValid())
            doc->setCurrentFrame(frame.toInt());
    });
    const int x = std::clamp(frameX(doc->currentFrame()), m_treeWidth, std::max(m_treeWidth, width() - 8));
    showCard(box, QRect(mapTo(window(), QPoint(x, 0)), QSize(m_frameWidth, rulerHeight())));
}

} // namespace wp
