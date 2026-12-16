// Reference: image viewer with tabs, zoom/pan, mirror and a colour eyedropper.

#include "app/Preferences.h"
#include "app/Theme.h"
#include "core/Document.h"
#include "io/import/ImageImport.h"
#include "panels/PanelRegistry.h"
#include "panels/reference/ReferenceOps.h"

#include <QApplication>
#include <QClipboard>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QTabBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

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

} // namespace

class ReferencePanel : public QWidget {
    Q_OBJECT

public:
    ReferencePanel(const AppContext &ctx, QWidget *parent)
        : QWidget(parent)
        , m_doc(ctx.doc)
    {
        auto *v = new QVBoxLayout(this);
        v->setContentsMargins(6, 6, 6, 6);
        v->setSpacing(4);

        auto *bar = new QHBoxLayout;
        bar->setSpacing(2);
        m_load = button(QStringLiteral("actions/import"), tr("Load reference image..."));
        m_fit = button(QStringLiteral("actions/fit"), tr("Fit"));
        m_100 = button(QStringLiteral("actions/zoom"), tr("Actual size (100%)"));
        m_mirror = button(QStringLiteral("actions/mirror"), tr("Mirror"));
        m_mirror->setCheckable(true);
        m_pick = button(QStringLiteral("tools/dropper"), tr("Pick colour from image"));
        m_pick->setCheckable(true);
        m_close = button(QStringLiteral("actions/close"), tr("Close this reference"));
        for (auto *b : { m_load, m_fit, m_100, m_mirror, m_pick })
            bar->addWidget(b);
        bar->addStretch();
        bar->addWidget(m_close);
        v->addLayout(bar);

        m_tabs = new QTabBar(this);
        m_tabs->setExpanding(false);
        m_tabs->setUsesScrollButtons(true);
        m_tabs->setDrawBase(false);
        v->addWidget(m_tabs);

        m_view = new ImageView(this);
        m_view->setCursor(Qt::OpenHandCursor);
        v->addWidget(m_view, 1);

        connect(m_load, &QToolButton::clicked, this, &ReferencePanel::chooseFiles);
        connect(m_fit, &QToolButton::clicked, m_view, &ImageView::fit);
        connect(m_100, &QToolButton::clicked, m_view, &ImageView::actualSize);
        connect(m_mirror, &QToolButton::toggled, m_view, &ImageView::setMirror);
        connect(m_pick, &QToolButton::toggled, m_view, &ImageView::setPicking);
        connect(m_close, &QToolButton::clicked, this, [this]() { closeTab(m_tabs->currentIndex()); });
        connect(m_tabs, &QTabBar::currentChanged, this, [this](int i) { showTab(i); });
        connect(m_view, &ImageView::colorPicked, this,
            [this](const QColor &c) { reference::pickColor(m_doc, c); });
        connect(m_view, &ImageView::imageDropped, this,
            [this](const QImage &img, const QString &path) { addImage(img, path, true); });
        connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, [this]() {
            for (auto *b : { m_load, m_fit, m_100, m_mirror, m_pick, m_close })
                b->setIcon(icon(b->property("iconName").toString()));
            m_view->update();
        });

        // Restore remembered files.
        const QStringList files
            = Preferences::instance()->value(QStringLiteral("reference/files")).toStringList();
        for (const QString &f : files)
            if (QFileInfo::exists(f)) {
                const QImage img = io::loadImageFile(f, QSize(2048, 2048));
                if (!img.isNull())
                    addImage(img, f, false);
            }
        updateButtons();
    }

private:
    QToolButton *button(const QString &iconName, const QString &tip)
    {
        auto *b = new QToolButton(this);
        b->setIcon(icon(iconName));
        b->setToolTip(tip);
        b->setAutoRaise(true);
        b->setProperty("iconName", iconName);
        return b;
    }

    void chooseFiles()
    {
        const QStringList files = QFileDialog::getOpenFileNames(this, tr("Load Reference Images"),
            Preferences::instance()->lastDirectory(), io::imageFileFilter());
        for (const QString &f : files) {
            const QImage img = io::loadImageFile(f, QSize(2048, 2048));
            if (!img.isNull())
                addImage(img, f, true);
        }
        if (!files.isEmpty())
            Preferences::instance()->setLastDirectory(QFileInfo(files.first()).absolutePath());
    }

    void addImage(const QImage &img, const QString &path, bool select)
    {
        if (img.isNull())
            return;
        const QString title = path.isEmpty() ? tr("Pasted %1").arg(++m_pasteCount)
                                             : QFileInfo(path).completeBaseName();
        m_images.push_back(img.convertToFormat(QImage::Format_ARGB32_Premultiplied));
        m_paths.push_back(path);
        const int idx = m_tabs->addTab(title);
        m_tabs->setTabToolTip(idx, path);
        if (select || m_tabs->count() == 1)
            m_tabs->setCurrentIndex(idx);
        save();
        updateButtons();
    }

    void closeTab(int i)
    {
        if (i < 0 || i >= m_images.size())
            return;
        m_images.removeAt(i);
        m_paths.removeAt(i);
        m_tabs->removeTab(i);
        showTab(m_tabs->currentIndex());
        save();
        updateButtons();
    }

    void showTab(int i)
    {
        m_view->setImage(i >= 0 && i < m_images.size() ? m_images[i] : QImage());
    }

    void save()
    {
        QStringList files;
        for (const QString &p : std::as_const(m_paths))
            if (!p.isEmpty())
                files << p;
        Preferences::instance()->setValue(QStringLiteral("reference/files"), files);
    }

    void updateButtons()
    {
        const bool any = !m_images.isEmpty();
        for (auto *b : { m_fit, m_100, m_mirror, m_pick, m_close })
            b->setEnabled(any);
        m_tabs->setVisible(m_tabs->count() > 1);
    }

    QPointer<Document> m_doc;
    QToolButton *m_load, *m_fit, *m_100, *m_mirror, *m_pick, *m_close;
    QTabBar *m_tabs;
    ImageView *m_view;
    QVector<QImage> m_images;
    QStringList m_paths;
    int m_pasteCount = 0;
};

WP_REGISTER_PANEL({ "reference", QT_TRANSLATE_NOOP("wp::Panels", "Reference"),
    Qt::RightDockWidgetArea, false, 50, "right-bottom",
    [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new ReferencePanel(ctx, parent);
    } })

} // namespace wp

#include "ReferencePanel.moc"
