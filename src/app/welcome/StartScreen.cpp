#include "app/welcome/StartScreen.h"

#include "app/Preferences.h"
#include "app/Theme.h"
#include "app/welcome/RecentList.h"
#include "app/welcome/StartPictures.h"
#include "app/welcome/StartTiles.h"
#include "widgets/kit/InlineEdit.h"
#include "widgets/kit/Kit.h"

#include <QButtonGroup>
#include <QDragEnterEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScroller>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

    const ProjectKind kKinds[] = { ProjectKind::Illustration, ProjectKind::Animation, ProjectKind::Webtoon,
        ProjectKind::Slides };

    QString key(ProjectKind kind, const char *what)
    {
        return QStringLiteral("start/%1/%2").arg(projectKindId(kind), QString::fromLatin1(what));
    }

    QLabel *heading(const QString &text, QWidget *parent, double size = 1.25)
    {
        auto *l = new QLabel(text, parent);
        QFont f = l->font();
        f.setPointSizeF(f.pointSizeF() * size);
        f.setBold(true);
        l->setFont(f);
        l->setWordWrap(true);
        return l;
    }

} // namespace

StartScreen::StartScreen(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("startScreen"));
    setAcceptDrops(true);
    setFocusPolicy(Qt::StrongFocus);
    const int target = kit::px(44);

    auto button = [this, target](const QString &text, const QString &name) {
        auto *b = new QPushButton(text, this);
        b->setObjectName(name);
        b->setAutoDefault(false);
        b->setMinimumHeight(target);
        return b;
    };

    // Targets a finger can hit: the theme's own heights are for the mouse.
    const ThemeColors &c = Theme::colors();
    setStyleSheet(QStringLiteral("QPushButton, QLineEdit { min-height: %1px; }"
                                 "QPushButton#createScene { background: %2; color: %3; border-color: %2; font-weight: bold; }"
                                 "QPushButton#createScene:hover { border-color: %3; }"
                                 "QPushButton#createScene:disabled { background: %4; color: %5; }")
                      .arg(target - 8)
                      .arg(c.accent.name(), c.accentText.name(), c.panelAlt.name(), c.textDim.name()));

    // Everything scrolls together and is not wider than is comfortable to look over.
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto *scroll = new QScrollArea(this);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->viewport()->setAutoFillBackground(false);
    scroll->setFocusPolicy(Qt::NoFocus);
    scroll->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; }"));
    QScroller::grabGesture(scroll->viewport(), QScroller::TouchGesture);
    outer->addWidget(scroll);
    auto *page = new QWidget;
    page->setAutoFillBackground(false);
    auto *pageRow = new QHBoxLayout(page);
    pageRow->setContentsMargins(kit::px(24), kit::px(16), kit::px(24), kit::px(16));
    auto *column = new QWidget(page);
    column->setMaximumWidth(kit::px(1200));
    pageRow->addStretch(1);
    pageRow->addWidget(column, 100);
    pageRow->addStretch(1);
    scroll->setWidget(page);
    auto *all = new QVBoxLayout(column);
    all->setContentsMargins(0, 0, 0, 0);
    all->setSpacing(kit::px(16));
    all->addStretch(2);

    // --- The question, and the way to what is there already -----------------------
    auto *titleRow = new QHBoxLayout;
    titleRow->setSpacing(kit::px(8));
    m_back = button(tr("Back"), QStringLiteral("startBack"));
    m_back->setToolTip(tr("Return to the open project  (Esc)"));
    titleRow->addWidget(m_back);
    titleRow->addWidget(heading(tr("What do you want to make?"), this, 1.9), 1);
    auto *open = button(tr("Open..."), QStringLiteral("openScene"));
    open->setToolTip(tr("Open a project from a folder, or drop a file here."));
    titleRow->addWidget(open);
    auto *settings = button(tr("Settings"), QStringLiteral("startSettings"));
    titleRow->addWidget(settings);
    all->addLayout(titleRow);

    // --- The kinds -----------------------------------------------------------------
    auto *kinds = new FlowGrid(176, column, 12);
    const QString names[] = { tr("Illustration"), tr("Animation"), tr("Webtoon"), tr("Tutorial slides") };
    const QString lines[] = { tr("One picture"), tr("Frames in time"), tr("One long strip"), tr("Page by page") };
    auto *choice = new QButtonGroup(this); // One of the five
    for (int i = 0; i < 4; ++i) {
        auto *tile = new StartTile(names[i], lines[i],
            [i](QPainter &p, const QRectF &r) { startpictures::paint(p, r, kKinds[i]); });
        tile->setObjectName(QStringLiteral("kind-") + projectKindId(kKinds[i]));
        kinds->add(tile);
        m_kinds << tile;
        choice->addButton(tile);
        connect(tile, &QAbstractButton::clicked, this, [this, i]() { chooseKind(kKinds[i]); });
    }
    m_everything = new StartTile(tr("Everything"), tr("All tools in one place"), &startpictures::paintEverything);
    m_everything->setObjectName(QStringLiteral("kind-everything"));
    kinds->add(m_everything);
    choice->addButton(m_everything);
    connect(m_everything, &QAbstractButton::clicked, this, &StartScreen::chooseEverything);
    all->addWidget(kinds);

    // --- Its size, and the button ----------------------------------------------------
    auto *form = new QWidget(column);
    form->setProperty("card", true);
    form->setAttribute(Qt::WA_StyledBackground);
    auto *f = new QVBoxLayout(form);
    f->setContentsMargins(kit::px(16), kit::px(16), kit::px(16), kit::px(16));
    f->setSpacing(kit::px(12));
    m_sizes = new FlowGrid(112, form);
    m_sizes->setObjectName(QStringLiteral("startSizes"));
    f->addWidget(m_sizes);

    m_fields = new FlowGrid(112, form);
    auto labelled = [this](const QString &label, QWidget *what, QLabel **labelOut) {
        auto *holder = new QWidget;
        auto *v = new QVBoxLayout(holder);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(kit::px(3));
        auto *l = new QLabel(label, holder);
        l->setProperty("dim", true);
        l->setBuddy(what);
        v->addWidget(l);
        v->addWidget(what);
        m_fields->add(holder);
        if (labelOut)
            *labelOut = l;
        return holder;
    };
    auto field = [this, target, &labelled](const QString &label, const QString &name, QWidget **box, QLabel **labelOut) {
        auto *edit = new QLineEdit;
        edit->setObjectName(name);
        edit->setMinimumHeight(target);
        edit->setAccessibleName(label);
        edit->setToolTip(tr("A number or a sum, such as 1920*2."));
        QWidget *holder = labelled(label, edit, labelOut);
        if (box)
            *box = holder;
        connect(edit, &QLineEdit::textChanged, this, &StartScreen::updateCreate);
        connect(edit, &QLineEdit::textEdited, this, &StartScreen::typed);
        connect(edit, &QLineEdit::returnPressed, this, &StartScreen::create);
        return edit;
    };
    m_width = field(tr("Width"), QStringLiteral("newWidth"), nullptr, nullptr);
    m_height = field(tr("Height"), QStringLiteral("newHeight"), nullptr, &m_heightLabel);
    m_fps = field(tr("Frame rate"), QStringLiteral("newFps"), &m_fpsBox, nullptr);
    m_seconds = field(tr("Seconds"), QStringLiteral("newSeconds"), &m_secondsBox, nullptr);
    m_layer = new kit::PillRow({ tr("Bitmap"), tr("Vector") }, 0);
    m_layer->setMinimumHeight(target);
    m_layer->setToolTip(tr("Bitmap paints pixels; vector keeps lines you can reshape."));
    labelled(tr("Lines"), m_layer, nullptr);

    auto *save = button(tr("Keep size"), QStringLiteral("savePreset"));
    save->setToolTip(tr("Adds these numbers to the sizes above, under a name of your own."));
    m_create = button(tr("Create"), QStringLiteral("createScene"));
    m_create->setDefault(true);
    m_create->setToolTip(tr("Create  (Enter)"));
    m_create->setMinimumWidth(kit::px(180));
    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(kit::px(8));
    buttons->addWidget(save, 0, Qt::AlignBottom);
    buttons->addWidget(m_create, 1, Qt::AlignBottom);
    m_numbers = new QBoxLayout(QBoxLayout::LeftToRight);
    m_numbers->setSpacing(kit::px(8));
    m_numbers->addWidget(m_fields, 1);
    m_numbers->addLayout(buttons);
    f->addLayout(m_numbers);
    all->addWidget(form);

    // --- What was there before ---------------------------------------------------------
    m_before = new QWidget(column);
    auto *before = new QVBoxLayout(m_before);
    before->setContentsMargins(0, kit::px(8), 0, 0);
    before->setSpacing(kit::px(8));
    auto *top = new QHBoxLayout;
    top->setSpacing(kit::px(8));
    top->addWidget(heading(tr("Recent"), m_before));
    top->addStretch(1);
    m_search = new QLineEdit(m_before);
    m_search->setObjectName(QStringLiteral("recentSearch"));
    m_search->setPlaceholderText(tr("Search"));
    m_search->setClearButtonEnabled(true);
    m_search->setMinimumHeight(target);
    m_search->setMaximumWidth(kit::px(260));
    top->addWidget(m_search, 2);
    m_recent = new RecentList(m_before);
    const bool byName = Preferences::instance()->value("welcome/sortByName", false).toBool();
    auto *sort = new kit::PillRow({ tr("Date"), tr("Name") }, byName ? 1 : 0, m_before);
    sort->setObjectName(QStringLiteral("recentSort"));
    sort->setMinimumSize(std::max(sort->sizeHint().width(), kit::px(130)), target);
    top->addWidget(sort);
    before->addLayout(top);
    before->addWidget(m_recent);
    m_empty = new QLabel(tr("No project has that name."), m_before);
    m_empty->setProperty("dim", true);
    before->addWidget(m_empty);
    all->addWidget(m_before);
    m_hint = new QLabel(tr("You can also drop a picture or a project here."), column);
    m_hint->setProperty("dim", true);
    m_hint->setAlignment(Qt::AlignHCenter);
    m_hint->setWordWrap(true);
    all->addWidget(m_hint);
    all->addStretch(3);

    connect(open, &QPushButton::clicked, this, &StartScreen::browseRequested);
    connect(settings, &QPushButton::clicked, this, &StartScreen::settingsRequested);
    connect(m_back, &QPushButton::clicked, this, &StartScreen::backRequested);
    connect(m_create, &QPushButton::clicked, this, &StartScreen::create);
    connect(m_layer, &kit::PillRow::picked, this, [this]() { updateCreate(); });
    connect(save, &QPushButton::clicked, this, [this]() {
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("Keep This Size"), tr("Name"),
            QLineEdit::Normal, QString(), &ok);
        if (ok)
            saveAsPreset(name);
    });
    connect(m_search, &QLineEdit::textChanged, m_recent, &RecentList::setSearch);
    connect(sort, &kit::PillRow::picked, this, [this](int i) { m_recent->setSortByName(i == 1); });
    connect(m_recent, &RecentList::openRequested, this, &StartScreen::openRequested);
    connect(m_recent, &RecentList::recoverRequested, this, &StartScreen::recoverRequested);
    connect(m_recent, &RecentList::changed, this, &StartScreen::updateRecent);

    // What was made last is chosen already.
    const QString last = Preferences::instance()
                             ->value("start/kind", projectKindId(ProjectKind::Illustration))
                             .toString();
    if (last == QLatin1String("everything"))
        chooseEverything();
    else
        chooseKind(projectKindFromId(last));
    arrive(false);
}

