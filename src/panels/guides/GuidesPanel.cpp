#include "panels/guides/GuidesPanel.h"

#include "io/ProjectIO.h"
#include "panels/properties/PropertyWidgets.h"
#include "widgets/OptionsForm.h"

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

namespace {

    constexpr Guide::Type kTypes[] = { Guide::Type::Ruler, Guide::Type::SquareGrid,
        Guide::Type::Isometric, Guide::Type::Perspective1, Guide::Type::Perspective2,
        Guide::Type::Perspective3Bird, Guide::Type::Perspective3Worm,
        Guide::Type::SymmetryVertical, Guide::Type::SymmetryHorizontal,
        Guide::Type::SymmetryQuad, Guide::Type::SymmetryRotation, Guide::Type::Ellipse, Guide::Type::Circle,
        Guide::Type::Rectangle, Guide::Type::Curve, Guide::Type::RulerPen, Guide::Type::RadialLine,
        Guide::Type::RadialCurve, Guide::Type::ConcentricCircle, Guide::Type::ParallelCurve,
        Guide::Type::MultipleCurve };

    QToolButton *toolButton(
        QWidget *parent, const QString &iconName, const QString &fallback, const QString &tip)
    {
        auto *b = new QToolButton(parent);
        b->setAutoRaise(true);
        b->setFixedSize(26, 26);
        b->setToolTip(tip);
        const QIcon ic = iconName.isEmpty() ? QIcon() : icon(iconName);
        if (ic.isNull())
            b->setText(fallback);
        else
            b->setIcon(ic);
        return b;
    }

    constexpr int kShownTextRole = Qt::UserRole + 1;

    bool isPerspective(Guide::Type t)
    {
        return t == Guide::Type::Perspective1 || t == Guide::Type::Perspective2
            || t == Guide::Type::Perspective3Bird || t == Guide::Type::Perspective3Worm;
    }

} // namespace

