#include "app/DropTarget.h"
#include "app/space/SpaceInsert.h"
#include "panels/library/LibraryStore.h"

#include "app/Theme.h"
#include "app/pageimport/PageImportCard.h"
#include "app/sound/SoundFiles.h"
#include "canvas/CanvasView.h"
#include "core/BrushLibrary.h"
#include "core/Document.h"
#include "core/Pages.h"
#include "io/brushes/BrushImport.h"
#include "io/import/ImageImport.h"
#include "tools/ToolManager.h"
#include "tools/select/SelectionSupport.h"

#include <QApplication>
#include <QClipboard>
#include <QDropEvent>
#include <QFileInfo>
#include <QMainWindow>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QtConcurrent>

#include <cmath>

namespace wp {

namespace {

    bool ends(const QString &path, std::initializer_list<const char *> suffixes)
    {
        const QString own = QFileInfo(path).suffix().toLower();
        for (const char *s : suffixes)
            if (own == QLatin1String(s))
                return true;
        return false;
    }
    bool isProject(const QString &path) { return ends(path, { "wpro", "wpkg", "clip" }); }
    bool isBrush(const QString &path) { return isBrushFile(path) || ends(path, { "zip" }); }

    QStringList localFiles(const QMimeData *mime)
    {
        QStringList out;
        for (const QUrl &url : mime->urls())
            if (url.isLocalFile())
                out << url.toLocalFile();
        return out;
    }

    // Says what happens, over the canvas.
    class Hint : public QWidget {
    public:
        explicit Hint(QWidget *parent)
            : QWidget(parent)
        {
            setAttribute(Qt::WA_TransparentForMouseEvents);
        }

    protected:
        void paintEvent(QPaintEvent *) override
        {
            const auto &c = Theme::colors();
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            QColor veil = c.accent;
            veil.setAlpha(28);
            p.setBrush(veil);
            p.setPen(QPen(c.accent, 2, Qt::DashLine));
            p.drawRoundedRect(QRectF(rect()).adjusted(6, 6, -6, -6), 12, 12);
            QFont f = font();
            f.setPointSizeF(f.pointSizeF() * 1.3);
            p.setFont(f);
            const QString text = DropTarget::tr("Drop it where it belongs");
            QRectF plate = QFontMetricsF(f).boundingRect(text).adjusted(-18, -10, 18, 10);
            plate.moveCenter({ width() / 2.0, height() - 48.0 });
            p.setPen(Qt::NoPen);
            p.setBrush(c.panel);
            p.drawRoundedRect(plate, 10, 10);
            p.setPen(c.text);
            p.drawText(plate, Qt::AlignCenter, text);
        }
    };

} // namespace

DropTarget::DropTarget(const AppContext &ctx, std::function<void(const QString &)> open)
    : QObject(ctx.window)
    , m_ctx(ctx)
    , m_open(std::move(open))
{
    for (QWidget *w : { static_cast<QWidget *>(ctx.canvas), static_cast<QWidget *>(ctx.window) })
        if (w) {
            w->setAcceptDrops(true);
            w->installEventFilter(this);
        }
}

bool DropTarget::takes(const QMimeData *mime)
{
    for (const QString &f : localFiles(mime))
        if (isProject(f) || isBrush(f) || isSoundFile(f) || io::isSupportedImageFile(f)
            || space::isModelFile(f))
            return true;
    return library::takesDrag(mime) || mime->hasImage(); // From a browser
}

void DropTarget::showHint(bool on)
{
    if (!m_ctx.canvas)
        return;
    if (!m_hint)
        m_hint = new Hint(m_ctx.canvas);
    m_hint->setGeometry(m_ctx.canvas->rect());
    m_hint->setVisible(on);
    m_hint->raise();
}

bool DropTarget::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::DragEnter:
    case QEvent::DragMove: {
        auto *e = static_cast<QDragMoveEvent *>(event);
        if (!takes(e->mimeData()))
            return false;
        // Never "move": the file stays where it is.
        e->setDropAction(Qt::CopyAction);
        e->accept();
        showHint(true);
        return true;
    }
    case QEvent::DragLeave:
        showHint(false);
        return false;
    case QEvent::Drop: {
        auto *e = static_cast<QDropEvent *>(event);
        showHint(false);
        if (!takes(e->mimeData()))
            return false;
        e->setDropAction(Qt::CopyAction);
        e->accept();
        drop(e->mimeData(), static_cast<QWidget *>(watched), e->position().toPoint());
        return true;
    }
    default:
        return false;
    }
}

