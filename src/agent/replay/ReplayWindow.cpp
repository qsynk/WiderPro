#include "agent/replay/ReplayWindow.h"

#include "agent/replay/ExportUi.h"
#include "agent/replay/Library.h"
#include "app/Theme.h"
#include "widgets/kit/Kit.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>

namespace wp::agent {

// The recorded picture, as large as it fits, with the pen on it.
class ReplayPicture : public QWidget {
public:
    explicit ReplayPicture(QWidget *parent)
        : QWidget(parent)
    {
        setMinimumSize(kit::px(240), kit::px(200));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setAttribute(Qt::WA_OpaquePaintEvent);
    }
    void set(const Shot &shot)
    {
        m_shot = shot;
        update();
    }
    void setPenShown(bool on)
    {
        m_penShown = on;
        update();
    }
    const Shot &shot() const { return m_shot; }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(), Theme::colors().pasteboard);
        if (m_shot.picture.isNull()) {
            p.setPen(Theme::colors().textDim);
            p.drawText(rect(), Qt::AlignCenter,
                m_shot.step ? tr("This step cannot be shown.") : tr("Opening…"));
            return;
        }
        QSizeF size = m_shot.picture.size();
        size.scale(QSizeF(this->size()), Qt::KeepAspectRatio);
        const QRectF at((width() - size.width()) / 2, (height() - size.height()) / 2, size.width(),
            size.height());
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.fillRect(at, Qt::white);
        p.drawImage(at, m_shot.picture);
        if (m_penShown && m_shot.hasPen) {
            const QPointF pen = at.topLeft() + QPointF(m_shot.pen.x() * at.width(), m_shot.pen.y() * at.height());
            p.setRenderHint(QPainter::Antialiasing);
            p.setClipRect(at);
            p.setPen(QPen(Qt::white, 4));
            p.drawEllipse(pen, 7, 7);
            p.setPen(QPen(Qt::black, 1.5));
            p.drawEllipse(pen, 7, 7);
        }
    }

private:
    Shot m_shot;
    bool m_penShown = true;
};

// Where the replay is, to drag.
class ReplayBar : public QWidget {
public:
    ReplayBar(QWidget *parent, std::function<void(double)> seek)
        : QWidget(parent)
        , m_seek(std::move(seek))
    {
        setCursor(Qt::PointingHandCursor);
    }
    void set(double part)
    {
        m_part = std::clamp(part, 0.0, 1.0);
        update();
    }
    QSize sizeHint() const override { return { kit::px(200), kit::px(22) }; }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        const double r = kit::px(6), h = kit::px(5);
        const QRectF track(r, (height() - h) / 2, width() - 2 * r, h);
        p.setBrush(kit::track());
        p.drawRoundedRect(track, h / 2, h / 2);
        p.setBrush(Theme::colors().accent);
        p.drawRoundedRect(QRectF(track.left(), track.top(), track.width() * m_part, h), h / 2, h / 2);
        p.drawEllipse(QPointF(track.left() + track.width() * m_part, height() / 2.0), r, r);
    }
    void mousePressEvent(QMouseEvent *event) override { pick(event); }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (event->buttons() & Qt::LeftButton)
            pick(event);
    }

private:
    void pick(QMouseEvent *event)
    {
        const double r = kit::px(6);
        m_seek(std::clamp((event->position().x() - r) / std::max(1.0, width() - 2 * r), 0.0, 1.0));
    }
    std::function<void(double)> m_seek;
    double m_part = 0;
};

namespace {
    const double kSpeeds[] = { 0, .25, .5, 1, 2, 4, 8, 16, 32, 64 }; // 0: one minute

    QString clockText(qint64 ms)
    {
        const qint64 s = ms / 1000;
        const auto two = [](qint64 v) { return QStringLiteral("%1").arg(v, 2, 10, QLatin1Char('0')); };
        return s >= 3600 ? QStringLiteral("%1:%2:%3").arg(s / 3600).arg(two(s / 60 % 60), two(s % 60))
                         : QStringLiteral("%1:%2").arg(s / 60).arg(two(s % 60));
    }
}