void StartScreen::arrive(bool canGoBack)
{
    m_canGoBack = canGoBack;
    m_back->setVisible(canGoBack);
    m_search->clear();
    m_recent->reload();
}

void StartScreen::updateRecent()
{
    m_before->setVisible(!m_recent->isEmptyList());
    m_hint->setVisible(m_recent->isEmptyList());
    m_recent->setVisible(m_recent->count() > 0);
    m_empty->setVisible(m_recent->count() == 0);
}

QVector<ScenePreset> StartScreen::offered() const
{
    QVector<ScenePreset> list = scenePresets(m_kind);
    for (const ScenePreset &p : ownScenePresets())
        if (p.kind == m_kind)
            list.insert(list.size() - 1, p);
    return list;
}

void StartScreen::chooseKind(ProjectKind kind)
{
    m_kind = kind;
    m_all = false;
    for (int i = 0; i < 4; ++i)
        if (kKinds[i] == kind)
            m_kinds[i]->setChecked(true);
    const bool moving = kind == ProjectKind::Animation;
    m_fpsBox->setVisible(moving);
    m_secondsBox->setVisible(moving);
    m_heightLabel->setText(kind == ProjectKind::Webtoon ? tr("Height of a part") : tr("Height"));
    fillSizes();
    // The size used last for this kind.
    Preferences *prefs = Preferences::instance();
    const QVector<ScenePreset> list = offered();
    ScenePreset start = list.first();
    const QString id = prefs->value(key(kind, "size")).toString();
    for (const ScenePreset &p : list)
        if (p.id == id)
            start = p;
    if (start.isCustom()) {
        start.width = prefs->value(key(kind, "width"), start.width).toInt();
        start.height = prefs->value(key(kind, "height"), start.height).toInt();
        start.fps = prefs->value(key(kind, "fps"), start.fps).toDouble();
        start.seconds = prefs->value(key(kind, "seconds"), start.seconds).toDouble();
    }
    start.vector = prefs->value(key(kind, "vector"), start.vector).toBool();
    choosePreset(start);
}

