#include "app/welcome/WelcomeDialog.h"

#include "app/Preferences.h"
#include "app/Theme.h"
#include "core/Scene.h"
#include "render/Renderer.h"
#include "widgets/kit/InlineEdit.h"
#include "widgets/kit/Kit.h"
#include "widgets/kit/Panel.h"

#include <QCryptographicHash>
#include <QDate>
#include <QDir>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QStandardPaths>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

    constexpr int kThumbWidth = 240;
    enum { PresetRole = Qt::UserRole + 1, OwnRole, PinnedRole };

    // A new-scene tile: the shape of the frame, the name and the size.
    class TileDelegate : public QStyledItemDelegate {
    public:
        using QStyledItemDelegate::QStyledItemDelegate;
        QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
        {
            return QSize(kit::px(132), kit::px(96));
        }
        void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override
        {
            const ThemeColors &c = Theme::colors();
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            const QRectF r = QRectF(option.rect).adjusted(3, 3, -3, -3);
            const bool chosen = option.state & QStyle::State_Selected;
            kit::drawRow(*p, r, chosen, option.state & QStyle::State_MouseOver);
            const QSizeF size = index.data(PresetRole).toSizeF();
            QSizeF shape = size.scaled(QSizeF(kit::px(56), kit::px(38)), Qt::KeepAspectRatio);
            const QRectF frame(r.center().x() - shape.width() / 2,
                r.top() + kit::px(27) - shape.height() / 2, shape.width(), shape.height());
            p->setPen(QPen(chosen ? kit::rowText(true) : c.text, 1.4));
            p->setBrush(Qt::NoBrush);
            p->drawRoundedRect(frame, 2, 2);
            const double line = QFontMetrics(option.font).height();
            QFont bold = option.font;
            bold.setBold(true);
            p->setFont(bold);
            kit::drawLabel(*p, QRectF(r.left() + 4, r.top() + kit::px(50), r.width() - 8, line),
                index.data(Qt::DisplayRole).toString(), kit::rowText(chosen), Qt::AlignCenter);
            QFont small = option.font;
            small.setPointSizeF(small.pointSizeF() * 0.85);
            p->setFont(small);
            kit::drawLabel(*p, QRectF(r.left() + 4, r.top() + kit::px(50) + line, r.width() - 8, line),
                QStringLiteral("%1 \u00d7 %2").arg(int(size.width())).arg(int(size.height())),
                chosen ? kit::rowText(true) : c.textDim, Qt::AlignCenter);
            p->restore();
        }
    };

    // A recent file as a picture with its name and date under it.
    class RecentDelegate : public QStyledItemDelegate {
    public:
        using QStyledItemDelegate::QStyledItemDelegate;
        QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
        {
            return QSize(kit::px(176), kit::px(148));
        }
        void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override
        {
            const ThemeColors &c = Theme::colors();
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            const QRect r = option.rect.adjusted(3, 3, -3, -3);
            kit::drawRow(*p, r, false, option.state & (QStyle::State_MouseOver | QStyle::State_HasFocus));
            const QString file = index.data(Qt::UserRole).toString();
            const QRect thumb(r.left() + 6, r.top() + 6, r.width() - 12, kit::px(94));
            p->setPen(QPen(c.border, 1));
            p->setBrush(c.base);
            p->drawRoundedRect(thumb, 5, 5);
            const QPixmap pm = index.data(Qt::DecorationRole).value<QPixmap>();
            if (!pm.isNull()) {
                const QSizeF s = QSizeF(pm.size()).scaled(QSizeF(thumb.size()) - QSizeF(2, 2), Qt::KeepAspectRatio);
                p->setRenderHint(QPainter::SmoothPixmapTransform);
                p->drawPixmap(QRectF(QPointF(thumb.center().x() - s.width() / 2,
                                         thumb.center().y() - s.height() / 2), s),
                    pm, QRectF(pm.rect()));
            } else {
                icon(QStringLiteral("actions/layer-drawing"))
                    .paint(p, QRect(thumb.center().x() - 12, thumb.center().y() - 12, 24, 24));
            }
            if (index.data(PinnedRole).toBool()) {
                p->setPen(QPen(c.accentText, 1));
                p->setBrush(c.accent);
                p->drawEllipse(QPointF(thumb.right() - kit::px(8), thumb.top() + kit::px(8)),
                    kit::px(5), kit::px(5));
            }
            const double line = QFontMetrics(option.font).height();
            const QRectF name(r.left() + 6, thumb.bottom() + 4, r.width() - 12, line);
            kit::drawLabel(*p, name, QFileInfo(file).completeBaseName(), c.text);
            QFont small = option.font;
            small.setPointSizeF(small.pointSizeF() * 0.85);
            p->setFont(small);
            kit::drawLabel(*p, name.translated(0, line),
                QLocale().toString(QFileInfo(file).lastModified(), QLocale::ShortFormat), c.textDim);
            p->restore();
        }
    };

    QListWidget *tileView(QWidget *parent, QStyledItemDelegate *delegate)
    {
        auto *view = new QListWidget(parent);
        delegate->setParent(view);
        kit::makeFlat(view);
        view->setItemDelegate(delegate);
        view->setViewMode(QListView::IconMode);
        view->setResizeMode(QListView::Adjust);
        view->setMovement(QListView::Static);
        view->setUniformItemSizes(true);
        view->setMouseTracking(true);
        view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        view->setContextMenuPolicy(Qt::CustomContextMenu);
        return view;
    }

} // namespace