GuidesPanel::GuidesPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_doc(ctx.doc)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 4);
    root->setSpacing(6);

    // Toolbar
    auto *bar = new QHBoxLayout;
    bar->setSpacing(2);
    auto *add = new QToolButton(this);
    add->setText(tr("Add guide"));
    add->setIcon(icon(QStringLiteral("actions/add")));
    add->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    add->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new QMenu(add);
    for (Guide::Type t : kTypes) {
        QAction *a = menu->addAction(Guide::typeName(t));
        connect(a, &QAction::triggered, this, [this, t]() { addGuide(t); });
        if (t == Guide::Type::Perspective1 || t == Guide::Type::Isometric
            || t == Guide::Type::Perspective3Worm)
            menu->addSeparator();
    }
    add->setMenu(menu);
    bar->addWidget(add, 1);
    m_duplicate = toolButton(
        this, QStringLiteral("actions/duplicate"), QStringLiteral("⎘"), tr("Duplicate guide"));
    m_remove = toolButton(
        this, QStringLiteral("actions/delete"), QStringLiteral("✕"), tr("Remove guide"));
    m_up = toolButton(this, {}, QStringLiteral("▲"), tr("Move guide up"));
    m_down = toolButton(this, {}, QStringLiteral("▼"), tr("Move guide down"));
    connect(m_duplicate, &QToolButton::clicked, this, [this]() { duplicateSelected(); });
    connect(m_remove, &QToolButton::clicked, this, [this]() { removeSelected(); });
    connect(m_up, &QToolButton::clicked, this, [this]() { moveSelected(-1); });
    connect(m_down, &QToolButton::clicked, this, [this]() { moveSelected(1); });
    for (QToolButton *b : { m_duplicate, m_remove, m_up, m_down })
        bar->addWidget(b);
    root->addLayout(bar);

    m_list = new QListWidget(this);
    m_list->setMinimumHeight(90);
    m_list->setMaximumHeight(150);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setAlternatingRowColors(true);
    root->addWidget(m_list);
    connect(m_list, &QListWidget::currentItemChanged, this,
        [this](QListWidgetItem *cur, QListWidgetItem *) {
            if (m_updating)
                return;
            m_selected = cur ? cur->data(Qt::UserRole).toULongLong() : 0;
            rebuildProperties();
            updateButtons();
        });
    connect(m_list, &QListWidget::itemChanged, this, [this](QListWidgetItem *it) {
        if (m_updating || !m_doc)
            return;
        const Uid uid = it->data(Qt::UserRole).toULongLong();
        const bool on = it->checkState() == Qt::Checked;
        // The shown text may carry a "(locked)" suffix: only treat it as a rename
        // when the user actually edited it.
        const bool renamed = it->text() != it->data(kShownTextRole).toString();
        const QString name = renamed ? it->text() : QString();
        m_selfEdit = true;
        m_doc->modifyGuides(renamed ? tr("Rename Guide")
                                    : (on ? tr("Enable Guide") : tr("Disable Guide")),
            [&](QVector<Guide> &gs) {
                for (Guide &g : gs)
                    if (g.uid == uid) {
                        g.enabled = on;
                        if (!name.isEmpty())
                            g.name = name;
                    }
            });
        m_selfEdit = false;
    });

    // Scrolling area: properties + view toggles + import/export
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *inner = new QWidget;
    auto *iv = new QVBoxLayout(inner);
    iv->setContentsMargins(0, 0, 0, 0);
    iv->setSpacing(0);
    m_propsHost = new QWidget(inner);
    m_propsLayout = new QVBoxLayout(m_propsHost);
    m_propsLayout->setContentsMargins(0, 0, 0, 0);
    iv->addWidget(m_propsHost);

    auto *view = new OptionsForm(inner);
    view->addSection(tr("View"));
    m_showGuides = view->addCheck(tr("Show guides"),
        m_doc ? m_doc->viewOptions().showGuides : true, [this](bool on) {
            if (m_updating || !m_doc)
                return;
            ViewOptions v = m_doc->viewOptions();
            v.showGuides = on;
            m_doc->setViewOptions(v);
        });
    m_showGuides->setObjectName(QStringLiteral("showGuides"));
    m_align = view->addCheck(tr("Align with guides"),
        m_doc ? m_doc->viewOptions().alignWithGuides : false, [this](bool on) {
            if (m_updating || !m_doc)
                return;
            ViewOptions v = m_doc->viewOptions();
            v.alignWithGuides = on;
            m_doc->setViewOptions(v);
        },
        tr("Constrain strokes to the enabled guides"));
    m_align->setObjectName(QStringLiteral("alignWithGuides"));
    auto *io = new QWidget;
    auto *ih = new QHBoxLayout(io);
    ih->setContentsMargins(0, 0, 0, 0);
    auto *imp = new QPushButton(tr("Import..."));
    auto *exp = new QPushButton(tr("Export..."));
    connect(imp, &QPushButton::clicked, this, [this]() { doImport(); });
    connect(exp, &QPushButton::clicked, this, [this]() { doExport(); });
    ih->addWidget(imp);
    ih->addWidget(exp);
    view->addFullWidthWidget(io);
    iv->addWidget(view);
    iv->addStretch(1);
    scroll->setWidget(inner);
    root->addWidget(scroll, 1);

    if (m_doc) {
        connect(m_doc, &Document::guidesChanged, this, [this]() { refresh(); });
        connect(m_doc, &Document::documentReset, this, [this]() {
            m_selected = 0;
            refresh();
        });
        connect(m_doc, &Document::viewOptionsChanged, this, [this]() {
            const ViewOptions &v = m_doc->viewOptions();
            QSignalBlocker b1(m_showGuides), b2(m_align);
            m_showGuides->setChecked(v.showGuides);
            m_align->setChecked(v.alignWithGuides);
        });
    }
    refresh();
}