void StartScreen::chooseEverything()
{
    chooseKind(ProjectKind::Animation);
    m_all = true;
    m_everything->setChecked(true);
}

void StartScreen::fillSizes()
{
    m_sizes->clear();
    for (const ScenePreset &p : offered()) {
        const bool own = p.id.startsWith(QLatin1String("own."));
        const QString detail
            = p.isCustom() ? p.detail : QStringLiteral("%1 \u00d7 %2").arg(p.width).arg(p.height);
        auto *tile = new StartTile(p.name, detail);
        tile->setObjectName(QStringLiteral("size-") + p.id);
        tile->setToolTip(own ? p.detail + QLatin1Char('\n') + tr("Right click to remove.") : p.detail);
        m_sizes->add(tile);
        connect(tile, &QAbstractButton::clicked, this, [this, p]() { choosePreset(p); });
        if (own) {
            tile->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(tile, &QWidget::customContextMenuRequested, this, [this, tile, name = p.name](const QPoint &pos) {
                QMenu menu(this);
                menu.addAction(tr("Remove this size"), this, [this, name]() {
                    removeOwnScenePreset(name);
                    chooseKind(m_kind);
                });
                menu.exec(tile->mapToGlobal(pos));
            });
        }
    }
}

void StartScreen::fill(const ScenePreset &preset)
{
    const QLocale c = QLocale::c();
    m_width->setText(QString::number(preset.width));
    m_height->setText(QString::number(preset.height));
    m_fps->setText(c.toString(preset.fps, 'g', 6));
    m_seconds->setText(c.toString(std::round(std::max(preset.seconds, 0.0) * 100) / 100, 'g', 7));
    m_layer->setCurrent(preset.vector ? 1 : 0);
}

