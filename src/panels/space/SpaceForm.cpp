#include "panels/space/SpaceForm.h"

#include "app/Theme.h"
#include "core/Document.h"
#include "tools/ToolManager.h"
#include "widgets/kit/Kit.h"

#include <QApplication>
#include <QCheckBox>
#include <QGridLayout>
#include <QPainter>
#include "widgets/kit/Panel.h"
#include <QSignalBlocker>
#include <QToolButton>

namespace wp::space {

SpaceForm::SpaceForm(const AppContext &ctx, SpaceTool &tool, QWidget *parent)
    : OptionsForm(parent)
    , m_ctx(ctx)
    , m_tool(tool)
{
}

void SpaceForm::update()
{
    for (const auto &fn : m_updates)
        fn();
}

void SpaceForm::say(const QString &text) const
{
    if (m_ctx.tools)
        emit m_ctx.tools->message(text, 5000);
}

bool SpaceForm::act(const QString &script, const QString &text)
{
    m_tool.commitPreview();
    QString error;
    const Uid layer = m_tool.layer();
    if (edit(document(), layer, script, text, &error))
        return true;
    say(error);
    return false;
}

SliderSpin *SpaceForm::number(const QString &label, double min, double max, int decimals,
    const Read &read, const Write &write, const QString &suffix)
{
    SliderSpin *slider = addSlider(
        label, min, max, read(), decimals,
        [this, write, label](double v) { m_tool.preview(write(v), label); }, suffix);
    connect(slider, &kit::SliderBar::editingFinished, this, [this] { m_tool.commitPreview(); });
    onUpdate([slider, read] {
        if (QWidget::mouseGrabber() != slider)
            slider->setValue(read());
    });
    return slider;
}

QCheckBox *SpaceForm::flag(const QString &label, const std::function<bool()> &read,
    const std::function<QString(bool)> &write, const QString &tip)
{
    QCheckBox *box = addCheck(
        label, read(), [this, write, label](bool on) { act(write(on), label); }, tip);
    onUpdate([box, read] {
        const QSignalBlocker block(box);
        box->setChecked(read());
    });
    return box;
}

namespace {

    // A button with its icon over or beside a short name.
    class Tile : public QToolButton {
    public:
        Tile(const QString &text, const QString &iconName, QWidget *parent)
            : QToolButton(parent)
        {
            setText(text);
            if (!iconName.isEmpty())
                setIcon(wp::icon(iconName));
            setToolButtonStyle(iconName.isEmpty() ? Qt::ToolButtonTextOnly : Qt::ToolButtonTextBesideIcon);
            setIconSize({ kit::iconSize(), kit::iconSize() });
            setMinimumHeight(kit::rowHeight());
            setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            setFocusPolicy(Qt::NoFocus);
            setAttribute(Qt::WA_Hover);
        }

    protected:
        void paintEvent(QPaintEvent *) override
        {
            const auto &c = Theme::colors();
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(isDown() ? kit::selected() : kit::track());
            const double r = kit::px(6);
            p.drawRoundedRect(QRectF(rect()), r, r);
            if (underMouse() && !isDown()) {
                p.setBrush(kit::hover());
                p.drawRoundedRect(QRectF(rect()), r, r);
            }
            const QColor ink = isDown() ? kit::rowText(true) : c.text;
            const int side = icon().isNull() ? 0 : iconSize().width() + kit::px(4);
            const QString words = fontMetrics().elidedText(text(), Qt::ElideRight, width() - side - kit::px(6));
            const int wide = fontMetrics().horizontalAdvance(words) + side;
            const int x = (width() - wide) / 2;
            if (side)
                icon().paint(&p, QRect(x, (height() - iconSize().height()) / 2, iconSize().width(), iconSize().height()));
            p.setPen(ink);
            p.drawText(QRect(x + side, 0, wide - side + 2, height()), Qt::AlignLeft | Qt::AlignVCenter, words);
        }
    };

} // namespace

void SpaceForm::buttons(const QVector<Button> &list, int columns)
{
    auto *row = new QWidget(this);
    auto *grid = new QGridLayout(row);
    grid->setContentsMargins(kit::px(4), kit::px(1), kit::px(4), kit::px(1));
    grid->setSpacing(kit::px(4));
    for (int i = 0; i < list.size(); ++i) {
        const Button &b = list[i];
        auto *tile = new Tile(b.text, b.iconName, row);
        tile->setToolTip(b.tip.isEmpty() ? b.text : b.tip);
        connect(tile, &QToolButton::clicked, this, [run = b.run] { run(); });
        grid->addWidget(tile, i / columns, i % columns);
    }
    for (int c = 0; c < columns; ++c)
        grid->setColumnStretch(c, 1);
    addFullWidthWidget(row);
}

int poseFigure(const SceneView &scene, int chosen)
{
    if (const Item *item = scene.item(chosen); item && item->figure)
        return item->id;
    for (const Item &item : scene.items())
        if (item.figure && item.visible)
            return item.id;
    return 0;
}

} // namespace wp::space
