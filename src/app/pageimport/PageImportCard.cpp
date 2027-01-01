#include "app/pageimport/PageImportCard.h"

#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/Preferences.h"
#include "app/welcome/ScenePresets.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/Pages.h"
#include "core/Scene.h"
#include "io/ProjectIO.h"
#include "render/Renderer.h"
#include "tools/inkpaint/FillOps.h"
#include "widgets/OptionsForm.h"
#include "widgets/kit/Kit.h"
#include "widgets/kit/Panel.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {
    constexpr int kThumb = 112;

    // The beginning of a tall page, all of a wide one.
    QPixmap thumbnail(const QImage &picture, int side)
    {
        QPixmap out(side, side);
        out.fill(Qt::transparent);
        QPainter p(&out);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const bool tall = picture.height() > picture.width() * 1.6;
        const QSizeF s = QSizeF(picture.size())
                             .scaled(tall ? QSizeF(side * 0.62, side) : QSizeF(side, side),
                                 tall ? Qt::KeepAspectRatioByExpanding : Qt::KeepAspectRatio);
        p.drawImage(QRectF(QPointF((side - s.width()) / 2, tall ? 0 : (side - s.height()) / 2), s), picture);
        return out;
    }
} // namespace

PageImportCard::PageImportCard(std::shared_ptr<const Scene> from, double fps, bool fresh, QWidget *parent)
    : QDialog(parent)
    , m_from(std::move(from))
    , m_fps(fps)
    , m_list(new QListWidget(this))
{
    setObjectName(QStringLiteral("pageImport"));
    setWindowTitle(fresh ? tr("Animate This Project") : tr("Pages from a Project"));
    m_painter.setMaxThreadCount(1);
    auto *root = new QVBoxLayout(this);
    root->setSpacing(kit::px(10));

    const QStringList names = pages::names(*m_from);
    auto *head = new QHBoxLayout;
    auto *what = new QLabel(names.size() == 1 ? tr("1 page") : tr("%1 pages").arg(names.size()), this);
    head->addWidget(what, 1);
    auto *all = new QPushButton(tr("All"), this), *none = new QPushButton(tr("None"), this);
    for (auto *b : { all, none }) {
        b->setAutoDefault(false);
        head->addWidget(b);
        b->setVisible(names.size() > 1);
    }
    root->addLayout(head);

    kit::makeFlat(m_list);
    m_list->setObjectName(QStringLiteral("importedPages"));
    m_list->setViewMode(QListView::IconMode);
    m_list->setMovement(QListView::Static);
    m_list->setResizeMode(QListView::Adjust);
    m_list->setIconSize(QSize(kit::px(kThumb), kit::px(kThumb)));
    m_list->setSpacing(kit::px(6));
    m_list->setUniformItemSizes(true);
    m_list->setMinimumHeight(kit::px(names.size() > 4 ? 300 : 170));
    for (const QString &name : names) {
        auto *item = new QListWidgetItem(name, m_list);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
        item->setCheckState(Qt::Checked);
        QPixmap empty(m_list->iconSize());
        empty.fill(Qt::transparent);
        item->setIcon(empty);
    }
    root->addWidget(m_list, 1);
    const auto check = [this](Qt::CheckState state) {
        for (int i = 0; i < m_list->count(); ++i)
            m_list->item(i)->setCheckState(state);
    };
    connect(all, &QPushButton::clicked, this, [check] { check(Qt::Checked); });
    connect(none, &QPushButton::clicked, this, [check] { check(Qt::Unchecked); });
    connect(m_list, &QListWidget::itemChanged, this, [this] { update(); });

    auto *form = new OptionsForm(this);
    // A strip is read from top to bottom, so that is what is offered first.
    const bool strip = m_from->kind == ProjectKind::Webtoon;
    m_options.arrange = strip ? pageimport::Arrange::Strip : pageimport::Arrange::InTurn;
    form->addButtonRow(tr("Arrange"), { tr("In turn"), tr("One strip"), tr("Own scenes") }, int(m_options.arrange),
        [this](int i) {
            m_options.arrange = pageimport::Arrange(i);
            update();
        });
    form->addSlider(tr("Each page"), 0.1, 20, m_seconds, 1, [this](double v) { m_seconds = v; }, tr(" s"));
    m_fit = form->addButtonRow(tr("Size"), { tr("Full width"), tr("Whole page"), tr("As it is") }, 0,
        [this](int i) { m_options.fit = pageimport::Fit(i); });
    m_travel = form->addCheck(tr("Move down tall pages"), true, [this](bool on) { m_options.travel = on; });
    if (fresh)
        form->addCombo(tr("Picture"),
            { tr("1920 × 1080, wide"), tr("1080 × 1920, tall"), tr("1080 × 1080, square"), tr("As the first page") }, 0,
            [this](int i) { m_size = i; });
    root->addWidget(form);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_bring = buttons->button(QDialogButtonBox::Ok);
    m_bring->setText(fresh ? tr("Animate") : tr("Bring In"));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);
    resize(kit::px(560), kit::px(names.size() > 4 ? 640 : 470));
    update();
    showPictures();
}

PageImportCard::~PageImportCard()
{
    m_painter.clear();
    m_painter.waitForDone();
}

