#include "panels/layers/BlendChoice.h"

#include "app/Preferences.h"
#include "canvas/CanvasView.h"
#include "core/Layer.h"

#include <QMenu>

namespace wp {

BlendChoice::BlendChoice(CanvasView *canvas, QWidget *parent)
    : kit::Choice(QString(), parent)
    , m_canvas(canvas)
{
    setObjectName(QStringLiteral("layerBlendMode"));
    setToolTip(tr("Blend mode: how this layer mixes with the ones below."));
    // Every mode but Pass Through, which only folders have.
    addItems(blendModeNames().mid(0, int(BlendMode::PassThrough)));
    connect(this, &QComboBox::highlighted, this, &BlendChoice::preview);
}

BlendChoice::~BlendChoice()
{
    endPreview();
}

void BlendChoice::setContainer(bool container)
{
    const int pass = int(BlendMode::PassThrough);
    if (container && count() == pass)
        addItem(blendModeName(BlendMode::PassThrough));
    else if (!container && count() > pass)
        removeItem(pass);
}

QMenu *BlendChoice::menu() const
{
    return m_menu;
}

QVector<BlendMode> BlendChoice::favourites()
{
    QVector<BlendMode> out;
    const auto list = Preferences::instance()->value(QStringLiteral("layers/favouriteBlends")).toStringList();
    for (const QString &s : list) {
        bool ok = false;
        const int i = s.toInt(&ok);
        if (ok && i >= 0 && i < blendModeNames().size() && !out.contains(BlendMode(i)))
            out << BlendMode(i);
    }
    return out;
}

void BlendChoice::setFavourite(BlendMode mode, bool on)
{
    QVector<BlendMode> all = favourites();
    all.removeAll(mode);
    if (on)
        all << mode;
    QStringList list;
    for (const BlendMode m : std::as_const(all))
        list << QString::number(int(m));
    Preferences::instance()->setValue(QStringLiteral("layers/favouriteBlends"), list);
}

void BlendChoice::showPopup()
{
    hidePopup();
    using M = BlendMode;
    // Grouped by what they do to what is below.
    const QVector<QVector<M>> groups = {
        { M::Normal, M::PassThrough },
        { M::Darken, M::Multiply, M::ColorBurn, M::LinearBurn, M::Subtract, M::DarkerColor },
        { M::Lighten, M::Screen, M::ColorDodge, M::GlowDodge, M::Add, M::AddGlow,
            M::LighterColor },
        { M::Overlay, M::SoftLight, M::HardLight, M::VividLight, M::LinearLight, M::PinLight,
            M::HardMix },
        { M::Difference, M::Exclusion, M::Divide },
        { M::Hue, M::Saturation, M::Color, M::Brightness },
    };
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    const QVector<M> starred = favourites();
    const QVector<QVector<M>> shown = QVector<QVector<M>> { starred } + groups;
    for (const QVector<M> &group : shown) {
        if (!menu->isEmpty())
            menu->addSeparator();
        for (const M mode : group) {
            const int index = int(mode);
            if (index >= count())
                continue;
            QAction *a = menu->addAction(blendModeName(mode));
            a->setData(index);
            a->setCheckable(true);
            a->setChecked(index == currentIndex());
        }
    }
    menu->addSeparator();
    const M current = M(std::max(0, currentIndex()));
    QAction *keep = menu->addAction(tr("Keep %1 at the Top").arg(blendModeName(current)));
    keep->setCheckable(true);
    keep->setChecked(starred.contains(current));
    keep->setData(-1);
    connect(keep, &QAction::triggered, this, [current](bool on) { setFavourite(current, on); });
    connect(menu, &QMenu::hovered, this,
        [this](QAction *a) {
            if (a->data().toInt() >= 0)
                emit highlighted(a->data().toInt());
        });
    connect(menu, &QMenu::triggered, this, [this](QAction *a) {
        const int index = a->data().toInt();
        if (index < 0)
            return;
        endPreview();
        setCurrentIndex(index);
        emit activated(index);
    });
    connect(menu, &QMenu::aboutToHide, this, &BlendChoice::endPreview);
    m_menu = menu;
    m_open = true;
    menu->popup(mapToGlobal(QPoint(0, height())));
}

void BlendChoice::hidePopup()
{
    if (m_menu)
        m_menu->close();
    m_menu = nullptr;
    endPreview();
}

void BlendChoice::preview(int index)
{
    if (m_open && m_canvas)
        m_canvas->previewBlend(index);
}

void BlendChoice::endPreview()
{
    if (m_open && m_canvas)
        m_canvas->clearBlendPreview();
    m_open = false;
}

} // namespace wp
