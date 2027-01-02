#include "panels/storyboard/StoryboardPanel.h"

#include "app/CommandRegistry.h"
#include "app/Theme.h"
#include "core/Document.h"
#include "app/sound/SoundPlayer.h"
#include "io/export/MovieSound.h"
#include "io/export/VideoEncoding.h"
#include "io/export/ExportWriters.h"
#include "render/Renderer.h"
#include "tools/ToolManager.h"
#include "widgets/OptionsForm.h"
#include "widgets/kit/Panel.h"

#include <QAbstractItemModel>
#include <QApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProgressDialog>
#include <QScrollArea>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

    constexpr int kTextRole = Qt::UserRole + 1;

    // Picture at the left; name and length, then action and dialogue beside it.
    class ShotDelegate : public QStyledItemDelegate {
    public:
        using QStyledItemDelegate::QStyledItemDelegate;
        QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
        {
            return QSize(kit::px(220), kit::px(70));
        }
        void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override
        {
            p->save();
            p->setRenderHint(QPainter::Antialiasing, true);
            p->setRenderHint(QPainter::SmoothPixmapTransform, true);
            const bool chosen = option.state & QStyle::State_Selected;
            const QRectF row = QRectF(option.rect).adjusted(2, 2, -2, -2);
            kit::drawRow(*p, row, chosen, option.state & QStyle::State_MouseOver);
            const QRectF room(row.left() + 4, row.top() + 4, kit::px(96), row.height() - 8);
            const QImage picture = index.data(Qt::DecorationRole).value<QImage>();
            if (!picture.isNull()) {
                const QSizeF fit = QSizeF(picture.size()).scaled(room.size(), Qt::KeepAspectRatio);
                p->drawImage(QRectF(room.left(), room.center().y() - fit.height() / 2, fit.width(), fit.height()),
                    picture);
            }
            const QRectF text(room.right() + 8, row.top() + 4, row.right() - room.right() - 12, row.height() - 8);
            const QStringList lines = index.data(kTextRole).toStringList();
            const double line = text.height() / 3;
            QColor dim = kit::rowText(chosen);
            for (int i = 0; i < lines.size() && i < 3; ++i) {
                QFont f = option.font;
                f.setBold(i == 0);
                p->setFont(f);
                dim.setAlphaF(i == 0 ? 1.0 : 0.75);
                kit::drawLabel(*p, QRectF(text.left(), text.top() + i * line, text.width(), line), lines[i], dim);
            }
            p->restore();
        }
    };

    // The picture of a shot with the camera's move drawn on it.
    QImage cardPicture(const Scene &s)
    {
        const double scale = std::min(1.0, kit::px(192) / double(s.width));
        QImage img = Renderer::renderFrame(s, 0, scale);
        QPolygonF from, to;
        if (storyboard::cameraMove(s, scale, &from, &to)) {
            QPainter p(&img);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(QPen(QColor(220, 50, 50), 2));
            to << to.first();
            p.drawPolyline(to);
            const QPointF a = from.boundingRect().center(), b = to.boundingRect().center();
            if (QLineF(a, b).length() > 4) {
                p.drawLine(a, b);
                QLineF head(b, a);
                head.setLength(8);
                for (const double turn : { 30.0, -30.0 }) {
                    QLineF side = head;
                    side.setAngle(head.angle() + turn);
                    p.drawLine(side);
                }
            } else {
                // A zoom: arrows from the corners of the first frame to the last.
                for (int i = 0; i < 4; ++i)
                    p.drawLine(from[i], to[i]);
            }
        }
        return img;
    }

} // namespace