bool DropTarget::drop(const QMimeData *mime, QWidget *on, const QPoint &pos)
{
    QStringList pictures, brushes, models;
    // A symbol or template from the Library, or its file: where it is dropped.
    if (library::takesDrag(mime) && m_ctx.doc) {
        const bool onCanvas = m_ctx.canvas && on == m_ctx.canvas;
        const QPointF stage = onCanvas ? m_ctx.canvas->mapToStage(pos)
                                       : m_ctx.doc->scene().cameraMatrixAt(m_ctx.doc->currentFrame()).map(QPointF());
        QString error;
        if (!library::drop(*m_ctx.doc, mime, stage, &error) && !error.isEmpty() && m_ctx.tools)
            emit m_ctx.tools->message(error, 4000);
        return true;
    }
    for (const QString &f : localFiles(mime)) {
        if (isProject(f)) {
            // The drag has to end before a question may open.
            const bool choose = m_ctx.doc && m_ctx.doc->scene().kind == ProjectKind::Animation && ends(f, { "wpro" });
            QMetaObject::invokeMethod(
                this,
                [this, f, choose, global = on->mapToGlobal(pos)]() {
                    if (!choose)
                        return m_open(f);
                    QMenu menu(m_ctx.window);
                    menu.addSection(QFileInfo(f).completeBaseName());
                    QAction *open = menu.addAction(tr("Open it"));
                    QAction *bring = menu.addAction(tr("Bring its pages into this animation..."));
                    QAction *chosen = menu.exec(global);
                    if (chosen == open)
                        m_open(f);
                    else if (chosen == bring)
                        bringPagesFromFile(m_ctx, f);
                },
                Qt::QueuedConnection);
            return true;
        }
        if (isSoundFile(f) && m_ctx.doc) {
            importSound(m_ctx.doc, m_ctx.window, f, m_ctx.doc->currentFrame());
            continue;
        }
        if (space::isModelFile(f))
            models << f;
        else if (isBrush(f))
            brushes << f;
        else if (io::isSupportedImageFile(f))
            pictures << f;
    }
    const auto say = [this](const QString &text) {
        if (m_ctx.tools)
            emit m_ctx.tools->message(text, 4000);
    };
    if (!brushes.isEmpty()) {
        int made = 0;
        for (const QString &f : std::as_const(brushes))
            made += int(BrushLibrary::instance()->importFile(f).size());
        say(made ? tr("%n brushes added", nullptr, made) : tr("This brush file cannot be read"));
    }
    if (!models.isEmpty() && m_ctx.doc) {
        space::openSpace(m_ctx);
        space::importModels(m_ctx, models);
        if (pictures.isEmpty())
            return true;
    }
    QPointF stage;
    const bool placed = on == m_ctx.canvas && m_ctx.canvas;
    if (placed)
        stage = m_ctx.canvas->mapToStage(pos);
    if (pictures.isEmpty()) {
        if (const QImage image = qvariant_cast<QImage>(mime->imageData()); !image.isNull()) {
            io::ImageImportOptions o;
            if (placed)
                o.at = stage;
            io::placeImage(m_ctx.doc, image, tr("Picture"), o);
        }
        return true;
    }
    const QPoint global = on->mapToGlobal(pos);
    QMetaObject::invokeMethod(
        this,
        [this, pictures, placed, stage, global, say]() {
            Several how = Several::Layers;
            if (pictures.size() > 1) {
                const ProjectKind kind = m_ctx.doc->scene().kind;
                QMenu menu(m_ctx.window);
                menu.addSection(tr("%n pictures", nullptr, int(pictures.size())));
                QAction *page = kind == ProjectKind::Animation ? nullptr
                    : menu.addAction(kind == ProjectKind::Slides ? tr("A slide for each")
                            : kind == ProjectKind::Webtoon       ? tr("Below each other, a part for each")
                                                                 : tr("A page for each"));
                QAction *frames = kind == ProjectKind::Animation ? menu.addAction(tr("A frame for each")) : nullptr;
                menu.addAction(tr("A layer for each"));
                menu.addSeparator();
                QAction *stop = menu.addAction(tr("Cancel"));
                QAction *chosen = menu.exec(global);
                if (!chosen || chosen == stop)
                    return;
                how = chosen == page && page ? Several::Pages : chosen == frames && frames ? Several::Frames : Several::Layers;
            }
            QString error;
            const int n = placeFiles(m_ctx, pictures, how, placed ? &stage : nullptr, &error);
            if (!error.isEmpty())
                say(error);
            else if (n == 1 && m_ctx.tools) {
                // Ready to be moved and sized.
                m_ctx.tools->setCurrentTool(QStringLiteral("transform"));
                say(tr("Placed on a layer of its own. Drag the corners to size it."));
            }
        },
        Qt::QueuedConnection);
    return true;
}