ReplayWindow::ReplayWindow(const QString &database, QWidget *parent)
    : QWidget(parent, Qt::Window)
    , m_database(database)
    , m_player(new Player(database, this))
{
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName("wpReplayWindow");
    const QString name = recordingName(database);
    setWindowTitle(name.isEmpty() ? tr("Replay") : tr("Replay: %1").arg(name));
    resize(kit::px(760), kit::px(780));
    setFocusPolicy(Qt::StrongFocus);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    m_picture = new ReplayPicture(this);
    layout->addWidget(m_picture, 1);

    m_controls = new QWidget(this);
    auto *rows = new QVBoxLayout(m_controls);
    rows->setContentsMargins(kit::px(10), kit::px(6), kit::px(10), kit::px(8));
    rows->setSpacing(kit::px(4));
    m_caption = new QLabel(m_controls);
    m_caption->setTextFormat(Qt::PlainText);
    m_caption->setMinimumWidth(1);
    rows->addWidget(m_caption);
    m_bar = new ReplayBar(m_controls, [this](double part) {
        m_position = part * m_time.length();
        want(m_time.stepAt(m_position));
    });
    rows->addWidget(m_bar);

    auto *buttons = new QHBoxLayout;
    const auto button = [&](const char *icon, const QString &tip, auto run) {
        auto *b = new kit::IconButton(icon, tip, m_controls);
        b->setFocusPolicy(Qt::NoFocus);
        connect(b, &QAbstractButton::clicked, this, run);
        buttons->addWidget(b);
        return b;
    };
    button("actions/prev", tr("Step back (Left)"), [this] { stepBy(-1); });
    m_play = button("actions/play", tr("Play or pause (Space)"), [this] { togglePlay(); });
    button("actions/next", tr("Step forward (Right)"), [this] { stepBy(1); });
    m_status = new QLabel(m_controls);
    m_status->setProperty("dim", true);
    m_status->setMinimumWidth(1);
    buttons->addWidget(m_status, 1);
    m_full = button("shell/fullscreen", tr("Full screen (F)"), [this] { toggleFullScreen(); });
    m_export = button("actions/export", tr("Export this recording"), [this] {
        auto *menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->addAction(tr("Export Video…"), this, [this] { exportRecordingVideo(this, m_database); });
        menu->addAction(tr("Export Dataset…"), this, [this] { exportRecordingDataset(this, m_database); });
        menu->popup(m_export->mapToGlobal(QPoint(0, 0)));
    });
    rows->addLayout(buttons);

    auto *options = new QHBoxLayout;
    m_speed = new kit::Choice(tr("Speed"), m_controls);
    m_speed->addItems({ tr("Auto"), "0.25x", "0.5x", "1x", "2x", "4x", "8x", "16x", "32x", "64x" });
    m_speed->setFocusPolicy(Qt::NoFocus);
    options->addWidget(m_speed, 2);
    const auto toggle = [&](const QString &text, bool on, const QString &tip) {
        auto *t = new kit::Toggle(text, m_controls);
        t->setChecked(on);
        t->setToolTip(tip);
        t->setFocusPolicy(Qt::NoFocus);
        options->addWidget(t, 1);
        return t;
    };
    m_skip = toggle(tr("Skip waiting"), true, tr("Leave out the times in which nothing was drawn."));
    m_text = toggle(tr("Text"), true, tr("Say below the picture what happens."));
    m_pen = toggle(tr("Pen"), true, tr("Show where the pen is."));
    rows->addLayout(options);
    layout->addWidget(m_controls);

    connect(m_skip, &QCheckBox::toggled, this, [this] { retime(); });
    connect(m_text, &QCheckBox::toggled, m_caption, &QWidget::setVisible);
    connect(m_pen, &QCheckBox::toggled, this, [this](bool on) { m_picture->setPenShown(on); });

    m_timer.setInterval(33);
    connect(&m_timer, &QTimer::timeout, this, &ReplayWindow::tick);
    connect(m_player, &Player::preview, this, [this](const QImage &image) {
        if (!m_shown) {
            Shot first;
            first.picture = image;
            m_picture->set(first);
        }
    });
    connect(m_player, &Player::opened, this, &ReplayWindow::opened);
    connect(m_player, &Player::shot, this, &ReplayWindow::showShot);
    // Only now: a small recording is read before this window is complete.
    m_player->open();
}