QStringList WelcomeDialog::tips()
{
    return {
        tr("Press Ctrl+Shift+P to find and run any command, tool or panel."),
        tr("Hold Tab over the canvas for the radial tool menu."),
        tr("Hold Ctrl+Alt and drag sideways to resize the brush; add Shift for opacity."),
        tr("Hold R and drag over the canvas to rotate the view."),
        tr("Ctrl+1 to Ctrl+6 switch between the Draw, Animate, Timesheet, Paint, Composite "
           "and Export pages."),
        tr("Click the cut chip in the top bar to edit the title, episode, cut and artist."),
    };
}

QString WelcomeDialog::thumbnailPath(const QString &sceneFile)
{
    const QByteArray hash = QCryptographicHash::hash(
        QFileInfo(sceneFile).absoluteFilePath().toUtf8(), QCryptographicHash::Md5)
                                .toHex();
    const QString dir
        = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/thumbs");
    return dir + QLatin1Char('/') + QString::fromLatin1(hash) + QStringLiteral(".png");
}

void WelcomeDialog::saveThumbnail(const Scene &scene, int frame, const QString &sceneFile)
{
    if (scene.width <= 0)
        return;
    const QString path = thumbnailPath(sceneFile);
    QDir().mkpath(QFileInfo(path).absolutePath());
    const QImage img = Renderer::renderFrame(scene, std::clamp(frame, 0, scene.frameCount - 1),
        double(kThumbWidth) / scene.width);
    if (!img.isNull())
        img.save(path, "PNG");
}