void StartScreen::choosePreset(const ScenePreset &preset)
{
    if (preset.kind != m_kind)
        chooseKind(preset.kind);
    m_preset = preset;
    fill(preset);
    for (StartTile *tile : m_sizes->findChildren<StartTile *>())
        tile->setChecked(tile->objectName() == QStringLiteral("size-") + preset.id);
    updateCreate();
}

// Numbers typed over a size are a size of one's own.
void StartScreen::typed()
{
    const QVector<ScenePreset> list = offered();
    m_preset = list.last();
    if (auto *tile = m_sizes->findChild<StartTile *>(QStringLiteral("size-custom")))
        tile->setChecked(true);
}

bool StartScreen::currentSettings(ScenePreset *out) const
{
    auto read = [](const QLineEdit *edit, double min, double max, double *value) {
        bool ok = false;
        const double v = kit::parseNumber(edit->text(), &ok);
        *value = v;
        return ok && v >= min && v <= max;
    };
    const bool moving = m_kind == ProjectKind::Animation;
    double w = 0, h = 0, fps = 24, seconds = 0;
    const bool ok = read(m_width, 16, 16384, &w) && read(m_height, 16, 16384, &h)
        && (!moving || (read(m_fps, 1, 240, &fps) && read(m_seconds, 0.01, 3600, &seconds)));
    if (ok && out) {
        out->kind = m_kind;
        out->width = int(std::lround(w));
        out->height = int(std::lround(h));
        out->fps = moving ? fps : 24.0;
        out->seconds = moving ? seconds : 0.0;
        out->vector = m_layer->current() == 1;
        out->detail = ScenePreset::describe(m_kind, out->width, out->height, out->fps, out->seconds);
    }
    return ok;
}

