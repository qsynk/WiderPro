#include "widgets/OptionsForm.h"

#include "app/Preferences.h"
#include "app/Theme.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QPainter>
#include <QToolButton>
#include <QVBoxLayout>

namespace wp {

namespace {

    // A round colour chip. Opens the colour dialog.
    class ColorChip : public QToolButton {
    public:
        using QToolButton::QToolButton;
        QSize sizeHint() const override { return QSize(kit::px(34), kit::px(20)); }

    protected:
        void paintEvent(QPaintEvent *) override
        {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
            const QColor c = property("color").value<QColor>();
            p.setPen(QPen(underMouse() ? Theme::colors().accent : Theme::colors().border, 1.5));
            if (c.alpha() < 255) {
                p.setBrush(QBrush(QColor(235, 235, 235)));
                p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
                p.setBrush(QBrush(QColor(170, 170, 170), Qt::Dense4Pattern));
                p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
            }
            p.setBrush(c);
            p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
        }
    };

} // namespace

OptionsForm::OptionsForm(QWidget *parent)
    : QWidget(parent)
    , m_root(new QVBoxLayout(this))
    , m_rows(m_root)
{
    m_root->setContentsMargins(6, 6, 6, 6);
    m_root->setSpacing(0);
}

void OptionsForm::addRow(QWidget *row)
{
    m_rows->addWidget(row);
}

void OptionsForm::addSection(const QString &title, bool folded)
{
    auto *head = new kit::Section(title, this);
    auto *body = new QWidget(this);
    m_rows = new QVBoxLayout(body);
    m_rows->setContentsMargins(0, 0, 0, 4);
    m_rows->setSpacing(0);
    m_root->addWidget(head);
    m_root->addWidget(body);
    head->setBody(body);
    const QString key = QStringLiteral("interface/folded/") + title;
    head->setFolded(Preferences::instance()->value(key, folded).toBool());
    connect(head, &kit::Section::foldedChanged, this,
        [key](bool on) { Preferences::instance()->setValue(key, on); });
}

SliderSpin *OptionsForm::addSlider(const QString &label, double min, double max, double value,
    int decimals, const std::function<void(double)> &onChange, const QString &suffix)
{
    auto *s = new SliderSpin(min, max, value, decimals, this);
    s->setLabel(label);
    if (!suffix.isEmpty())
        s->setSuffix(suffix);
    connect(s, &SliderSpin::valueChanged, this, [onChange](double v) { onChange(v); });
    addRow(s);
    return s;
}

QCheckBox *OptionsForm::addCheck(const QString &label, bool value,
    const std::function<void(bool)> &onChange, const QString &tooltip)
{
    auto *c = new kit::Toggle(label, this);
    c->setChecked(value);
    if (!tooltip.isEmpty())
        c->setToolTip(tooltip);
    connect(c, &QCheckBox::toggled, this, [onChange](bool v) { onChange(v); });
    addRow(c);
    return c;
}

QComboBox *OptionsForm::addCombo(const QString &label, const QStringList &items, int index,
    const std::function<void(int)> &onChange)
{
    auto *c = new kit::Choice(label, this);
    c->addItems(items);
    c->setCurrentIndex(index);
    connect(c, &QComboBox::currentIndexChanged, this, [onChange](int i) { onChange(i); });
    addRow(c);
    return c;
}

kit::PillRow *OptionsForm::addButtonRow(const QString &label, const QStringList &texts, int checked,
    const std::function<void(int)> &onChange, const QStringList &icons)
{
    auto *row = new kit::PillRow(this);
    QVector<QIcon> pictures;
    for (const QString &name : icons)
        pictures << (name.isEmpty() ? QIcon() : icon(name));
    row->setItems(texts, pictures);
    row->setIconsOnly(!icons.isEmpty());
    row->setCurrent(checked);
    connect(row, &kit::PillRow::picked, this, [onChange](int i) { onChange(i); });
    if (label.isEmpty())
        addRow(row);
    else
        addWidget(label, row);
    return row;
}

QWidget *OptionsForm::addColor(
    const QString &label, const QColor &value, const std::function<void(const QColor &)> &onChange)
{
    auto *b = new ColorChip(this);
    b->setProperty("color", value);
    b->setToolTip(label.isEmpty() ? tr("Choose a colour") : label);
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, b,
        qOverload<>(&QWidget::update));
    connect(b, &QToolButton::clicked, this, [b, onChange]() {
        const QColor c = QColorDialog::getColor(
            b->property("color").value<QColor>(), b, QString(), QColorDialog::ShowAlphaChannel);
        if (c.isValid()) {
            b->setProperty("color", c);
            b->update();
            onChange(c);
        }
    });
    b->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    addWidget(label, b);
    return b;
}

void OptionsForm::addWidget(const QString &label, QWidget *widget)
{
    auto *row = new QWidget(this);
    auto *h = new QHBoxLayout(row);
    h->setContentsMargins(kit::px(8), 1, 0, 1);
    h->setSpacing(kit::px(8));
    auto *name = new QLabel(label, row);
    name->setMinimumWidth(0);
    row->setMinimumHeight(kit::rowHeight());
    h->addWidget(name);
    // A small control stands at the right, a wide one fills the row.
    if (widget->sizePolicy().horizontalPolicy() == QSizePolicy::Fixed)
        h->addStretch(1);
    h->addWidget(widget, widget->sizePolicy().horizontalPolicy() == QSizePolicy::Fixed ? 0 : 1);
    addRow(row);
}

void OptionsForm::addFullWidthWidget(QWidget *widget)
{
    widget->setParent(this);
    // The panel decides the width, not the margins that a style gives a button.
    if (qobject_cast<QPushButton *>(widget))
        widget->setMinimumWidth(kit::px(60));
    addRow(widget);
}

QLabel *OptionsForm::addNote(const QString &text)
{
    auto *l = new QLabel(text, this);
    l->setWordWrap(true);
    l->setProperty("dim", true);
    l->setContentsMargins(kit::px(8), 3, kit::px(8), 3);
    addRow(l);
    return l;
}

void OptionsForm::addStretch()
{
    m_root->addStretch(1);
}

} // namespace wp
