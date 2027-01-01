#include "app/present/PresentWindow.h"

#include "app/Theme.h"
#include "io/export/SlideExport.h"
#include "tools/inkpaint/FillOps.h"
#include "widgets/kit/Kit.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QtConcurrent>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

    constexpr qsizetype kMostBytes = 96 * 1024 * 1024;
    const char *const kButtonIcons[] = { "cspui/chevron-left", "cspui/chevron-right", "present/pointer",
        "present/pen", "present/clear", "actions/close" };

    quint64 key(int slide, int frame) { return (quint64(slide) << 32) | quint32(frame); }

} // namespace

PresentWindow::PresentWindow(QVector<std::shared_ptr<Scene>> slides, int start, QWidget *parent)
    : QWidget(parent, Qt::Window)
    , m_slides(std::move(slides))
{
    setWindowTitle(tr("Presentation"));
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    for (const auto &s : std::as_const(m_slides))
        fillops::detachScenePaths(*s);
    m_current = std::clamp(start, 0, std::max(0, count() - 1));
    m_hide.setSingleShot(true);
    m_hide.setInterval(2500);
    connect(&m_hide, &QTimer::timeout, this, [this] { show(false); });
    m_play.setTimerType(Qt::PreciseTimer);
    connect(&m_play, &QTimer::timeout, this, [this] {
        const Scene &s = *m_slides[m_current];
        const int frame = int(m_clock.elapsed() * s.fps / 1000.0) % io::slideFrames(s);
        if (frame != m_frame) {
            m_frame = frame;
            update();
        }
    });
    connect(&m_ahead, &QFutureWatcher<QImage>::finished, this, [this] {
        if (m_aheadSlide >= 0 && m_aheadSize == slideRect().size().toSize() * devicePixelRatioF()) {
            const QImage image = m_ahead.result();
            m_bytes += image.sizeInBytes();
            m_images.insert(key(m_aheadSlide, 0), image);
        }
        m_aheadSlide = -1;
    });
    go(m_current);
}

PresentWindow::~PresentWindow()
{
    m_ahead.waitForFinished();
    delete m_presenter;
}

void PresentWindow::start()
{
    // Where the program is; the size is set too, for systems that only mark a
    // window as full screen.
    QScreen *here = parentWidget() ? parentWidget()->screen() : screen();
    setGeometry(here->geometry());
    showFullScreen();
    raise();
    activateWindow();
    setFocus();
    const QList<QScreen *> screens = QGuiApplication::screens();
    if (screens.size() > 1) {
        for (QScreen *other : screens)
            if (other != here) {
                m_presenter = new PresenterView(this);
                m_presenter->setGeometry(other->geometry());
                m_presenter->showFullScreen();
                activateWindow(); // The keys stay with the slides
                break;
            }
    }
}

void PresentWindow::go(int index)
{
    if (m_slides.isEmpty())
        return;
    index = std::clamp(index, 0, count() - 1);
    m_current = index;
    m_frame = 0;
    m_down = false;
    if (io::slideMoves(*m_slides[index])) {
        m_clock.restart();
        m_play.start(std::max(15, int(1000.0 / std::max(1.0, m_slides[index]->fps))));
    } else {
        m_play.stop();
    }
    update();
    emit moved(index);
    if (m_presenter)
        m_presenter->update();
}

QRectF PresentWindow::slideRect() const
{
    if (m_slides.isEmpty())
        return {};
    const Scene &s = *m_slides[m_current];
    const QSizeF size = QSizeF(s.width, s.height).scaled(QSizeF(this->size()), Qt::KeepAspectRatio);
    return QRectF(QPointF((width() - size.width()) / 2, (height() - size.height()) / 2), size);
}

QPointF PresentWindow::toSlide(const QPointF &at) const
{
    const QRectF r = slideRect();
    return (at - r.topLeft()) * (m_slides[m_current]->width / std::max(1.0, r.width()));
}

QImage PresentWindow::picture(int index, const QSize &into) const
{
    return index >= 0 && index < count() ? io::slideImage(*m_slides[index], 0, into) : QImage();
}

QString PresentWindow::notes(int index) const
{
    return index >= 0 && index < count() ? m_slides[index]->pageNotes : QString();
}

const QImage &PresentWindow::frameImage(int slide, int frame)
{
    const auto it = m_images.constFind(key(slide, frame));
    if (it != m_images.cend())
        return *it;
    if (m_bytes > kMostBytes) {
        m_images.clear();
        m_bytes = 0;
    }
    const QImage image = io::slideImage(*m_slides[slide], frame, slideRect().size().toSize() * devicePixelRatioF());
    m_bytes += image.sizeInBytes();
    return *m_images.insert(key(slide, frame), image);
}