int DropTarget::placeFiles(const AppContext &ctx, const QStringList &files, Several how,
    const QPointF *stage, QString *error)
{
    Document &doc = *ctx.doc;
    const QStringList sorted = io::naturalSorted(files);
    if (how == Several::Frames) {
        QString why;
        const bool ok = io::importImageSequence(&doc, sorted, {}, true, &why);
        if (error && !ok)
            *error = why;
        return ok ? int(sorted.size()) : 0;
    }
    // Reading takes the time, so all cores do it, a few pictures at once.
    const QSize page(doc.scene().width, doc.scene().height);
    const qsizetype some = std::max(2, QThread::idealThreadCount());
    QStringList failed;
    int placed = 0;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    doc.beginMacro(tr("Import Pictures"));
    for (qsizetype i = 0; i < sorted.size(); i += some) {
        const QStringList now = sorted.mid(i, some);
        const QList<QImage> images = QtConcurrent::blockingMapped<QList<QImage>>(
            now, [page](const QString &f) { return io::loadImageFile(f, page); });
        for (qsizetype k = 0; k < now.size(); ++k) {
            const QImage &img = images[k];
            if (img.isNull()) {
                failed << QFileInfo(now[k]).fileName();
                continue;
            }
            io::ImageImportOptions o;
            if (how == Several::Pages) {
                // The first may use the page that is there, if it is empty.
                const bool empty = placed == 0 && doc.scene().contentEnd() < 0;
                if (!empty)
                    doc.addPage(doc.currentPage());
                if (doc.scene().kind == ProjectKind::Webtoon)
                    doc.setPageHeight(int(std::lround(double(img.height()) * doc.scene().width / img.width())));
                o.fillWidth = doc.scene().kind == ProjectKind::Webtoon;
            } else if (stage) {
                // Several land a little beside each other, so that each is seen.
                o.at = *stage + QPointF(24, 24) * placed;
            }
            if (io::placeImage(&doc, img, QFileInfo(now[k]).completeBaseName(), o))
                ++placed;
        }
    }
    doc.endMacro();
    QApplication::restoreOverrideCursor();
    if (!failed.isEmpty() && error)
        *error = tr("Could not read %1").arg(failed.mid(0, 4).join(QStringLiteral(", ")))
            + (failed.size() > 4 ? tr(" and %1 more").arg(failed.size() - 4) : QString());
    return placed;
}

bool DropTarget::paste(const AppContext &ctx)
{
    const QMimeData *mime = QApplication::clipboard()->mimeData();
    if (!mime || !ctx.doc || sel::clipboardHasArt())
        return false;
    QStringList pictures;
    for (const QString &f : localFiles(mime))
        if (io::isSupportedImageFile(f))
            pictures << f;
    if (!pictures.isEmpty())
        return placeFiles(ctx, pictures, Several::Layers) > 0;
    const Layer *l = ctx.doc->currentLayer();
    // A layer with pixels takes it as a floating selection.
    if (!mime->hasImage() || (l && l->isDrawingLayer() && !l->isEffectivelyLocked()
            && l->artMode[int(ctx.doc->currentArtLayer())] == ArtMode::Bitmap))
        return false;
    return io::placeImage(ctx.doc, qvariant_cast<QImage>(mime->imageData()), tr("Pasted"), {}) != nullptr;
}

} // namespace wp
