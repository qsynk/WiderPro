#include "panels/reference/ReferencePanel.h"

#include "app/Preferences.h"
#include "app/Theme.h"
#include "core/Document.h"
#include "io/import/ImageImport.h"
#include "panels/reference/ReferenceOps.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QListWidget>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace wp {

class ImageView : public QWidget {
    Q_OBJECT

public:
    explicit ImageView(QWidget *parent)
        : QWidget(parent)
    {
        setFocusPolicy(Qt::StrongFocus);
        setAcceptDrops(true);
        setMinimumSize(80, 80);
    }

    void setImage(const QImage &img)
    {
        m_image = img;
        fit();
    }
    bool hasImage() const { return !m_image.isNull(); }
    void setMirror(bool on)
    {
        m_mirror = on;
        update();
    }
    void setPicking(bool on)
    {
        m_picking = on;
        setCursor(on ? Qt::CrossCursor : Qt::OpenHandCursor);
    }

    void fit()
    {
        if (m_image.isNull() || width() < 2 || height() < 2) {
            m_zoom = 1;
            m_pan = {};
            update();
            return;
        }
        m_zoom = std::min(double(width()) / m_image.width(), double(height()) / m_image.height()) * 0.95;
        m_pan = {};
        update();
    }
    void actualSize()
    {
        m_zoom = 1;
        m_pan = {};
        update();
    }

signals:
    void colorPicked(const QColor &color);
    void imageDropped(const QImage &image, const QString &path);

protected:
    QPointF imageToView(const QPointF &p) const
    {
        const QPointF c(m_image.width() / 2.0, m_image.height() / 2.0);
        QPointF d = (p - c) * m_zoom;
        if (m_mirror)
            d.setX(-d.x());
        return QPointF(width() / 2.0, height() / 2.0) + m_pan + d;
    }
    QPointF viewToImage(const QPointF &v) const
    {
        QPointF d = v - QPointF(width() / 2.0, height() / 2.0) - m_pan;
        if (m_mirror)
            d.setX(-d.x());
        return QPointF(m_image.width() / 2.0, m_image.height() / 2.0) + d / m_zoom;
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(), Theme::colors().base);
        if (m_image.isNull()) {
            p.setPen(Theme::colors().textDim);
            p.drawText(rect().adjusted(12, 12, -12, -12), Qt::AlignCenter | Qt::TextWordWrap,
                tr("Drop, paste (Ctrl+V) or load a reference image."));
            return;
        }
        p.setRenderHint(QPainter::SmoothPixmapTransform, m_zoom < 1.0);
        p.translate(QPointF(width() / 2.0, height() / 2.0) + m_pan);
        p.scale(m_mirror ? -m_zoom : m_zoom, m_zoom);
        p.drawImage(QPointF(-m_image.width() / 2.0, -m_image.height() / 2.0), m_image);
    }

    void wheelEvent(QWheelEvent *e) override
    {
        if (m_image.isNull())
            return;
        const double f = std::pow(1.0015, e->angleDelta().y());
        const QPointF anchor = viewToImage(e->position());
        m_zoom = std::clamp(m_zoom * f, 0.02, 64.0);
        m_pan += e->position() - imageToView(anchor); // Keep the point under the cursor fixed
        update();
        e->accept();
    }

    void mousePressEvent(QMouseEvent *e) override
    {
        setFocus();
        if (e->button() == Qt::LeftButton && m_picking && hasImage()) {
            pickAt(e->position());
            m_sampling = true;
        } else if (e->button() == Qt::LeftButton || e->button() == Qt::MiddleButton) {
            m_dragging = true;
            m_last = e->position();
            setCursor(Qt::ClosedHandCursor);
        }
    }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (m_dragging) {
            m_pan += e->position() - m_last;
            m_last = e->position();
            update();
        } else if (m_sampling && (e->buttons() & Qt::LeftButton) && hasImage()) {
            pickAt(e->position()); // only tracks the colour under the cursor
        }
    }
    void mouseReleaseEvent(QMouseEvent *) override
    {
        if (m_sampling) {
            // One swatch (and one undo step) per drag, committed on release.
            m_sampling = false;
            if (m_pending.isValid())
                emit colorPicked(m_pending);
            m_pending = QColor();
        }
        if (m_dragging) {
            m_dragging = false;
            setCursor(m_picking ? Qt::CrossCursor : Qt::OpenHandCursor);
        }
    }
    void resizeEvent(QResizeEvent *) override
    {
        if (!m_sized) {
            m_sized = true;
            fit();
        }
    }
    bool event(QEvent *e) override
    {
        if (e->type() == QEvent::ShortcutOverride) {
            auto *k = static_cast<QKeyEvent *>(e);
            if (k->matches(QKeySequence::Paste)) {
                e->accept();
                return true;
            }
        }
        return QWidget::event(e);
    }
    void keyPressEvent(QKeyEvent *e) override
    {
        if (e->matches(QKeySequence::Paste)) {
            const QImage img = QApplication::clipboard()->image();
            if (!img.isNull())
                emit imageDropped(img, QString());
            return;
        }
        QWidget::keyPressEvent(e);
    }
    void dragEnterEvent(QDragEnterEvent *e) override
    {
        if (e->mimeData()->hasUrls() || e->mimeData()->hasImage())
            e->acceptProposedAction();
    }
    void dropEvent(QDropEvent *e) override
    {
        if (e->mimeData()->hasUrls()) {
            for (const QUrl &u : e->mimeData()->urls())
                if (u.isLocalFile() && io::isSupportedImageFile(u.toLocalFile())) {
                    const QImage img = io::loadImageFile(u.toLocalFile(), QSize(2048, 2048));
                    if (!img.isNull())
                        emit imageDropped(img, u.toLocalFile());
                }
        } else if (e->mimeData()->hasImage()) {
            emit imageDropped(qvariant_cast<QImage>(e->mimeData()->imageData()), QString());
        }
        e->acceptProposedAction();
    }

