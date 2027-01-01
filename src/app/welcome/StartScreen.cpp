#include "app/welcome/StartScreen.h"

#include "app/Preferences.h"
#include "app/Theme.h"
#include "app/welcome/RecentList.h"
#include "app/welcome/StartTiles.h"
#include "widgets/kit/InlineEdit.h"
#include "widgets/kit/Kit.h"

#include <QButtonGroup>
#include <QDragEnterEvent>
#include <QFileInfo>
#include <QGridLayout>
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

    // Not wider than is comfortable to look over, in the middle. What does not
    // fit scrolls; the row with Create stays.
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(kit::px(24), kit::px(12), kit::px(24), kit::px(12));
    outer->setSpacing(kit::px(10));
    auto middle = [this](QWidget *w) {
        auto *row = new QHBoxLayout;
        w->setMaximumWidth(kit::px(1360));
        row->addStretch(1);
        row->addWidget(w, 100);
        row->addStretch(1);
        return row;
    };
    auto *scroll = new QScrollArea(this);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->viewport()->setAutoFillBackground(false);
    scroll->setFocusPolicy(Qt::NoFocus);
    QScroller::grabGesture(scroll->viewport(), QScroller::TouchGesture);
    auto *page = new QWidget;
    page->setAutoFillBackground(false);
    auto *pageRow = new QHBoxLayout(page);
    pageRow->setContentsMargins(0, 0, 0, 0);
    auto *column = new QWidget(page);
    column->setMaximumWidth(kit::px(1360));
    pageRow->addStretch(1);
    pageRow->addWidget(column, 100);
    pageRow->addStretch(1);
    scroll->setWidget(page);
    scroll->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; }"));
    outer->addWidget(scroll, 1);
    m_body = new QBoxLayout(QBoxLayout::LeftToRight, column);
    m_body->setContentsMargins(0, 0, 0, 0);
    m_body->setSpacing(kit::px(24));

    // --- Left: something new ---------------------------------------------------
    auto *left = new QVBoxLayout;
    left->setSpacing(kit::px(8));
    auto *titleRow = new QHBoxLayout;
    m_back = button(tr("Back"), QStringLiteral("startBack"));
    m_back->setToolTip(tr("Return to the open project  (Esc)"));
    titleRow->addWidget(m_back);
    titleRow->addWidget(heading(tr("What do you want to make?"), this, 1.5), 1);
    left->addLayout(titleRow);

    auto *form = new QWidget(column);
    auto *f = new QVBoxLayout(form);
    f->setContentsMargins(0, 0, 0, 0);
    f->setSpacing(kit::px(12));

    auto *kinds = new FlowGrid(132, form);
    const QString names[] = { tr("Illustration"), tr("Animation"), tr("Webtoon"), tr("Tutorial slides") };
    const QString lines[] = { tr("One picture"), tr("Frames in time"), tr("A long strip"), tr("Page by page") };
    for (int i = 0; i < 4; ++i) {
        auto *tile = new StartTile(QStringLiteral("start/") + projectKindId(kKinds[i]), names[i], lines[i]);
        tile->setObjectName(QStringLiteral("kind-") + projectKindId(kKinds[i]));
        kinds->add(tile);
        m_kinds << tile;
        connect(tile, &QAbstractButton::clicked, this, [this, i]() { chooseKind(kKinds[i]); });
    }
    f->addWidget(kinds);
    m_everything = new StartTile(QString(), tr("Everything"), tr("All tools in one place"), form);
    m_everything->setObjectName(QStringLiteral("kind-everything"));
    f->addWidget(m_everything);
    connect(m_everything, &QAbstractButton::clicked, this, &StartScreen::chooseEverything);
    // One of the five.
    auto *choice = new QButtonGroup(this);
    for (StartTile *tile : std::as_const(m_kinds))
        choice->addButton(tile);
    choice->addButton(m_everything);
    f->addWidget(heading(tr("Size"), form, 1.1));
    m_sizes = new FlowGrid(112, form);
    m_sizes->setObjectName(QStringLiteral("startSizes"));
    f->addWidget(m_sizes);

    m_fields = new FlowGrid(112, form);
    auto field = [this, target](const QString &label, const QString &name, QWidget **box, QLabel **labelOut) {
        auto *holder = new QWidget;
        auto *v = new QVBoxLayout(holder);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(2);
        auto *l = new QLabel(label, holder);
        l->setProperty("dim", true);
        auto *edit = new QLineEdit(holder);
        edit->setObjectName(name);
        edit->setMinimumHeight(target);
        edit->setAccessibleName(label);
        edit->setToolTip(tr("A number or a sum, such as 1920*2."));
        l->setBuddy(edit);
        v->addWidget(l);
        v->addWidget(edit);
        m_fields->add(holder);
        if (box)
            *box = holder;
        if (labelOut)
            *labelOut = l;
        connect(edit, &QLineEdit::textChanged, this, &StartScreen::updateCreate);
        connect(edit, &QLineEdit::textEdited, this, &StartScreen::typed);
        connect(edit, &QLineEdit::returnPressed, this, &StartScreen::create);
        return edit;
    };
    m_width = field(tr("Width"), QStringLiteral("newWidth"), nullptr, nullptr);
    m_height = field(tr("Height"), QStringLiteral("newHeight"), nullptr, &m_heightLabel);
    m_fps = field(tr("Frame rate"), QStringLiteral("newFps"), &m_fpsBox, nullptr);
    m_seconds = field(tr("Seconds"), QStringLiteral("newSeconds"), &m_secondsBox, nullptr);
    f->addWidget(m_fields);

    auto *layerRow = new QHBoxLayout;
    auto *layerLabel = new QLabel(tr("Lines"), form);
    layerRow->addWidget(layerLabel);
    m_layer = new kit::PillRow({ tr("Bitmap"), tr("Vector") }, 0, form);
    m_layer->setMinimumHeight(target);
    m_layer->setToolTip(tr("Bitmap paints pixels; vector keeps lines you can reshape."));
    layerRow->addWidget(m_layer, 1);
    auto *save = button(tr("Keep this size"), QStringLiteral("savePreset"));
    save->setToolTip(tr("Adds these numbers to the sizes above, under a name of your own."));
    save->setParent(form);
    layerRow->addWidget(save);
    f->addLayout(layerRow);
    left->addWidget(form);
    left->addStretch(1);
    m_body->addLayout(left, 3);

    // --- Right: what was there before -----------------------------------------
    auto *right = new QVBoxLayout;
    right->setSpacing(kit::px(8));
    auto *top = new QHBoxLayout;
    top->addWidget(heading(tr("Recent"), this));
    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("recentSearch"));
    m_search->setPlaceholderText(tr("Search"));
    m_search->setClearButtonEnabled(true);
    m_search->setMinimumHeight(target);
    top->addWidget(m_search, 1);
    m_recent = new RecentList(this);
    const bool byName = Preferences::instance()->value("welcome/sortByName", false).toBool();
    auto *sort = new kit::PillRow({ tr("Date"), tr("Name") }, byName ? 1 : 0, this);
    sort->setObjectName(QStringLiteral("recentSort"));
    sort->setMinimumHeight(target);
    top->addWidget(sort);
    right->addLayout(top);
    right->addWidget(m_recent, 1);
    m_empty = new QLabel(this);
    m_empty->setProperty("dim", true);
    m_empty->setWordWrap(true);
    m_empty->setAlignment(Qt::AlignTop);
    right->addWidget(m_empty, 1);
    m_recent->setMinimumHeight(kit::px(200));
    sort->setMinimumWidth(sort->sizeHint().width());
    m_body->addLayout(right, 2);

    // --- The quiet line, and the button --------------------------------------
    auto *footer = new QWidget(this);
    m_footer = new QBoxLayout(QBoxLayout::LeftToRight, footer);
    m_footer->setContentsMargins(0, 0, 0, 0);
    m_footer->setSpacing(kit::px(8));
    auto *open = button(tr("Open..."), QStringLiteral("openScene"));
    open->setToolTip(tr("Open a project from a folder, or drop a file here."));
    auto *settings = button(tr("Settings"), QStringLiteral("startSettings"));
    auto *quiet = new QHBoxLayout;
    quiet->addWidget(open);
    quiet->addWidget(settings);
    quiet->addStretch(1);
    m_footer->addLayout(quiet);
    m_atStart = new QWidget(footer);
    auto *atStartBox = new QHBoxLayout(m_atStart);
    atStartBox->setContentsMargins(0, 0, 0, 0);
    auto *atStartLabel = new QLabel(tr("At start"), m_atStart);
    atStartLabel->setProperty("dim", true);
    atStartBox->addWidget(atStartLabel);
    auto *atStartRow = new kit::PillRow({ tr("This screen"), tr("Blank"), tr("Last file") }, int(atStart()), m_atStart);
    atStartRow->setObjectName(QStringLiteral("atStart"));
    atStartRow->setMinimumSize(atStartRow->sizeHint().width(), target);
    atStartBox->addWidget(atStartRow);
    atStartBox->addStretch(1);
    m_footer->addWidget(m_atStart);
    m_footer->addStretch(1);
    m_create = button(tr("Create"), QStringLiteral("createScene"));
    m_create->setDefault(true);
    m_create->setToolTip(tr("Create  (Enter)"));
    m_create->setMinimumWidth(kit::px(260));
    m_footer->addWidget(m_create);
    outer->addLayout(middle(footer));

    connect(atStartRow, &kit::PillRow::picked, this, [](int i) { setAtStart(AtStart(i)); });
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
    const bool none = m_recent->count() == 0;
    m_recent->setVisible(!none);
    m_empty->setVisible(none);
    m_empty->setText(m_recent->isEmptyList() ? tr("Projects you open or save appear here.")
                                             : tr("No project has that name."));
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
        auto *tile = new StartTile(QString(), p.name, detail);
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
    const bool narrow = width() < std::max(kit::px(820), fontMetrics().height() * 46);
    m_body->setDirection(narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    const bool cramped = narrow && height() < kit::px(500);
    m_atStart->setVisible(!cramped); // Settings has it too
    m_footer->setDirection(narrow && !cramped ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    QWidget::resizeEvent(event);
}

void StartScreen::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), Theme::colors().window);
}

} // namespace wp