void PresentWindow::prepare(int slide)
{
    if (slide >= count() || m_ahead.isRunning() || m_images.contains(key(slide, 0)))
        return;
    m_aheadSlide = slide;
    m_aheadSize = slideRect().size().toSize() * devicePixelRatioF();
    m_ahead.setFuture(QtConcurrent::run(
        [scene = m_slides[slide], size = m_aheadSize] { return io::slideImage(*scene, 0, size); }));
}

void PresentWindow::setMark(Mark mark)
{
    m_mark = mark;
    setCursor(mark == Mark::Pointer ? Qt::BlankCursor : mark == Mark::Pen ? Qt::CrossCursor : Qt::ArrowCursor);
    update();
}

void PresentWindow::clearDrawing()
{
    m_strokes.remove(m_current);
    update();
}

const QVector<QPolygonF> &PresentWindow::drawing() const
{
    static const QVector<QPolygonF> none;
    const auto it = m_strokes.constFind(m_current);
    return it == m_strokes.cend() ? none : *it;
}

void PresentWindow::show(bool controls)
{
    if (m_controls == controls)
        return;
    m_controls = controls;
    update();
}

QRectF PresentWindow::button(int index) const
{
    const double s = kit::px(kit::touch() ? 52 : 44);
    return QRectF(kit::px(12) + index * (s + kit::px(4)), height() - s - kit::px(12), s, s);
}

void PresentWindow::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), Qt::black);
    if (m_slides.isEmpty())
        return;
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const QRectF r = slideRect();
    p.drawImage(r, frameImage(m_current, m_frame));
    const double k = r.width() / m_slides[m_current]->width;
    p.setPen(QPen(QColor(230, 40, 40), std::max(2.0, 4 * k), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    for (const QPolygonF &line : drawing()) {
        QPolygonF shown;
        for (const QPointF &at : line)
            shown << r.topLeft() + at * k;
        if (shown.size() == 1)
            p.drawPoint(shown.first());
        else
            p.drawPolyline(shown);
    }
    if (m_mark == Mark::Pointer) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 40, 40, 70));
        p.drawEllipse(m_pointer, 18, 18);
        p.setBrush(QColor(255, 40, 40));
        p.drawEllipse(m_pointer, 6, 6);
    }
    if (m_controls) {
        for (int i = 0; i < ButtonCount; ++i) {
            const QRectF b = button(i);
            const bool on = (i == PointerButton && m_mark == Mark::Pointer) || (i == PenButton && m_mark == Mark::Pen);
            p.setPen(Qt::NoPen);
            p.setBrush(on ? Theme::colors().accent : QColor(40, 40, 40, 220));
            p.drawEllipse(b);
            const int s = kit::px(22);
            icon(QLatin1String(kButtonIcons[i]))
                .paint(&p, QRect(b.center().toPoint() - QPoint(s / 2, s / 2), QSize(s, s)));
        }
        const QString at = QStringLiteral("%1 / %2").arg(m_current + 1).arg(count());
        const QRectF last = button(ButtonCount - 1);
        const QRectF label(last.right() + kit::px(10), last.top() + last.height() / 4,
            p.fontMetrics().horizontalAdvance(at) + kit::px(18), last.height() / 2);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(40, 40, 40, 220));
        p.drawRoundedRect(label, label.height() / 2, label.height() / 2);
        p.setPen(Qt::white);
        p.drawText(label, Qt::AlignCenter, at);
    }
    // Ready before it is asked for.
    if (!m_play.isActive())
        prepare(m_current + 1);
}

void PresentWindow::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    m_images.clear();
    m_bytes = 0;
    m_aheadSlide = -1;
}

void PresentWindow::keyPressEvent(QKeyEvent *event)
{
    switch (event->key()) {
    case Qt::Key_Escape:
        close();
        return;
    case Qt::Key_Right:
    case Qt::Key_Down:
    case Qt::Key_Space:
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_PageDown:
        next();
        return;
    case Qt::Key_Left:
    case Qt::Key_Up:
    case Qt::Key_Backspace:
    case Qt::Key_PageUp:
        previous();
        return;
    case Qt::Key_Home:
        go(0);
        return;
    case Qt::Key_End:
        go(count() - 1);
        return;
    case Qt::Key_L:
        setMark(m_mark == Mark::Pointer ? Mark::None : Mark::Pointer);
        return;
    case Qt::Key_P:
        setMark(m_mark == Mark::Pen ? Mark::None : Mark::Pen);
        return;
    case Qt::Key_E:
        clearDrawing();
        return;
    default:
        QWidget::keyPressEvent(event);
    }
}