// Painted one after the other beside the window, which is there at once.
void PageImportCard::showPictures()
{
    const int side = int(std::ceil(kit::px(kThumb) * devicePixelRatioF()));
    const QStringList names = pages::names(*m_from);
    for (int i = 0; i < names.size(); ++i) {
        const Scene *page = pages::find(*m_from, names[i]);
        if (!page || page->width < 1 || page->height < 1)
            continue;
        std::shared_ptr<Scene> copy = page->snapshotOfPage(0);
        fillops::detachScenePaths(*copy);
        m_painter.start([this, copy, i, side] {
            const double scale = std::min(2.0, double(side) / std::min(copy->width, copy->height));
            const QImage picture = Renderer::renderFrame(*copy, 0, scale);
            QMetaObject::invokeMethod(
                this,
                [this, i, side, picture] {
                    if (picture.isNull() || !m_list->item(i))
                        return;
                    QPixmap shown = thumbnail(picture, side);
                    shown.setDevicePixelRatio(devicePixelRatioF());
                    const QSignalBlocker quiet(m_list);
                    m_list->item(i)->setIcon(shown);
                    m_list->viewport()->update();
                },
                Qt::QueuedConnection);
        });
    }
}

void PageImportCard::update()
{
    int chosen = 0;
    for (int i = 0; i < m_list->count(); ++i)
        chosen += m_list->item(i)->checkState() == Qt::Checked;
    m_bring->setEnabled(chosen > 0);
    // A strip always moves.
    if (m_travel)
        m_travel->setEnabled(m_options.arrange == pageimport::Arrange::InTurn);
}

pageimport::Options PageImportCard::options() const
{
    pageimport::Options o = m_options;
    o.hold = std::max(1, int(std::lround(m_seconds * m_fps)));
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->checkState() == Qt::Checked)
            o.pages << m_list->item(i)->text();
    return o;
}

QSize PageImportCard::size() const
{
    const Scene *first = pages::find(*m_from, options().pages.value(0));
    switch (m_size) {
    case 1:
        return QSize(1080, 1920);
    case 2:
        return QSize(1080, 1080);
    case 3:
        return first ? QSize(first->width, first->height) : QSize(1920, 1080);
    default:
        return QSize(1920, 1080);
    }
}

void bringPagesFromFile(const AppContext &ctx, const QString &file)
{
    const char *const where = "import/projectFolder";
    QString path = file;
    if (path.isEmpty())
        path = QFileDialog::getOpenFileName(ctx.window, PageImportCard::tr("Pages from a Project"),
            Preferences::instance()->value(where).toString(),
            PageImportCard::tr("Projects (*.%1)").arg(QLatin1String(io::kProjectExtension)));
    if (path.isEmpty())
        return;
    Preferences::instance()->setValue(where, QFileInfo(path).absolutePath());
    QString error;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const std::shared_ptr<Scene> from = io::loadScene(path, &error);
    QApplication::restoreOverrideCursor();
    if (!from) {
        QMessageBox::warning(ctx.window, PageImportCard::tr("Pages from a Project"),
            PageImportCard::tr("Could not open %1.\n%2").arg(QFileInfo(path).fileName(), error));
        return;
    }
    PageImportCard card(from, ctx.doc->scene().fps, false, ctx.window);
    if (card.exec() != QDialog::Accepted)
        return;
    pageimport::Options options = card.options();
    options.at = ctx.doc->currentFrame();
    const auto result = pageimport::bring(*ctx.doc, *from, options);
    if (!result.ok())
        QMessageBox::warning(ctx.window, PageImportCard::tr("Pages from a Project"), result.error);
}

void animateThisProject(const AppContext &ctx)
{
    auto *window = qobject_cast<MainWindow *>(ctx.window);
    if (!window)
        return;
    const std::shared_ptr<const Scene> from = ctx.doc->scene().snapshot();
    const double fps = 24;
    PageImportCard card(from, fps, true, window);
    if (card.exec() != QDialog::Accepted)
        return;
    ScenePreset preset;
    preset.id = QStringLiteral("custom");
    preset.name = from->name;
    preset.kind = ProjectKind::Animation;
    preset.width = card.size().width();
    preset.height = card.size().height();
    preset.fps = fps;
    preset.seconds = 1;
    bool made = false;
    QObject here;
    QObject::connect(ctx.doc, &Document::projectReplaced, &here, [&made] { made = true; });
    window->newSceneFromPreset(preset); // Asks to save what is open
    if (!made)
        return;
    const auto result = pageimport::bring(*ctx.doc, *from, card.options());
    if (!result.ok())
        QMessageBox::warning(window, PageImportCard::tr("Animate This Project"), result.error);
    else
        window->showStatus(PageImportCard::tr("The drawing stays as it is; this is a new animation."), 5000);
}

} // namespace wp

WP_REGISTER_COMMAND({ "file.importPages", QT_TRANSLATE_NOOP("wp::Commands", "&Pages from a Project..."), "File/Import",
    312, {}, [](const wp::AppContext &c) { wp::bringPagesFromFile(c); }, {}, {}, "actions/import" })
WP_REGISTER_COMMAND({ "scene.animatePages", QT_TRANSLATE_NOOP("wp::Commands", "&Animate This Project..."), "Scene", 14,
    {}, [](const wp::AppContext &c) { wp::animateThisProject(c); },
    [](const wp::AppContext &c) { return c.doc && c.doc->scene().kind != wp::ProjectKind::Animation; } })