StoryboardPanel::StoryboardPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
    , m_doc(ctx.doc)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(kit::px(2));

    m_bar = new kit::PanelBar(this);
    m_bar->add(QStringLiteral("actions/layer-add"), tr("New shot after this one"),
        [this] { m_doc->addPage(m_doc->currentPage()); });
    m_bar->add(QStringLiteral("storyboard/split"), tr("Split\nThe frames from the current one on become a shot of their own."),
        [this] {
            if (!storyboard::split(*m_doc, m_doc->currentFrame()))
                say(tr("Go to the frame where the second shot should begin."));
        });
    m_bar->add(QStringLiteral("storyboard/join"), tr("Join with the next shot"), [this] {
        QString why;
        if (!storyboard::join(*m_doc, m_doc->currentPage(), &why))
            say(why);
    });
    m_bar->add(QStringLiteral("actions/delete"), tr("Delete this shot"),
        [this] { m_doc->removePage(m_doc->currentPage()); });
    m_bar->addGap();
    m_playButton = m_bar->add(QStringLiteral("actions/play"), tr("Play all shots"),
        [this] { playAnimatic(!isPlaying()); });
    kit::IconButton *more = m_bar->addRight(QStringLiteral("actions/more"), tr("Export and bring in"));
    connect(more, &QToolButton::clicked, this, [this, more] {
        auto *menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->addAction(tr("PDF, six to a page..."), this, [this] { exportAs(storyboard::Layout::Grid); });
        menu->addAction(tr("PDF, four rows to a page..."), this, [this] { exportAs(storyboard::Layout::Rows); });
        menu->addAction(tr("PDF, one to a page..."), this, [this] { exportAs(storyboard::Layout::Large); });
        menu->addAction(tr("Video..."), this, &StoryboardPanel::exportVideo);
        menu->addSeparator();
        menu->addAction(tr("Bring in the pages of a drawing or webtoon..."), this, [this] {
            for (const CommandInfo &c : CommandRegistry::commands())
                if (c.id == QLatin1String("file.importPages"))
                    c.run(m_ctx);
        });
        menu->popup(more->mapToGlobal(QPoint(0, more->height())));
    });
    v->addWidget(m_bar);

    m_screen = new QLabel(this);
    m_screen->setAlignment(Qt::AlignCenter);
    m_screen->setMinimumHeight(kit::px(150));
    m_screen->hide();
    v->addWidget(m_screen);

    m_list = new QListWidget(this);
    m_list->setItemDelegate(new ShotDelegate(m_list));
    m_list->setMouseTracking(true);
    m_list->setDragDropMode(QAbstractItemView::InternalMove);
    m_list->setDefaultDropAction(Qt::MoveAction);
    kit::makeFlat(m_list);
    v->addWidget(m_list, 1);

    // The card of the open shot.
    auto *form = new OptionsForm(this);
    m_name = new QLineEdit(form);
    form->addWidget(tr("Name"), m_name);
    m_seconds = form->addSlider(tr("Length"), 0.1, 30, 2, 1, [this](double seconds) {
        if (!m_updating)
            storyboard::setLength(*m_doc, m_doc->scene().timelineName,
                int(std::lround(seconds * m_doc->scene().fps)));
    }, tr(" s"));
    const auto text = [&](const QString &label, storyboard::Text which) {
        auto *edit = new QPlainTextEdit(form);
        edit->setPlaceholderText(label);
        edit->setTabChangesFocus(true);
        edit->setFixedHeight(kit::px(44));
        form->addFullWidthWidget(edit);
        connect(edit, &QPlainTextEdit::textChanged, this, [this, edit, which] {
            if (!m_updating)
                storyboard::setText(*m_doc, m_doc->scene().timelineName, which, edit->toPlainText());
        });
        return edit;
    };
    m_action = text(tr("What happens"), storyboard::Text::Action);
    m_dialogue = text(tr("What is said"), storyboard::Text::Dialogue);
    m_notes = text(tr("Notes"), storyboard::Text::Notes);
    v->addWidget(form);

    connect(m_name, &QLineEdit::editingFinished, this, [this] {
        if (!m_updating && m_name->text().trimmed() != m_doc->scene().timelineName)
            m_doc->renamePage(m_doc->currentPage(), m_name->text());
    });
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        if (!m_updating && row >= 0 && row != m_doc->currentPage())
            QTimer::singleShot(0, this, [this, row] { m_doc->goToPage(row); });
    });
    connect(m_list->model(), &QAbstractItemModel::rowsMoved, this,
        [this](const QModelIndex &, int from, int, const QModelIndex &, int to) {
            // After the view has finished its drag.
            QTimer::singleShot(0, this, [this, from, to] { m_doc->movePage(from, to > from ? to - 1 : to); });
        });
    m_later.setSingleShot(true);
    m_later.setInterval(150);
    connect(&m_later, &QTimer::timeout, this, &StoryboardPanel::refresh);
    const auto later = [this] {
        if (isVisible())
            m_later.start();
    };
    connect(m_doc, &Document::sceneChanged, this, later);
    connect(m_doc, &Document::pagesChanged, this, later);
    connect(m_doc, &Document::documentReset, this, [this, later] {
        playAnimatic(false);
        later();
    });
    connect(&m_play, &QTimer::timeout, this, &StoryboardPanel::tick);
    refresh();
}