void PresentWindow::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::RightButton) {
        previous();
        return;
    }
    if (event->button() != Qt::LeftButton)
        return;
    m_press = m_pointer = event->position();
    m_down = true;
    if (m_controls)
        for (int i = 0; i < ButtonCount; ++i)
            if (button(i).contains(m_press)) {
                m_down = false;
                m_hide.start();
                if (i == Back)
                    previous();
                else if (i == Forward)
                    next();
                else if (i == PointerButton)
                    setMark(m_mark == Mark::Pointer ? Mark::None : Mark::Pointer);
                else if (i == PenButton)
                    setMark(m_mark == Mark::Pen ? Mark::None : Mark::Pen);
                else if (i == Clear)
                    clearDrawing();
                else
                    close();
                return;
            }
    if (m_mark == Mark::Pen) {
        m_strokes[m_current] << QPolygonF { toSlide(m_press) };
        update();
    }
}

void PresentWindow::mouseMoveEvent(QMouseEvent *event)
{
    m_pointer = event->position();
    if (m_down && m_mark == Mark::Pen && !m_strokes[m_current].isEmpty()) {
        m_strokes[m_current].last() << toSlide(m_pointer);
        update();
        return;
    }
    // The buttons come when the pointer goes near them.
    if (m_pointer.y() > height() - kit::px(90) && m_pointer.x() < button(ButtonCount - 1).right() + kit::px(120)) {
        show(true);
        m_hide.start();
    }
    if (m_mark == Mark::Pointer)
        update();
}

void PresentWindow::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || !std::exchange(m_down, false))
        return;
    if (m_mark == Mark::Pen)
        return;
    const QPointF by = event->position() - m_press;
    const double swipe = std::max(40.0, width() * 0.05);
    if (std::abs(by.x()) > swipe && std::abs(by.x()) > std::abs(by.y()))
        by.x() < 0 ? next() : previous();
    else if (by.manhattanLength() < 12 && m_mark == Mark::None)
        next();
}

void PresentWindow::closeEvent(QCloseEvent *event)
{
    if (m_presenter)
        m_presenter->close();
    m_play.stop();
    QWidget::closeEvent(event);
}

bool PresentWindow::event(QEvent *event)
{
    // No command of the program takes a key away from the show.
    if (event->type() == QEvent::ShortcutOverride) {
        event->accept();
        return true;
    }
    return QWidget::event(event);
}

PresenterView::PresenterView(PresentWindow *show)
    : QWidget(nullptr, Qt::Window)
    , m_show(show)
{
    setWindowTitle(tr("Notes"));
    m_since.start();
    m_tick.setInterval(1000);
    connect(&m_tick, &QTimer::timeout, this, qOverload<>(&QWidget::update));
    m_tick.start();
}

void PresenterView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), QColor(24, 24, 24));
    if (!m_show)
        return;
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const int margin = kit::px(24), half = (width() - 3 * margin) / 3;
    const int at = m_show->current();
    const QSize big(half * 2, height() / 2), small(half, height() / 2);
    const QImage now = m_show->picture(at, big), next = m_show->picture(at + 1, small);
    p.drawImage(margin, margin, now);
    if (!next.isNull())
        p.drawImage(2 * margin + big.width(), margin, next);
    const qint64 s = m_since.elapsed() / 1000;
    p.setPen(QColor(160, 160, 160));
    QFont f = p.font();
    f.setPointSizeF(f.pointSizeF() * 1.6);
    p.setFont(f);
    p.drawText(QRect(margin, height() / 2 + 2 * margin, width() - 2 * margin, kit::px(40)), Qt::AlignLeft,
        QStringLiteral("%1 / %2     %3:%4")
            .arg(at + 1)
            .arg(m_show->count())
            .arg(s / 60)
            .arg(s % 60, 2, 10, QLatin1Char('0')));
    p.setPen(Qt::white);
    p.drawText(QRect(margin, height() / 2 + 2 * margin + kit::px(50), width() - 2 * margin,
                   height() / 2 - 3 * margin - kit::px(50)),
        Qt::TextWordWrap, m_show->notes(at));
}

void PresenterView::keyPressEvent(QKeyEvent *event)
{
    if (m_show)
        QCoreApplication::sendEvent(m_show, event);
}

} // namespace wp