private:
    void pickAt(const QPointF &v)
    {
        const QPointF ip = viewToImage(v);
        const int x = int(std::floor(ip.x())), y = int(std::floor(ip.y()));
        if (x < 0 || y < 0 || x >= m_image.width() || y >= m_image.height())
            return;
        m_pending = m_image.pixelColor(x, y);
    }

    QImage m_image;
    double m_zoom = 1;
    QPointF m_pan;
    bool m_mirror = false, m_picking = false, m_dragging = false, m_sized = false, m_sampling = false;
    QColor m_pending;
    QPointF m_last;
};

ReferencePanel::ReferencePanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_doc(ctx.doc)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(6, 6, 6, 6);
    v->setSpacing(4);

    auto *bar = new QHBoxLayout;
    bar->setSpacing(0); // Nine buttons in the narrowest column
    m_load = button(QStringLiteral("actions/import"), tr("Load reference pictures..."));
    m_folder = button(QStringLiteral("actions/folder"), tr("Load all pictures of a folder..."));
    m_prev = button(QStringLiteral("actions/prev"), tr("Previous picture (Left)"));
    m_next = button(QStringLiteral("actions/next"), tr("Next picture (Right)"));
    m_fit = button(QStringLiteral("actions/fit"), tr("Fit"));
    m_100 = button(QStringLiteral("actions/zoom-in"), tr("Actual size (100%)"));
    m_mirror = button(QStringLiteral("actions/mirror"), tr("Mirror"));
    m_mirror->setCheckable(true);
    m_pick = button(QStringLiteral("tools/dropper"), tr("Pick colour from image"));
    m_pick->setCheckable(true);
    m_close = button(QStringLiteral("actions/close"), tr("Take this picture off the list"));
    for (auto *b : { m_load, m_folder, m_prev, m_next, m_fit, m_100, m_mirror, m_pick })
        bar->addWidget(b);
    bar->addStretch();
    bar->addWidget(m_close);
    v->addLayout(bar);

    m_view = new ImageView(this);
    m_view->setCursor(Qt::OpenHandCursor);
    m_view->installEventFilter(this);
    v->addWidget(m_view, 1);

    // The list, as small pictures in one row.
    m_strip = new QListWidget(this);
    m_strip->setViewMode(QListView::IconMode);
    m_strip->setFlow(QListView::LeftToRight);
    m_strip->setWrapping(false);
    m_strip->setMovement(QListView::Static);
    m_strip->setIconSize({ 56, 42 });
    m_strip->setFixedHeight(66);
    m_strip->setSpacing(2);
    m_strip->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_strip->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_strip->installEventFilter(this);
    v->addWidget(m_strip);

    connect(m_load, &QToolButton::clicked, this, &ReferencePanel::chooseFiles);
    connect(m_folder, &QToolButton::clicked, this, &ReferencePanel::chooseFolder);
    connect(m_prev, &QToolButton::clicked, this, [this] { step(-1); });
    connect(m_next, &QToolButton::clicked, this, [this] { step(1); });
    connect(m_fit, &QToolButton::clicked, m_view, &ImageView::fit);
    connect(m_100, &QToolButton::clicked, m_view, &ImageView::actualSize);
    connect(m_mirror, &QToolButton::toggled, m_view, &ImageView::setMirror);
    connect(m_pick, &QToolButton::toggled, m_view, &ImageView::setPicking);
    connect(m_close, &QToolButton::clicked, this, &ReferencePanel::closeCurrent);
    connect(m_strip, &QListWidget::currentRowChanged, this, &ReferencePanel::showPicture);
    connect(m_view, &ImageView::colorPicked, this,
        [this](const QColor &c) { reference::pickColor(m_doc, c); });
    connect(m_view, &ImageView::imageDropped, this, [this](const QImage &img, const QString &path) {
        addImage(img, path);
        showPicture(count() - 1);
        save();
    });
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, [this]() {
        for (auto *b : { m_load, m_folder, m_prev, m_next, m_fit, m_100, m_mirror, m_pick, m_close })
            b->setIcon(icon(b->property("iconName").toString()));
        m_view->update();
    });
    m_draw.setInterval(0);
    connect(&m_draw, &QTimer::timeout, this, &ReferencePanel::drawOne);

    // Restore remembered files.
    const QStringList files
        = Preferences::instance()->value(QStringLiteral("reference/files")).toStringList();
    for (const QString &f : files)
        if (QFileInfo::exists(f))
            addItem({ f, {}, false });
    if (count())
        showPicture(0);
    updateButtons();
}

