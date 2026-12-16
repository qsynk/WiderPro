#include "app/welcome/WelcomeDialog.h"

#include "app/Preferences.h"
#include "app/Theme.h"
#include "core/Scene.h"
#include "render/Renderer.h"

#include <QAbstractButton>
#include <QCheckBox>
#include <QCryptographicHash>
#include <QDate>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QListWidget>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

namespace {

    constexpr int kThumbWidth = 240;

    // A clickable card with a title and a detail line.
    class PresetCard : public QAbstractButton {
    public:
        PresetCard(const QString &title, const QString &detail, QWidget *parent)
            : QAbstractButton(parent)
            , m_title(title)
            , m_detail(detail)
        {
            setCursor(Qt::PointingHandCursor);
            setFixedHeight(68);
            setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        }

    protected:
        void enterEvent(QEnterEvent *) override { update(); }
        void leaveEvent(QEvent *) override { update(); }
        void paintEvent(QPaintEvent *) override
        {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            const ThemeColors &c = Theme::colors();
            const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
            const bool hot = underMouse() || hasFocus();
            p.setPen(QPen(hot ? c.accent : c.border, 1));
            p.setBrush(isDown() ? c.base : c.panelAlt);
            p.drawRoundedRect(r, 8, 8);
            p.setPen(c.text);
            QFont f = font();
            f.setBold(true);
            p.setFont(f);
            p.drawText(QRect(14, 12, width() - 28, 20), Qt::AlignLeft | Qt::AlignVCenter, m_title);
            p.setPen(c.textDim);
            QFont small = font();
            small.setPointSizeF(small.pointSizeF() * 0.92);
            p.setFont(small);
            p.drawText(QRect(14, 36, width() - 28, 20), Qt::AlignLeft | Qt::AlignVCenter,
                m_detail);
        }

    private:
        QString m_title, m_detail;
    };

    class RecentDelegate : public QStyledItemDelegate {
    public:
        using QStyledItemDelegate::QStyledItemDelegate;
        QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
        {
            return QSize(0, 68);
        }
        void paint(QPainter *p, const QStyleOptionViewItem &option,
            const QModelIndex &index) const override
        {
            const ThemeColors &c = Theme::colors();
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            const QRect r = option.rect.adjusted(0, 2, 0, -2);
            if (option.state & (QStyle::State_MouseOver | QStyle::State_Selected)) {
                p->setPen(Qt::NoPen);
                p->setBrush(c.panelAlt);
                p->drawRoundedRect(r, 8, 8);
            }
            const QString file = index.data(Qt::UserRole).toString();
            const QRect thumb(r.left() + 8, r.top() + 6, 80, 50);
            p->setPen(QPen(c.border, 1));
            p->setBrush(c.base);
            p->drawRoundedRect(thumb, 5, 5);
            const QPixmap pm = index.data(Qt::DecorationRole).value<QPixmap>();
            if (!pm.isNull()) {
                const qreal dpr = p->device()->devicePixelRatioF();
                QPixmap scaled = pm.scaled(thumb.size() * dpr, Qt::KeepAspectRatio,
                    Qt::SmoothTransformation);
                scaled.setDevicePixelRatio(dpr);
                const QSizeF s = scaled.deviceIndependentSize();
                p->drawPixmap(QPointF(thumb.center().x() - s.width() / 2.0 + 0.5,
                                  thumb.center().y() - s.height() / 2.0 + 0.5),
                    scaled);
            } else {
                icon(QStringLiteral("actions/layer-drawing"))
                    .paint(p, QRect(thumb.center().x() - 12, thumb.center().y() - 12, 24, 24));
            }
            const int x = thumb.right() + 12;
            p->setPen(c.text);
            QFont f = option.font;
            f.setBold(true);
            p->setFont(f);
            p->drawText(QRect(x, r.top() + 8, r.right() - x - 8, 20),
                Qt::AlignLeft | Qt::AlignVCenter,
                QFontMetrics(f).elidedText(
                    QFileInfo(file).completeBaseName(), Qt::ElideRight, r.right() - x - 8));
            p->setPen(c.textDim);
            QFont small = option.font;
            small.setPointSizeF(small.pointSizeF() * 0.92);
            p->setFont(small);
            const QString dir = QDir::toNativeSeparators(QFileInfo(file).absolutePath());
            p->drawText(QRect(x, r.top() + 28, r.right() - x - 8, 18),
                Qt::AlignLeft | Qt::AlignVCenter,
                QFontMetrics(small).elidedText(dir, Qt::ElideMiddle, r.right() - x - 8));
            p->drawText(QRect(x, r.top() + 44, r.right() - x - 8, 16),
                Qt::AlignLeft | Qt::AlignVCenter,
                QLocale().toString(QFileInfo(file).lastModified(), QLocale::ShortFormat));
            p->restore();
        }
    };