WelcomeDialog::WelcomeDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Welcome to WiderPro"));
    setObjectName(QStringLiteral("welcomeDialog"));
    resize(kit::px(1040), kit::px(640));
    m_byName = Preferences::instance()->value("welcome/sortByName", false).toBool();

    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(kit::px(20), kit::px(16), kit::px(20), kit::px(16));
    root->setSpacing(kit::px(20));

    auto heading = [this](const QString &text) {
        auto *l = new QLabel(text, this);
        QFont f = l->font();
        f.setPointSizeF(f.pointSizeF() * 1.25);
        f.setBold(true);
        l->setFont(f);
        return l;
    };
    auto button = [this](const QString &text, const QString &name) {
        auto *b = new QPushButton(text, this);
        b->setObjectName(name);
        b->setAutoDefault(false);
        return b;
    };

    // --- Left: a new scene --------------------------------------------------
    auto *left = new QVBoxLayout;
    left->setSpacing(kit::px(8));
    left->addWidget(heading(tr("New scene")));
    m_tiles = tileView(this, new TileDelegate);
    m_tiles->setObjectName(QStringLiteral("presetTiles"));
    left->addWidget(m_tiles, 1);

    auto *fields = new QGridLayout;
    fields->setHorizontalSpacing(kit::px(8));
    auto field = [this, fields](const QString &label, const QString &name, int row, int column) {
        auto *edit = new QLineEdit(this);
        edit->setObjectName(name);
        edit->setToolTip(tr("A number or a sum, such as 1920*2."));
        fields->addWidget(new QLabel(label, this), row, column);
        fields->addWidget(edit, row, column + 1);
        connect(edit, &QLineEdit::textChanged, this, &WelcomeDialog::updateCreate);
        connect(edit, &QLineEdit::textEdited, this, [this]() { m_tiles->clearSelection(); });
        connect(edit, &QLineEdit::returnPressed, this, &WelcomeDialog::create);
        return edit;
    };
    m_width = field(tr("Width"), QStringLiteral("newWidth"), 0, 0);
    m_height = field(tr("Height"), QStringLiteral("newHeight"), 0, 2);
    m_fps = field(tr("Frame rate"), QStringLiteral("newFps"), 1, 0);
    m_seconds = field(tr("Seconds"), QStringLiteral("newSeconds"), 1, 2);
    left->addLayout(fields);

    auto *layerRow = new QHBoxLayout;
    layerRow->addWidget(new QLabel(tr("First layer"), this));
    m_layer = new kit::PillRow({ tr("Bitmap"), tr("Vector") }, 0, this);
    m_layer->setToolTip(tr("Bitmap paints pixels; vector keeps lines you can reshape."));
    layerRow->addWidget(m_layer, 1);
    left->addLayout(layerRow);

    auto *createRow = new QHBoxLayout;
    auto *save = button(tr("Save as preset..."), QStringLiteral("savePreset"));
    createRow->addWidget(save);
    createRow->addStretch(1);
    auto *create = button(tr("Create"), QStringLiteral("createScene"));
    create->setDefault(true);
    m_create = create;
    createRow->addWidget(create);
    left->addLayout(createRow);
    auto *leftHost = new QWidget(this);
    leftHost->setLayout(left);
    left->setContentsMargins(0, 0, 0, 0);
    leftHost->setFixedWidth(kit::px(440));
    root->addWidget(leftHost);

    // --- Right: recent files --------------------------------------------------
    auto *right = new QVBoxLayout;
    right->setSpacing(kit::px(8));
    auto *top = new QHBoxLayout;
    top->addWidget(heading(tr("Recent")));
    top->addSpacing(kit::px(12));
    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("recentSearch"));
    m_search->setPlaceholderText(tr("Search"));
    m_search->setClearButtonEnabled(true);
    top->addWidget(m_search, 1);
    auto *sort = new kit::PillRow({ tr("Date"), tr("Name") }, m_byName ? 1 : 0, this);
    sort->setObjectName(QStringLiteral("recentSort"));
    top->addWidget(sort);
    right->addLayout(top);

    m_recent = tileView(this, new RecentDelegate);
    m_recent->setObjectName(QStringLiteral("recentFiles"));
    right->addWidget(m_recent, 1);
    auto *empty = new QLabel(this);
    empty->setProperty("dim", true);
    empty->setWordWrap(true);
    empty->setAlignment(Qt::AlignTop);
    m_empty = empty;
    right->addWidget(empty, 1);

    const QStringList all = tips();
    auto *tip = new QLabel(all.at(QDate::currentDate().dayOfYear() % all.size()), this);
    tip->setProperty("dim", true);
    tip->setWordWrap(true);
    right->addWidget(tip);

    auto *bottom = new QHBoxLayout;
    bottom->addWidget(new QLabel(tr("At start"), this));
    auto *atStartRow = new kit::PillRow(
        { tr("This screen"), tr("Blank scene"), tr("Last file") }, int(atStart()), this);
    atStartRow->setObjectName(QStringLiteral("atStart"));
    bottom->addWidget(atStartRow, 1);
    auto *skip = button(tr("Empty scene"), QStringLiteral("skipWelcome"));
    auto *open = button(tr("Open..."), QStringLiteral("openScene"));
    bottom->addWidget(skip);
    bottom->addWidget(open);
    right->addLayout(bottom);
    root->addLayout(right, 1);

    connect(atStartRow, &kit::PillRow::picked, this, [](int i) { setAtStart(AtStart(i)); });
    connect(open, &QPushButton::clicked, this, [this]() { finish(Action::OpenDialog); });
    connect(skip, &QPushButton::clicked, this, &QDialog::reject);
    connect(create, &QPushButton::clicked, this, &WelcomeDialog::create);
    connect(save, &QPushButton::clicked, this, [this]() {
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("Save as Preset"), tr("Name"),
            QLineEdit::Normal, QString(), &ok);
        if (ok)
            saveAsPreset(name);
    });
    connect(m_search, &QLineEdit::textChanged, this, [this]() { fillRecent(); });
    connect(sort, &kit::PillRow::picked, this, [this](int i) { setSortByName(i == 1); });
    connect(m_tiles, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        for (const ScenePreset &p : scenePresets() + ownScenePresets())
            if (p.id == item->data(Qt::UserRole).toString())
                choosePreset(p);
    });
    connect(m_tiles, &QListWidget::itemDoubleClicked, this, [this]() { this->create(); });
    connect(m_tiles, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QListWidgetItem *item = m_tiles->itemAt(pos);
        if (!item || !item->data(OwnRole).toBool())
            return;
        const QString name = item->text();
        QMenu menu(this);
        menu.addAction(tr("Remove preset"), this, [this, name]() {
            removeOwnScenePreset(name);
            fillTiles();
        });
        menu.exec(m_tiles->viewport()->mapToGlobal(pos));
    });
    connect(m_recent, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        m_path = item->data(Qt::UserRole).toString();
        finish(Action::OpenFile);
    });
    connect(m_recent, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        m_path = item->data(Qt::UserRole).toString();
        finish(Action::OpenFile);
    });
    connect(m_recent, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QListWidgetItem *item = m_recent->itemAt(pos);
        if (!item)
            return;
        const QString file = item->data(Qt::UserRole).toString();
        const bool pinned = item->data(PinnedRole).toBool();
        QMenu menu(this);
        menu.addAction(tr("Open"), this, [this, file]() {
            m_path = file;
            finish(Action::OpenFile);
        });
        menu.addAction(pinned ? tr("Unpin") : tr("Pin to the top"), this,
            [this, file, pinned]() { setPinned(file, !pinned); });
        menu.addAction(tr("Remove from this list"), this, [this, file]() { removeRecent(file); });
        menu.exec(m_recent->viewport()->mapToGlobal(pos));
    });

    fillTiles();
    fillRecent();
    // The fields start from the sizes "New Scene" uses.
    Preferences *prefs = Preferences::instance();
    ScenePreset start;
    start.width = prefs->defaultWidth();
    start.height = prefs->defaultHeight();
    start.fps = prefs->defaultFps();
    start.seconds = prefs->defaultFrameCount() / std::max(1.0, start.fps);
    choosePreset(start);
}