QToolButton *ReferencePanel::button(const QString &iconName, const QString &tip)
{
    auto *b = new QToolButton(this);
    b->setIcon(icon(iconName));
    b->setToolTip(tip);
    b->setAutoRaise(true);
    b->setProperty("iconName", iconName);
    return b;
}

void ReferencePanel::chooseFiles()
{
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Load Reference Images"),
        Preferences::instance()->lastDirectory(), io::imageFileFilter());
    addFiles(files);
    if (!files.isEmpty())
        Preferences::instance()->setLastDirectory(QFileInfo(files.first()).absolutePath());
}

void ReferencePanel::chooseFolder()
{
    const QString dir = QFileDialog::getExistingDirectory(
        this, tr("Load Reference Folder"), Preferences::instance()->lastDirectory());
    if (dir.isEmpty())
        return;
    addFiles({ dir });
    Preferences::instance()->setLastDirectory(dir);
}

int ReferencePanel::addFiles(const QStringList &files)
{
    QStringList all;
    for (const QString &f : files) {
        const QFileInfo fi(f);
        if (!fi.isDir()) {
            all << fi.absoluteFilePath();
            continue;
        }
        QStringList inside;
        for (const QFileInfo &one : QDir(f).entryInfoList(QDir::Files))
            inside << one.absoluteFilePath();
        all << io::naturalSorted(inside);
    }
    const int first = count();
    int added = 0;
    for (const QString &f : std::as_const(all)) {
        if (count() >= 500)
            break;
        if (!io::isSupportedImageFile(f) || !QFileInfo::exists(f))
            continue;
        const bool have = std::any_of(m_items.cbegin(), m_items.cend(), [&](const Item &i) { return i.path == f; });
        if (!have) {
            addItem({ f, {}, false });
            ++added;
        }
    }
    if (added) {
        showPicture(first);
        save();
    }
    return added;
}