    ScenePreset askCustom(QWidget *parent, const ScenePreset &initial, bool *ok)
    {
        QDialog dlg(parent);
        dlg.setWindowTitle(QObject::tr("Custom Scene"));
        auto *form = new QFormLayout(&dlg);
        form->setContentsMargins(16, 16, 16, 12);
        form->setHorizontalSpacing(12);
        form->setVerticalSpacing(8);
        auto *w = new QSpinBox(&dlg);
        w->setRange(16, 16384);
        w->setValue(initial.width);
        w->setSuffix(QObject::tr(" px"));
        auto *h = new QSpinBox(&dlg);
        h->setRange(16, 16384);
        h->setValue(initial.height);
        h->setSuffix(QObject::tr(" px"));
        auto *fps = new QDoubleSpinBox(&dlg);
        fps->setRange(1, 120);
        fps->setDecimals(3);
        fps->setValue(initial.fps);
        fps->setSuffix(QObject::tr(" fps"));
        auto *sec = new QDoubleSpinBox(&dlg);
        sec->setRange(0.1, 3600);
        sec->setDecimals(1);
        sec->setValue(initial.seconds);
        sec->setSuffix(QObject::tr(" s"));
        form->addRow(QObject::tr("Width"), w);
        form->addRow(QObject::tr("Height"), h);
        form->addRow(QObject::tr("Frame rate"), fps);
        form->addRow(QObject::tr("Length"), sec);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
        buttons->button(QDialogButtonBox::Ok)->setText(QObject::tr("Create"));
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        form->addRow(buttons);
        *ok = dlg.exec() == QDialog::Accepted;
        ScenePreset p = initial;
        p.width = w->value();
        p.height = h->value();
        p.fps = fps->value();
        p.seconds = sec->value();
        p.detail = ScenePreset::describe(p.width, p.height, p.fps, p.seconds);
        return p;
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
    setMinimumSize(880, 540);
    resize(900, 560);
    const ThemeColors &c = Theme::colors();

    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // --- Left: title, presets, open -----------------------------------------
    auto *left = new QWidget(this);
    auto *lv = new QVBoxLayout(left);
    lv->setContentsMargins(32, 32, 32, 28);
    lv->setSpacing(0);

    auto *head = new QHBoxLayout;
    head->setSpacing(12);
    auto *logo = new QLabel(left);
    logo->setPixmap(QPixmap(QStringLiteral(":/icons/widerpro.png"))
                        .scaled(44, 44, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    head->addWidget(logo);
    auto *titles = new QVBoxLayout;
    titles->setSpacing(0);
    auto *title = new QLabel(QStringLiteral("WiderPro"), left);
    QFont tf = title->font();
    tf.setPointSizeF(tf.pointSizeF() * 1.9);
    tf.setBold(true);
    title->setFont(tf);
    auto *sub = new QLabel(tr("Studio animation for anime and hand-drawn work"), left);
    sub->setProperty("dim", true);
    titles->addWidget(title);
    titles->addWidget(sub);
    head->addLayout(titles, 1);
    lv->addLayout(head);
    lv->addSpacing(28);

    auto section = [](const QString &text, QWidget *parent) {
        auto *l = new QLabel(text.toUpper(), parent);
        l->setProperty("dim", true);
        QFont f = l->font();
        f.setPointSizeF(f.pointSizeF() * 0.85);
        f.setBold(true);
        f.setLetterSpacing(QFont::AbsoluteSpacing, 0.8);
        l->setFont(f);
        return l;
    };
    lv->addWidget(section(tr("New scene"), left));
    lv->addSpacing(10);
    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(10);
    const QVector<ScenePreset> presets = scenePresets();
    for (int i = 0; i < presets.size(); ++i) {
        const ScenePreset preset = presets.at(i);
        auto *card = new PresetCard(preset.name, preset.detail, left);
        connect(card, &QAbstractButton::clicked, this, [this, preset]() {
            if (preset.isCustom()) {
                chooseCustom();
                return;
            }
            m_preset = preset;
            finish(Action::NewScene);
        });
        grid->addWidget(card, i / 2, i % 2);
    }
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 1);
    lv->addLayout(grid);
    lv->addStretch(1);

    auto *openRow = new QHBoxLayout;
    auto *open = new QPushButton(tr("Open scene..."), left);
    open->setDefault(true);
    open->setFixedHeight(30);
    connect(open, &QPushButton::clicked, this, [this]() { finish(Action::OpenDialog); });
    auto *skip = new QPushButton(tr("Start with an empty scene"), left);
    skip->setFixedHeight(30);
    connect(skip, &QPushButton::clicked, this, [this]() { reject(); });
    openRow->addWidget(open);
    openRow->addWidget(skip);
    openRow->addStretch(1);
    lv->addLayout(openRow);
    root->addWidget(left, 1);

    // --- Right: recent files, tips -------------------------------------------
    auto *right = new QFrame(this);
    right->setObjectName(QStringLiteral("welcomeRight"));
    right->setFixedWidth(380);
    right->setStyleSheet(QStringLiteral("QFrame#welcomeRight { background: %1; border-left: 1px solid %2; }")
                             .arg(c.panel.name(), c.border.name()));
    auto *rv = new QVBoxLayout(right);
    rv->setContentsMargins(24, 32, 24, 20);
    rv->setSpacing(10);
    rv->addWidget(section(tr("Recent"), right));
    m_recent = new QListWidget(right);
    m_recent->setFrameShape(QFrame::NoFrame);
    m_recent->setItemDelegate(new RecentDelegate(m_recent));
    m_recent->setMouseTracking(true);
    m_recent->setStyleSheet(QStringLiteral("QListWidget { background: transparent; border: none; }"));
    int count = 0;
    for (const QString &file : Preferences::instance()->recentFiles()) {
        if (!QFileInfo::exists(file))
            continue;
        auto *item = new QListWidgetItem(m_recent);
        item->setData(Qt::UserRole, file);
        item->setToolTip(QDir::toNativeSeparators(file));
        const QString thumb = thumbnailPath(file);
        if (QFileInfo::exists(thumb)) {
            QPixmap pm(thumb);
            pm.setDevicePixelRatio(1.0);
            item->setData(Qt::DecorationRole, pm);
        }
        if (++count >= 8)
            break;
    }
    if (count == 0) {
        auto *empty = new QLabel(tr("Scenes you open or save appear here."), right);
        empty->setProperty("dim", true);
        empty->setWordWrap(true);
        rv->addWidget(empty);
        m_recent->hide();
    }
    rv->addWidget(m_recent, 1);
    if (count == 0)
        rv->addStretch(1);
    connect(m_recent, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        m_path = item->data(Qt::UserRole).toString();
        finish(Action::OpenFile);
    });

    auto *tipBox = new QFrame(right);
    tipBox->setObjectName(QStringLiteral("tipBox"));
    tipBox->setStyleSheet(QStringLiteral("QFrame#tipBox { background: %1; border: 1px solid %2; border-radius: 8px; }")
                              .arg(c.panelAlt.name(), c.border.name()));
    auto *tv = new QVBoxLayout(tipBox);
    tv->setContentsMargins(14, 10, 14, 12);
    tv->setSpacing(4);
    tv->addWidget(section(tr("Quick tip"), tipBox));
    const QStringList all = tips();
    auto *tip = new QLabel(all.at(QDate::currentDate().dayOfYear() % all.size()), tipBox);
    tip->setWordWrap(true);
    tv->addWidget(tip);
    rv->addWidget(tipBox);

    m_showOnStartup = new QCheckBox(tr("Show this screen at startup"), right);
    m_showOnStartup->setChecked(Preferences::instance()->value("welcome/showOnStartup", true).toBool());
    connect(m_showOnStartup, &QCheckBox::toggled, this,
        [](bool on) { Preferences::instance()->setValue("welcome/showOnStartup", on); });
    rv->addWidget(m_showOnStartup);
    root->addWidget(right);
}

void WelcomeDialog::chooseCustom()
{
    bool ok = false;
    const ScenePreset base = scenePresets().first();
    const ScenePreset p = askCustom(this, base, &ok);
    if (!ok)
        return;
    m_preset = p;
    m_preset.id = QStringLiteral("custom");
    finish(Action::NewScene);
}

void WelcomeDialog::finish(Action action)
{
    m_action = action;
    accept();
}

} // namespace wp