void WelcomeDialog::fillTiles()
{
    m_tiles->clear();
    auto add = [this](const ScenePreset &p, bool own) {
        auto *item = new QListWidgetItem(p.name, m_tiles);
        item->setData(Qt::UserRole, p.id);
        item->setData(PresetRole, QSizeF(p.width, p.height));
        item->setData(OwnRole, own);
        item->setToolTip(own ? p.name + QLatin1Char('\n') + p.detail + QLatin1Char('\n') + tr("Right click to remove.")
                             : p.name + QLatin1Char('\n') + p.detail);
    };
    for (const ScenePreset &p : ownScenePresets())
        add(p, true);
    for (const ScenePreset &p : scenePresets())
        if (!p.isCustom())
            add(p, false);
}

void WelcomeDialog::choosePreset(const ScenePreset &preset)
{
    m_preset = preset;
    const QLocale c = QLocale::c();
    m_width->setText(QString::number(preset.width));
    m_height->setText(QString::number(preset.height));
    m_fps->setText(c.toString(preset.fps, 'g', 6));
    m_seconds->setText(c.toString(std::round(preset.seconds * 100) / 100, 'g', 7));
    m_layer->setCurrent(preset.vector ? 1 : 0);
    for (int i = 0; i < m_tiles->count(); ++i)
        m_tiles->item(i)->setSelected(m_tiles->item(i)->data(Qt::UserRole).toString() == preset.id);
}