void ReferencePanel::addImage(const QImage &image, const QString &path)
{
    if (!image.isNull())
        addItem({ path, path.isEmpty() ? image.convertToFormat(QImage::Format_ARGB32_Premultiplied) : QImage(), false });
}

void ReferencePanel::addItem(const Item &item)
{
    const QString title = item.path.isEmpty() ? tr("Pasted %1").arg(++m_pasteCount)
                                              : QFileInfo(item.path).completeBaseName();
    m_items.push_back(item);
    const QSignalBlocker quiet(m_strip);
    auto *row = new QListWidgetItem(m_strip);
    row->setToolTip(title);
    row->setSizeHint({ 60, 48 });
    m_draw.start();
    updateButtons();
}

void ReferencePanel::drawOne()
{
    for (int i = 0; i < count(); ++i) {
        if (m_items[i].pictured)
            continue;
        m_items[i].pictured = true;
        const QImage img = m_items[i].path.isEmpty() ? m_items[i].pasted
                                                     : io::loadImageFile(m_items[i].path, QSize(128, 128));
        if (!img.isNull())
            m_strip->item(i)->setIcon(QIcon(QPixmap::fromImage(
                img.scaled(112, 84, Qt::KeepAspectRatio, Qt::SmoothTransformation))));
        return;
    }
    m_draw.stop();
}

void ReferencePanel::showPicture(int index)
{
    if (index < 0 || index >= count()) {
        m_current = -1;
        m_view->setImage({});
    } else {
        m_current = index;
        const Item &item = m_items[index];
        m_view->setImage(item.path.isEmpty()
                ? item.pasted
                : io::loadImageFile(item.path, QSize(2048, 2048))
                      .convertToFormat(QImage::Format_ARGB32_Premultiplied));
        const QSignalBlocker quiet(m_strip);
        m_strip->setCurrentRow(index);
        m_strip->scrollToItem(m_strip->item(index));
    }
    updateButtons();
}

void ReferencePanel::step(int by)
{
    if (count())
        showPicture(((m_current + by) % count() + count()) % count());
}

void ReferencePanel::closeCurrent()
{
    const int i = m_current;
    if (i < 0 || i >= count())
        return;
    m_items.removeAt(i);
    {
        const QSignalBlocker quiet(m_strip);
        delete m_strip->takeItem(i);
    }
    showPicture(std::min(i, count() - 1));
    save();
}

void ReferencePanel::save()
{
    QStringList files;
    for (const Item &i : std::as_const(m_items))
        if (!i.path.isEmpty())
            files << i.path;
    Preferences::instance()->setValue(QStringLiteral("reference/files"), files);
}

void ReferencePanel::updateButtons()
{
    for (auto *b : { m_fit, m_100, m_mirror, m_pick, m_close })
        b->setEnabled(m_current >= 0);
    for (auto *b : { m_prev, m_next })
        b->setEnabled(count() > 1);
    m_strip->setVisible(count() > 1);
}

bool ReferencePanel::eventFilter(QObject *watched, QEvent *event)
{
    // Left and Right leaf through, here and not in the timeline.
    if (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) {
        const auto *key = static_cast<QKeyEvent *>(event);
        if (key->modifiers() == Qt::NoModifier && (key->key() == Qt::Key_Left || key->key() == Qt::Key_Right)) {
            if (event->type() == QEvent::KeyPress)
                step(key->key() == Qt::Key_Left ? -1 : 1);
            event->accept();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

WP_REGISTER_PANEL({ "reference", QT_TRANSLATE_NOOP("wp::Panels", "Reference"),
    Qt::RightDockWidgetArea, false, 50, "right-bottom",
    [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new ReferencePanel(ctx, parent);
    } })

} // namespace wp

#include "ReferencePanel.moc"