int GuidesPanel::indexOf(Uid uid) const
{
    if (!m_doc)
        return -1;
    const QVector<Guide> &gs = m_doc->scene().guides;
    for (int i = 0; i < gs.size(); ++i)
        if (gs[i].uid == uid)
            return i;
    return -1;
}

QPointF GuidesPanel::cameraCentre() const
{
    if (!m_doc)
        return {};
    return m_doc->scene().camera.matrixAt(m_doc->currentFrame()).map(QPointF(0, 0));
}

void GuidesPanel::refresh()
{
    if (indexOf(m_selected) < 0)
        m_selected = 0;
    refreshList();
    if (!m_selfEdit)
        rebuildProperties();
}

void GuidesPanel::refreshList()
{
    if (!m_doc)
        return;
    m_updating = true;
    const QVector<Guide> &gs = m_doc->scene().guides;
    m_list->clear();
    QListWidgetItem *sel = nullptr;
    for (const Guide &g : gs) {
        auto *it = new QListWidgetItem(g.name.isEmpty() ? Guide::typeName(g.type) : g.name);
        it->setData(Qt::UserRole, qulonglong(g.uid));
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsEditable);
        it->setCheckState(g.enabled ? Qt::Checked : Qt::Unchecked);
        QPixmap pm(12, 12);
        pm.fill(g.color);
        it->setIcon(QIcon(pm));
        if (g.locked) {
            it->setText(it->text() + tr("  (locked)"));
            it->setFlags(it->flags() & ~Qt::ItemIsEditable);
        }
        it->setData(kShownTextRole, it->text());
        it->setToolTip(Guide::typeName(g.type));
        m_list->addItem(it);
        if (g.uid == m_selected)
            sel = it;
    }
    if (sel)
        m_list->setCurrentItem(sel);
    m_updating = false;
    updateButtons();
}

void GuidesPanel::updateButtons()
{
    if (!m_doc)
        return;
    const QVector<Guide> &gs = m_doc->scene().guides;
    const int idx = indexOf(m_selected);
    m_remove->setEnabled(idx >= 0);
    m_duplicate->setEnabled(idx >= 0);
    m_up->setEnabled(idx > 0);
    m_down->setEnabled(idx >= 0 && idx + 1 < gs.size());
}