bool WelcomeDialog::currentSettings(ScenePreset *out) const
{
    auto read = [](const QLineEdit *edit, double min, double max, double *value) {
        bool ok = false;
        const double v = kit::parseNumber(edit->text(), &ok);
        *value = v;
        return ok && v >= min && v <= max;
    };
    double w = 0, h = 0, fps = 0, seconds = 0;
    const bool ok = read(m_width, 16, 16384, &w) && read(m_height, 16, 16384, &h) && read(m_fps, 1, 240, &fps)
        && read(m_seconds, 0.01, 3600, &seconds);
    if (ok && out) {
        out->width = int(std::lround(w));
        out->height = int(std::lround(h));
        out->fps = fps;
        out->seconds = seconds;
        out->vector = m_layer->current() == 1;
        out->detail = ScenePreset::describe(out->width, out->height, fps, seconds);
    }
    return ok;
}

void WelcomeDialog::updateCreate()
{
    if (m_create && m_seconds)
        m_create->setEnabled(currentSettings(nullptr));
}

void WelcomeDialog::create()
{
    ScenePreset p = m_preset;
    if (!currentSettings(&p))
        return;
    // Typed sizes are a scene of the user's own.
    if (m_tiles->selectedItems().isEmpty()) {
        p.id = QStringLiteral("custom");
        p.name = tr("Custom");
    }
    m_preset = p;
    finish(Action::NewScene);
}

void WelcomeDialog::saveAsPreset(const QString &name)
{
    ScenePreset p;
    if (name.trimmed().isEmpty() || !currentSettings(&p))
        return;
    p.name = name.trimmed();
    p.id = QStringLiteral("own.") + p.name;
    addOwnScenePreset(p);
    fillTiles();
    choosePreset(p);
}

void WelcomeDialog::setSearch(const QString &text)
{
    m_search->setText(text);
}

void WelcomeDialog::setSortByName(bool byName)
{
    m_byName = byName;
    Preferences::instance()->setValue("welcome/sortByName", byName);
    fillRecent();
}

void WelcomeDialog::setPinned(const QString &file, bool on)
{
    Preferences::instance()->setPinned(file, on);
    fillRecent();
}

void WelcomeDialog::removeRecent(const QString &file)
{
    Preferences::instance()->removeRecentFile(file);
    fillRecent();
}

QStringList WelcomeDialog::shownFiles() const
{
    QStringList out;
    for (int i = 0; i < m_recent->count(); ++i)
        out << m_recent->item(i)->data(Qt::UserRole).toString();
    return out;
}

void WelcomeDialog::fillRecent()
{
    Preferences *prefs = Preferences::instance();
    const QStringList pinned = prefs->pinnedFiles();
    QStringList files = pinned;
    for (const QString &f : prefs->recentFiles())
        if (!files.contains(f))
            files << f;
    files.removeIf([](const QString &f) { return !QFileInfo::exists(f); });
    const bool any = !files.isEmpty();
    const QString query = m_search->text().trimmed();
    files.removeIf([&query](const QString &f) {
        return !QFileInfo(f).completeBaseName().contains(query, Qt::CaseInsensitive);
    });
    std::stable_sort(files.begin(), files.end(), [this, &pinned](const QString &a, const QString &b) {
        const bool pa = pinned.contains(a), pb = pinned.contains(b);
        if (pa != pb)
            return pa;
        if (m_byName)
            return QString::localeAwareCompare(QFileInfo(a).completeBaseName().toLower(),
                       QFileInfo(b).completeBaseName().toLower())
                < 0;
        return QFileInfo(a).lastModified() > QFileInfo(b).lastModified();
    });
    m_recent->clear();
    for (const QString &file : std::as_const(files)) {
        auto *item = new QListWidgetItem(m_recent);
        item->setData(Qt::UserRole, file);
        item->setData(PinnedRole, pinned.contains(file));
        item->setToolTip(QDir::toNativeSeparators(file) + QLatin1Char('\n') + tr("Right click to pin or remove."));
        const QString thumb = thumbnailPath(file);
        if (QFileInfo::exists(thumb))
            item->setData(Qt::DecorationRole, QPixmap(thumb));
    }
    static_cast<QLabel *>(m_empty)->setText(
        any ? tr("No file has that name.") : tr("Scenes you open or save appear here."));
    m_recent->setVisible(!files.isEmpty());
    m_empty->setVisible(files.isEmpty());
}

void WelcomeDialog::finish(Action action)
{
    m_action = action;
    accept();
}

} // namespace wp