QStringList StoryboardPanel::names() const
{
    QStringList out;
    for (int i = 0; i < m_list->count(); ++i)
        out << m_list->item(i)->data(kTextRole).toStringList().value(0).section(QLatin1Char(' '), 1);
    return out;
}

void StoryboardPanel::refresh()
{
    if (!m_doc)
        return;
    m_updating = true;
    const QStringList shots = storyboard::shots(*m_doc);
    while (m_list->count() > shots.size())
        delete m_list->takeItem(m_list->count() - 1);
    while (m_list->count() < shots.size())
        m_list->addItem(new QListWidgetItem);
    for (int i = 0; i < shots.size(); ++i) {
        const Scene &s = *storyboard::shot(*m_doc, shots[i]);
        QListWidgetItem *item = m_list->item(i);
        item->setData(Qt::DecorationRole, cardPicture(s));
        item->setData(kTextRole, QStringList { QStringLiteral("%1. %2").arg(i + 1).arg(shots[i]),
            tr("%1 s").arg(s.frameCount / s.fps, 0, 'f', 1) + (s.shotAction.isEmpty() ? QString() : QStringLiteral("  ") + s.shotAction.simplified()),
            s.shotDialogue.simplified() });
    }
    m_list->setCurrentRow(m_doc->currentPage());
    showShot();
    m_updating = false;
}

void StoryboardPanel::showShot()
{
    const Scene &s = m_doc->scene();
    const auto fill = [](QPlainTextEdit *edit, const QString &text) {
        if (edit->toPlainText() != text)
            edit->setPlainText(text);
    };
    if (!m_name->hasFocus() || !m_name->isModified())
        m_name->setText(s.timelineName);
    m_seconds->setValue(s.frameCount / s.fps);
    fill(m_action, s.shotAction);
    fill(m_dialogue, s.shotDialogue);
    fill(m_notes, s.pageNotes);
}

void StoryboardPanel::playAnimatic(bool on)
{
    m_play.stop();
    if (m_sound)
        m_sound->stop();
    m_animatic.reset();
    m_screen->setVisible(on);
    m_playButton->setIconName(on ? QStringLiteral("actions/stop") : QStringLiteral("actions/play"));
    if (!on || !m_doc)
        return;
    m_animatic = std::make_unique<storyboard::Animatic>(*m_doc);
    m_frame = -1;
    if (!m_sound)
        m_sound = new SoundPlayer(this);
    m_sound->start(m_animatic->sound(),
        { m_animatic->fps(), 1, 0, m_animatic->frameCount() - 1, 0, false });
    m_since.start();
    m_play.start(std::max(1, int(1000.0 / m_animatic->fps() / 2)));
    tick();
}