void GuidesPanel::rebuildProperties()
{
    while (QLayoutItem *item = m_propsLayout->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    const int idx = indexOf(m_selected);
    if (idx < 0 || !m_doc)
        return;
    const Guide g = m_doc->scene().guides[idx];
    const Uid uid = g.uid;

    auto *form = new OptionsForm(m_propsHost);
    form->addSection(tr("Guide Properties"));

    auto *name = new QLineEdit(g.name);
    connect(name, &QLineEdit::editingFinished, this, [this, name]() {
        const QString n = name->text();
        modifySelected(tr("Rename Guide"), [n](Guide &x) {
            if (!n.isEmpty())
                x.name = n;
        });
    });
    form->addWidget(tr("Name"), name);
    form->addCheck(tr("Enabled"), g.enabled, [this](bool on) {
        modifySelected(on ? tr("Enable Guide") : tr("Disable Guide"),
            [on](Guide &x) { x.enabled = on; });
    });
    form->addCheck(tr("Locked"), g.locked, [this](bool on) {
        modifySelected(on ? tr("Lock Guide") : tr("Unlock Guide"),
            [on](Guide &x) { x.locked = on; });
    });

    // A guide may belong to one layer: drawing on others does not see it.
    {
        const Layer *own = g.layer ? m_doc->layer(g.layer) : m_doc->currentLayer();
        const QString name = own ? own->name : tr("(gone)");
        form->addCheck(tr("Only for layer %1").arg(name), g.layer != 0, [this](bool on) {
            const Uid layer = on ? m_doc->currentLayerUid() : 0;
            modifySelected(tr("Link Guide to Layer"), [layer](Guide &x) { x.layer = layer; });
        });
    }

    auto spin = [&](const QString &label, double value, double min, double max, int dec,
                    const QString &suffix, const std::function<void(Guide &, double)> &set) {
        auto *s = new QDoubleSpinBox;
        s->setRange(min, max);
        s->setDecimals(dec);
        s->setSuffix(suffix);
        s->setKeyboardTracking(false);
        s->setValue(value);
        connect(s, &QDoubleSpinBox::valueChanged, this, [this, set, label, uid](double v) {
            if (m_updating)
                return;
            modifySelected(tr("Edit Guide"), [set, v](Guide &x) { set(x, v); },
                QStringLiteral("guide-prop-%1-%2").arg(uid).arg(label));
        });
        form->addWidget(label, s);
    };
    const double big = 1e6;
    const QString px = QStringLiteral(" px");
    const QString deg = QStringLiteral("°");

    if (isPerspective(g.type)) {
        spin(tr("Horizon Y"), g.horizonY, -big, big, 1, px, [](Guide &x, double v) {
            x.horizonY = v;
            x.vp1.setY(v);
            x.vp2.setY(v);
        });
        spin(tr("Vanishing 1 X"), g.vp1.x(), -big, big, 1, px,
            [](Guide &x, double v) { x.vp1.setX(v); });
        if (g.type != Guide::Type::Perspective1)
            spin(tr("Vanishing 2 X"), g.vp2.x(), -big, big, 1, px,
                [](Guide &x, double v) { x.vp2.setX(v); });
        if (g.type == Guide::Type::Perspective3Bird || g.type == Guide::Type::Perspective3Worm) {
            spin(tr("Vanishing 3 X"), g.vp3.x(), -big, big, 1, px,
                [](Guide &x, double v) { x.vp3.setX(v); });
            spin(tr("Vanishing 3 Y"), g.vp3.y(), -big, big, 1, px,
                [](Guide &x, double v) { x.vp3.setY(v); });
        }
    } else {
        spin(tr("Origin X"), g.origin.x(), -big, big, 1, px,
            [](Guide &x, double v) { x.origin.setX(v); });
        spin(tr("Origin Y"), g.origin.y(), -big, big, 1, px,
            [](Guide &x, double v) { x.origin.setY(v); });
        spin(tr("Angle"), g.angle, -360, 360, 1, deg, [](Guide &x, double v) { x.angle = v; });
        if (g.type == Guide::Type::SymmetryRotation) {
            spin(tr("Sectors"), g.sectors, 2, Guide::maxSectors, 0, {},
                [](Guide &x, double v) { x.sectors = int(v); });
            form->addNote(tr("The count includes the original stroke. Angle turns the guide rays."));
        }
        if (g.isFigure()) {
            spin(tr("Radius X"), g.radii.x(), 1, big, 1, px, [](Guide &x, double v) {
                x.radii.setX(v);
                if (x.type == Guide::Type::Circle)
                    x.radii.setY(v);
            });
            if (g.type != Guide::Type::Circle)
                spin(tr("Radius Y"), g.radii.y(), 1, big, 1, px, [](Guide &x, double v) { x.radii.setY(v); });
        }
        if (g.type == Guide::Type::Ruler) {
            spin(tr("Also every"), g.angleStep, 0, 90, 1, deg,
                [](Guide &x, double v) { x.angleStep = v; });
            form->addButtonRow(tr("Marks"), { tr("None"), tr("Equal"), tr("Golden") },
                int(g.marks), [this](int i) {
                    modifySelected(tr("Ruler Marks"),
                        [i](Guide &x) { x.marks = Guide::Marks(i); });
                });
            spin(tr("Mark spacing"), g.spacing, 4, 10000, 1, px,
                [](Guide &x, double v) { x.spacing = v; });
        }
        if (g.isCurve())
            form->addNote(tr("Use the Guide tool to move control points. Shift-drag to rotate."));
        if (g.type == Guide::Type::SquareGrid || g.type == Guide::Type::Isometric
            || g.type == Guide::Type::MultipleCurve || g.type == Guide::Type::ConcentricCircle
            || g.type == Guide::Type::ParallelCurve)
            spin(tr("Spacing"), g.spacing, 2, 10000, 1, px,
                [](Guide &x, double v) { x.spacing = v; });
    }
    form->addColor(tr("Colour"), g.color,
        [this](const QColor &c) { modifySelected(tr("Edit Guide"), [c](Guide &x) { x.color = c; }); });
    form->addSection(tr("Guide area"));
    auto *limited = form->addCheck(tr("Limit to rectangle"), !g.area.isEmpty(), [this](bool on) {
        QRectF area;
        if (on) {
            area = m_doc->hasSelection() ? m_doc->selection().outline().boundingRect() : QRectF();
            if (area.isEmpty())
                area = m_doc->scene().cameraRect();
        }
        modifySelected(tr("Set Guide Area"), [area](Guide &x) { x.area = area; });
        rebuildProperties();
    });
    limited->setObjectName(QStringLiteral("limitGuideArea"));
    if (g.area.isEmpty()) {
        form->addNote(tr("Use the selection bounds or, with no selection, the camera rectangle."));
    } else {
        spin(tr("Area X"), g.area.x(), -big, big, 1, px,
            [](Guide &x, double v) { x.area.moveLeft(v); });
        spin(tr("Area Y"), g.area.y(), -big, big, 1, px,
            [](Guide &x, double v) { x.area.moveTop(v); });
        spin(tr("Area width"), g.area.width(), .1, big, 1, px,
            [](Guide &x, double v) { x.area.setWidth(v); });
        spin(tr("Area height"), g.area.height(), .1, big, 1, px,
            [](Guide &x, double v) { x.area.setHeight(v); });
        if (g.isSymmetry())
            form->addNote(tr("Strokes starting inside the rectangle are mirrored in full."));
    }
    m_propsLayout->addWidget(form);
}

void GuidesPanel::selectGuide(Uid uid)
{
    m_selected = indexOf(uid) >= 0 ? uid : 0;
    refreshList();
    rebuildProperties();
}

Uid GuidesPanel::addGuide(Guide::Type type)
{
    if (!m_doc)
        return 0;
    Guide g = Guide::create(type);
    const QPointF c = cameraCentre();
    g.origin = c;
    g.horizonY = c.y();
    switch (type) {
    case Guide::Type::Perspective1:
        g.vp1 = c;
        break;
    case Guide::Type::Perspective2:
    case Guide::Type::Perspective3Bird:
    case Guide::Type::Perspective3Worm:
        g.vp1 = c + QPointF(-800, 0);
        g.vp2 = c + QPointF(800, 0);
        if (type == Guide::Type::Perspective3Bird)
            g.vp3 = c + QPointF(0, 2000);
        else if (type == Guide::Type::Perspective3Worm)
            g.vp3 = c + QPointF(0, -2000);
        break;
    default:
        break;
    }
    const Uid uid = g.uid;
    m_doc->modifyGuides(tr("Add Guide"), [&](QVector<Guide> &gs) { gs.push_back(g); });
    selectGuide(uid);
    return uid;
}

void GuidesPanel::removeSelected()
{
    const int idx = indexOf(m_selected);
    if (idx < 0)
        return;
    m_doc->modifyGuides(tr("Remove Guide"), [idx](QVector<Guide> &gs) { gs.removeAt(idx); });
    const QVector<Guide> &gs = m_doc->scene().guides;
    selectGuide(gs.isEmpty() ? 0 : gs[std::min<int>(idx, gs.size() - 1)].uid);
}

void GuidesPanel::duplicateSelected()
{
    const int idx = indexOf(m_selected);
    if (idx < 0)
        return;
    Guide copy = m_doc->scene().guides[idx];
    copy.uid = newUid();
    copy.name = tr("%1 copy").arg(copy.name);
    copy.locked = false;
    copy.origin += QPointF(20, 20);
    const Uid uid = copy.uid;
    m_doc->modifyGuides(
        tr("Duplicate Guide"), [&](QVector<Guide> &gs) { gs.insert(idx + 1, copy); });
    selectGuide(uid);
}

void GuidesPanel::moveSelected(int delta)
{
    const int idx = indexOf(m_selected);
    if (idx < 0 || !m_doc)
        return;
    const int to = idx + delta;
    if (to < 0 || to >= m_doc->scene().guides.size())
        return;
    m_doc->modifyGuides(tr("Reorder Guides"), [idx, to](QVector<Guide> &gs) { gs.swapItemsAt(idx, to); });
}

void GuidesPanel::modifySelected(
    const QString &text, const std::function<void(Guide &)> &fn, const QString &mergeKey)
{
    const int idx = indexOf(m_selected);
    if (idx < 0 || !m_doc)
        return;
    const Uid uid = m_selected;
    m_selfEdit = true;
    m_doc->modifyGuides(
        text,
        [&](QVector<Guide> &gs) {
            for (Guide &g : gs)
                if (g.uid == uid)
                    fn(g);
        },
        mergeKey);
    m_selfEdit = false;
}

bool GuidesPanel::exportGuides(const QString &path, QString *error) const
{
    if (!m_doc)
        return false;
    QJsonArray arr;
    for (const Guide &g : m_doc->scene().guides)
        arr.append(io::guideToJson(g));
    QJsonObject root;
    root.insert(QStringLiteral("format"), QStringLiteral("wpguides"));
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("guides"), arr);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    return true;
}