void StartScreen::updateCreate()
{
    if (m_create && m_seconds && m_layer)
        m_create->setEnabled(currentSettings(nullptr));
}

void StartScreen::remember(const ScenePreset &p)
{
    Preferences *prefs = Preferences::instance();
    prefs->setValue("start/kind", p.everything ? QStringLiteral("everything") : projectKindId(p.kind));
    prefs->setValue(key(p.kind, "size"), p.id);
    prefs->setValue(key(p.kind, "width"), p.width);
    prefs->setValue(key(p.kind, "height"), p.height);
    prefs->setValue(key(p.kind, "fps"), p.fps);
    prefs->setValue(key(p.kind, "seconds"), p.seconds);
    prefs->setValue(key(p.kind, "vector"), p.vector);
}

void StartScreen::create()
{
    ScenePreset p = m_preset;
    if (!currentSettings(&p))
        return;
    // Other numbers than the chosen size has are a size of one's own.
    if (p.width != m_preset.width || p.height != m_preset.height
        || (p.kind == ProjectKind::Animation
            && (p.fps != m_preset.fps || std::abs(p.seconds - m_preset.seconds) > 0.005))) {
        p.id = QStringLiteral("custom");
        p.name = tr("Own size");
    }
    p.everything = m_all;
    remember(p);
    emit createRequested(p);
}

void StartScreen::saveAsPreset(const QString &name)
{
    ScenePreset p;
    if (name.trimmed().isEmpty() || !currentSettings(&p))
        return;
    p.name = name.trimmed();
    p.id = QStringLiteral("own.") + p.name;
    addOwnScenePreset(p);
    fillSizes();
    choosePreset(p);
}

// While this screen shows, the keys of the editor behind it do nothing.
bool StartScreen::event(QEvent *event)
{
    if (event->type() == QEvent::ShortcutOverride) {
        auto *e = static_cast<QKeyEvent *>(event);
        const bool passes = e->matches(QKeySequence::Quit) || e->matches(QKeySequence::Open)
            || e->matches(QKeySequence::Preferences) || e->matches(QKeySequence::FullScreen)
            || (e->key() == Qt::Key_Comma && (e->modifiers() & Qt::ControlModifier));
        if (!passes) {
            e->accept();
            return true;
        }
    }
    return QWidget::event(event);
}

void StartScreen::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        if (m_canGoBack)
            emit backRequested();
        return;
    }
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        // A button in focus does what it says; a choice stays and is created.
        auto *b = qobject_cast<QAbstractButton *>(focusWidget());
        if (auto *tile = qobject_cast<StartTile *>(b)) {
            tile->click();
            create();
        } else if (b) {
            b->click();
        } else if (focusWidget() != m_search) {
            create();
        }
        return;
    }
    QWidget::keyPressEvent(event);
}

void StartScreen::dragEnterEvent(QDragEnterEvent *event)
{
    for (const QUrl &url : event->mimeData()->urls())
        if (url.isLocalFile()) {
            event->setDropAction(Qt::CopyAction);
            event->accept();
            return;
        }
}

void StartScreen::dropEvent(QDropEvent *event)
{
    QStringList files;
    for (const QUrl &url : event->mimeData()->urls())
        if (url.isLocalFile())
            files << url.toLocalFile();
    if (files.isEmpty())
        return;
    event->setDropAction(Qt::CopyAction);
    event->accept();
    // The drag has to end before a question may open.
    QMetaObject::invokeMethod(this, [this, files]() { emit filesDropped(files); }, Qt::QueuedConnection);
}

void StartScreen::resizeEvent(QResizeEvent *event)
{
    const bool narrow = width() < std::max(kit::px(860), fontMetrics().height() * 48);
    m_numbers->setDirection(narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    QWidget::resizeEvent(event);
}

void StartScreen::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), Theme::colors().window);
}

} // namespace wp