void StoryboardPanel::tick()
{
    if (!m_animatic)
        return playAnimatic(false);
    // The picture follows the sound, or the clock where nothing sounds.
    const int heard = m_sound->frame();
    const int now = heard >= 0 ? heard : int(m_since.elapsed() * m_animatic->fps() / 1000);
    if (now >= m_animatic->frameCount())
        return playAnimatic(false);
    if (now == m_frame)
        return;
    m_frame = now;
    const int shot = m_animatic->shotAt(m_frame);
    const qreal dpr = devicePixelRatioF();
    QImage img = m_animatic->frame(m_frame, QSize(m_screen->width(), m_screen->height()) * dpr);
    // What is said lies over the foot of the picture.
    const QString said = m_animatic->shot(shot).shotDialogue.simplified();
    if (!said.isEmpty()) {
        QPainter p(&img);
        const QRect foot(0, img.height() - int(36 * dpr), img.width(), int(36 * dpr));
        p.fillRect(foot, QColor(0, 0, 0, 150));
        p.setPen(Qt::white);
        p.drawText(foot, Qt::AlignCenter | Qt::TextWordWrap, said);
    }
    img.setDevicePixelRatio(dpr);
    m_screen->setPixmap(QPixmap::fromImage(img));
    m_updating = true;
    m_list->setCurrentRow(shot);
    m_updating = false;
}

void StoryboardPanel::exportAs(storyboard::Layout layout)
{
    QString path = QFileDialog::getSaveFileName(this, tr("Export Storyboard"), {}, tr("PDF (*.pdf)"));
    if (path.isEmpty())
        return;
    if (!path.endsWith(QLatin1String(".pdf"), Qt::CaseInsensitive))
        path += QStringLiteral(".pdf");
    QString why;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = storyboard::exportPdf(*m_doc, path, layout, &why);
    QApplication::restoreOverrideCursor();
    say(ok ? tr("Saved %1").arg(QFileInfo(path).fileName()) : why);
}

void StoryboardPanel::exportVideo()
{
    const QString ffmpeg = io::findFfmpeg();
    if (ffmpeg.isEmpty()) {
        say(io::ffmpegMissingMessage());
        return;
    }
    QString path = QFileDialog::getSaveFileName(this, tr("Export Animatic"), {}, tr("Video (*.mp4)"));
    if (path.isEmpty())
        return;
    if (!path.endsWith(QLatin1String(".mp4"), Qt::CaseInsensitive))
        path += QStringLiteral(".mp4");
    const storyboard::Animatic animatic(*m_doc);
    const Scene &first = animatic.shot(0);
    const QSize size(first.width / 2 * 2, first.height / 2 * 2);
    io::MovieSound sound;
    if (const QString why = sound.prepare(animatic.sound(), 0, animatic.frameCount() - 1); !why.isEmpty()) {
        say(why);
        return;
    }
    QProgressDialog progress(tr("Writing the video..."), tr("Cancel"), 0, animatic.frameCount(), this);
    progress.setWindowModality(Qt::WindowModal);
    const io::Encoding result = io::encodeMp4(ffmpeg, path, size, animatic.fps(), animatic.frameCount(),
        io::VideoChoice::load(), [&](int i) { return animatic.frame(i, size); },
        [&](int i) {
            progress.setValue(i);
            QApplication::processEvents();
            return !progress.wasCanceled();
        },
        [&] { return progress.wasCanceled(); }, sound.path());
    say(result.ok ? tr("Saved %1").arg(QFileInfo(path).fileName()) : result.error);
}

void StoryboardPanel::say(const QString &text)
{
    if (m_ctx.tools)
        emit m_ctx.tools->message(text, 4000);
}

void StoryboardPanel::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    m_later.start();
}

void StoryboardPanel::hideEvent(QHideEvent *event)
{
    playAnimatic(false);
    QWidget::hideEvent(event);
}

WP_REGISTER_PANEL({ "storyboard", QT_TRANSLATE_NOOP("wp::Panels", "Storyboard"), Qt::LeftDockWidgetArea,
    false, 45, "left", [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new StoryboardPanel(ctx, parent);
    } })

} // namespace wp