int GuidesPanel::importGuides(const QString &path, QString *error)
{
    if (!m_doc)
        return -1;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = f.errorString();
        return -1;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
    if (doc.isNull() || !doc.isObject()) {
        if (error)
            *error = pe.errorString();
        return -1;
    }
    const QJsonArray arr = doc.object().value(QStringLiteral("guides")).toArray();
    QVector<Guide> incoming;
    for (const QJsonValue &v : arr) {
        if (!v.isObject())
            continue;
        Guide g = io::guideFromJson(v.toObject());
        g.uid = newUid();
        incoming.push_back(g);
    }
    if (incoming.isEmpty()) {
        if (error)
            *error = tr("The file contains no guides.");
        return -1;
    }
    m_doc->modifyGuides(tr("Import Guides"), [&](QVector<Guide> &gs) { gs += incoming; });
    selectGuide(incoming.last().uid);
    return incoming.size();
}

void GuidesPanel::doImport()
{
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Import Guides"), {}, tr("Guides (*.wpguides);;All files (*)"));
    if (path.isEmpty())
        return;
    QString err;
    if (importGuides(path, &err) < 0)
        QMessageBox::warning(this, tr("Import Guides"), err);
}

void GuidesPanel::doExport()
{
    QString path = QFileDialog::getSaveFileName(
        this, tr("Export Guides"), QStringLiteral("guides.wpguides"), tr("Guides (*.wpguides)"));
    if (path.isEmpty())
        return;
    if (!path.endsWith(QLatin1String(".wpguides"), Qt::CaseInsensitive))
        path += QStringLiteral(".wpguides");
    QString err;
    if (!exportGuides(path, &err))
        QMessageBox::warning(this, tr("Export Guides"), err);
}

WP_REGISTER_PANEL({ "guides", QT_TRANSLATE_NOOP("wp::Panels", "Guides"), Qt::RightDockWidgetArea,
    false, 70, "right-bottom", [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new GuidesPanel(ctx, parent);
    } })

} // namespace wp