void ReplayWindow::opened(const QVector<StepInfo> &steps)
{
    m_steps = steps;
    if (steps.isEmpty()) {
        m_caption->setText(tr("This recording cannot be read."));
        m_picture->set({});
        return;
    }
    retime();
    // Starts at the end: the finished picture, and Play begins again.
    m_position = m_time.length();
    want(int(m_steps.size()));
}

void ReplayWindow::retime()
{
    const double part = m_time.length() ? m_position / m_time.length() : 0;
    m_time = Playtime(m_steps, m_skip->isChecked());
    m_position = part * m_time.length();
    updateStatus();
}

double ReplayWindow::speed() const
{
    const double chosen = kSpeeds[std::clamp(m_speed->currentIndex(), 0, 9)];
    return chosen > 0 ? chosen : m_time.speedFor(60);
}

void ReplayWindow::togglePlay()
{
    if (m_timer.isActive()) {
        m_timer.stop();
    } else if (!m_steps.isEmpty()) {
        if (m_position >= m_time.length()) {
            m_position = 0;
            want(m_time.stepAt(0));
        }
        m_clock.start();
        m_timer.start();
    }
    m_play->setIconName(m_timer.isActive() ? "actions/pause" : "actions/play");
}

void ReplayWindow::tick()
{
    m_position += m_clock.restart() * speed();
    if (m_position >= m_time.length()) {
        m_position = m_time.length();
        want(int(m_steps.size()));
        togglePlay();
        return;
    }
    want(m_time.stepAt(m_position));
}

void ReplayWindow::stepBy(int direction)
{
    if (m_steps.isEmpty())
        return;
    if (m_timer.isActive())
        togglePlay();
    int n = m_step;
    do
        n += direction;
    while (n > 1 && n < m_steps.size() && !m_steps[n - 1].changes && !m_steps[n - 1].penSamples);
    seek(n);
}

void ReplayWindow::seek(int step)
{
    if (m_steps.isEmpty())
        return;
    const int n = std::clamp(step, 1, int(m_steps.size()));
    m_position = m_time.endOf(n);
    want(n);
}

void ReplayWindow::want(int step)
{
    const bool changed = step != m_step || !m_shown;
    m_step = step;
    if (changed)
        refresh();
    updateStatus();
}

void ReplayWindow::refresh()
{
    if (!m_steps.isEmpty())
        m_player->show(m_step, m_picture->size() * m_picture->devicePixelRatioF());
}

void ReplayWindow::showShot(const Shot &shot)
{
    m_shown = shot.step;
    m_picture->set(shot);
    m_caption->setText(describeStep(shot.action, shot.ai));
    updateStatus();
}

void ReplayWindow::updateStatus()
{
    if (m_steps.isEmpty())
        return;
    m_bar->set(m_time.length() ? m_position / m_time.length() : 1);
    m_status->setText(tr("%1 / %2   step %3 of %4")
            .arg(clockText(qint64(m_position / speed())), clockText(qint64(m_time.length() / speed())))
            .arg(QLocale().toString(m_step), QLocale().toString(int(m_steps.size()))));
}

void ReplayWindow::toggleFullScreen()
{
    setWindowState(windowState() ^ Qt::WindowFullScreen);
}

void ReplayWindow::keyPressEvent(QKeyEvent *event)
{
    switch (event->key()) {
    case Qt::Key_Space:
        togglePlay();
        break;
    case Qt::Key_Left:
        stepBy(-1);
        break;
    case Qt::Key_Right:
        stepBy(1);
        break;
    case Qt::Key_Home:
        seek(1);
        break;
    case Qt::Key_End:
        seek(int(m_steps.size()));
        break;
    case Qt::Key_F:
    case Qt::Key_F11:
        toggleFullScreen();
        break;
    case Qt::Key_Escape:
        if (isFullScreen())
            toggleFullScreen();
        else
            close();
        break;
    default:
        QWidget::keyPressEvent(event);
    }
}

void ReplayWindow::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    // After the layout has placed the picture.
    QTimer::singleShot(0, this, [this] { refresh(); });
}

} // namespace wp::agent
