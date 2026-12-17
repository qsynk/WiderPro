#include "app/cspui/ToolSliders.h"

#include "app/Theme.h"
#include "tools/Tool.h"
#include "tools/ToolManager.h"

#include <QFrame>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <functional>

namespace wp {

namespace cspui {

    double sizeToPosition(double size, double maxSize)
    {
        maxSize = std::max(maxSize, kMinBrushSize * 2);
        size = std::clamp(size, kMinBrushSize, maxSize);
        return std::log(size / kMinBrushSize) / std::log(maxSize / kMinBrushSize);
    }

    double positionToSize(double position, double maxSize)
    {
        maxSize = std::max(maxSize, kMinBrushSize * 2);
        position = std::clamp(position, 0.0, 1.0);
        return kMinBrushSize * std::pow(maxSize / kMinBrushSize, position);
    }

    const QVector<double> &presetSizes()
    {
        static const QVector<double> sizes { 1, 2, 3, 5, 8, 12, 20, 30, 50, 80, 120, 200 };
        return sizes;
    }

    QString formatSize(double size)
    {
        if (size >= 10)
            return QString::number(std::lround(size));
        const double r = std::round(size * 10) / 10;
        return QString::number(r, 'f', r == std::round(r) ? 0 : 1);
    }

    // ---- VerticalSlider ------------------------------------------------------

    VerticalSlider::VerticalSlider(QWidget *parent)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("cspVerticalSlider"));
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
        setFixedWidth(28);
        setCursor(Qt::PointingHandCursor);
    }

    void VerticalSlider::setValue(double v)
    {
        v = std::clamp(v, 0.0, 1.0);
        if (qFuzzyCompare(v + 1, m_value + 1))
            return;
        m_value = v;
        update();
    }

    QRectF VerticalSlider::track() const
    {
        return QRectF(width() / 2.0 - 2, 10, 4, std::max(1, height() - 20));
    }

    void VerticalSlider::setFromY(double y)
    {
        const QRectF t = track();
        const double v = std::clamp(1.0 - (y - t.top()) / t.height(), 0.0, 1.0);
        if (qFuzzyCompare(v + 1, m_value + 1))
            return;
        m_value = v;
        update();
        emit valueChanged(m_value);
    }

    void VerticalSlider::mousePressEvent(QMouseEvent *event)
    {
        if (event->button() == Qt::LeftButton)
            setFromY(event->position().y());
    }

    void VerticalSlider::mouseMoveEvent(QMouseEvent *event)
    {
        if (event->buttons() & Qt::LeftButton)
            setFromY(event->position().y());
    }

    void VerticalSlider::wheelEvent(QWheelEvent *event)
    {
        const int dy = event->angleDelta().y();
        if (dy == 0) { // Horizontal scrolling must not change the value
            event->ignore();
            return;
        }
        const double step = dy > 0 ? 0.03 : -0.03;
        const double v = std::clamp(m_value + step, 0.0, 1.0);
        if (!qFuzzyCompare(v + 1, m_value + 1)) {
            m_value = v;
            update();
            emit valueChanged(m_value);
        }
        event->accept();
    }

    void VerticalSlider::paintEvent(QPaintEvent *)
    {
        const ThemeColors &c = Theme::colors();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF t = track();
        const bool on = isEnabled();
        p.setPen(Qt::NoPen);
        p.setBrush(c.base);
        p.drawRoundedRect(t, 2, 2);
        const double y = t.bottom() - m_value * t.height();
        QColor fill = on ? c.accent : c.textDim;
        fill.setAlphaF(on ? 0.85 : 0.35);
        p.setBrush(fill);
        p.drawRoundedRect(QRectF(t.left(), y, t.width(), t.bottom() - y), 2, 2);
        // Handle
        const QPointF centre(t.center().x(), y);
        p.setBrush(on ? c.text : c.textDim);
        p.setPen(QPen(c.border, 1));
        p.drawEllipse(centre, 7.0, 7.0);
        if (on) {
            p.setPen(Qt::NoPen);
            p.setBrush(c.panelAlt);
            p.drawEllipse(centre, 2.5, 2.5);
        }
    }

    namespace {

        // Popup with the Brush Size palette: a dot of that size and the number.
        class PresetPopup : public QFrame {
        public:
            PresetPopup(double maxSize, double current, std::function<void(double)> chosen,
                QWidget *parent)
                : QFrame(parent, Qt::Popup)
                , m_chosen(std::move(chosen))
                , m_current(current)
            {
                for (double s : presetSizes())
                    if (s <= maxSize)
                        m_sizes << s;
                setAttribute(Qt::WA_DeleteOnClose);
                setMouseTracking(true); // Hover highlight follows the pointer without a button
                setFixedSize(112, int(m_sizes.size()) * kRow + 12);
            }

        protected:
            void paintEvent(QPaintEvent *) override
            {
                const ThemeColors &c = Theme::colors();
                QPainter p(this);
                p.setRenderHint(QPainter::Antialiasing);
                p.fillRect(rect(), c.panel);
                p.setPen(c.border);
                p.drawRect(rect().adjusted(0, 0, -1, -1));
                for (int i = 0; i < m_sizes.size(); ++i) {
                    const QRect row(6, 6 + i * kRow, width() - 12, kRow);
                    const bool cur = std::abs(m_sizes[i] - m_current) < 0.5;
                    if (i == m_hover || cur) {
                        p.setPen(Qt::NoPen);
                        p.setBrush(cur ? c.accent.darker(150) : c.panelAlt);
                        p.drawRoundedRect(row.adjusted(0, 1, 0, -1), 3, 3);
                    }
                    const double d = std::min(m_sizes[i], 20.0);
                    p.setPen(Qt::NoPen);
                    p.setBrush(c.text);
                    p.drawEllipse(QPointF(row.left() + 20, row.center().y() + 0.5), d / 2, d / 2);
                    p.setPen(c.text);
                    p.drawText(row.adjusted(44, 0, -8, 0), Qt::AlignVCenter | Qt::AlignRight,
                        tr("%1 px").arg(formatSize(m_sizes[i])));
                }
            }
            void mouseMoveEvent(QMouseEvent *e) override
            {
                const int i = indexAt(e->position().toPoint());
                if (i != m_hover) {
                    m_hover = i;
                    update();
                }
            }
            void mouseReleaseEvent(QMouseEvent *e) override
            {
                const int i = indexAt(e->position().toPoint());
                if (i >= 0 && m_chosen)
                    m_chosen(m_sizes[i]);
                close();
            }

        private:
            static constexpr int kRow = 26;
            int indexAt(const QPoint &pt) const
            {
                const int i = (pt.y() - 6) / kRow;
                if (pt.x() < 6 || pt.x() >= width() - 6)
                    return -1;
                return pt.y() >= 6 && i >= 0 && i < m_sizes.size() ? i : -1;
            }
            QVector<double> m_sizes;
            std::function<void(double)> m_chosen;
            double m_current;
            int m_hover = -1;
        };

        class ClickLabel : public QLabel {
        public:
            using QLabel::QLabel;
            std::function<void()> onClick;

        protected:
            void mouseReleaseEvent(QMouseEvent *e) override
            {
                if (e->button() == Qt::LeftButton && onClick)
                    onClick();
            }
        };

    } // namespace

} // namespace cspui

// ---- ToolSliders ----------------------------------------------------------------

ToolSliders::ToolSliders(ToolManager *tools, QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("toolSliders"));
    setFixedWidth(44);
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 6, 0, 6);
    v->setSpacing(4);

    auto makeLabel = [this]() {
        auto *l = new cspui::ClickLabel(this);
        l->setAlignment(Qt::AlignCenter);
        l->setFixedHeight(20);
        l->setStyleSheet(QStringLiteral("font-size: 11px;"));
        return l;
    };
    auto *sizeLabel = makeLabel();
    sizeLabel->setCursor(Qt::PointingHandCursor);
    sizeLabel->setToolTip(tr("Brush size (px). Click for the quick size list. Ctrl+[ / Ctrl+]"));
    sizeLabel->onClick = [this]() { showPresets(); };
    m_sizeLabel = sizeLabel;
    m_sizeButton = sizeLabel;
    m_size = new cspui::VerticalSlider(this);
    m_size->setToolTip(tr("Brush size (logarithmic)"));
    m_opacityLabel = makeLabel();
    m_opacityLabel->setToolTip(tr("Opacity"));
    m_opacity = new cspui::VerticalSlider(this);
    m_opacity->setToolTip(tr("Opacity"));

    v->addWidget(m_sizeLabel);
    v->addWidget(m_size, 3, Qt::AlignHCenter);
    v->addSpacing(6);
    v->addWidget(m_opacityLabel);
    v->addWidget(m_opacity, 2, Qt::AlignHCenter);

    connect(m_size, &cspui::VerticalSlider::valueChanged, this, &ToolSliders::onSizeSlider);
    connect(m_opacity, &cspui::VerticalSlider::valueChanged, this, &ToolSliders::onOpacitySlider);
    setToolManager(tools);
    refresh();
}

void ToolSliders::setToolManager(ToolManager *tools)
{
    if (m_manager)
        disconnect(m_manager, nullptr, this, nullptr);
    m_manager = tools;
    if (m_manager) {
        connect(m_manager, &ToolManager::currentToolChanged, this, &ToolSliders::bindTool);
        bindTool(m_manager->currentTool());
    } else {
        bindTool(nullptr);
    }
}

void ToolSliders::bindTool(Tool *tool)
{
    if (m_tool)
        disconnect(m_tool, &Tool::optionsChanged, this, nullptr);
    m_tool = tool;
    if (m_tool)
        connect(m_tool, &Tool::optionsChanged, this, [this]() { refresh(); });
    refresh();
}

void ToolSliders::refresh()
{
    const bool hasSize = m_tool && m_tool->hasBrushSize();
    const bool hasOpacity = m_tool && m_tool->hasBrushOpacity();
    m_updating = true;
    m_size->setEnabled(hasSize);
    m_sizeLabel->setEnabled(hasSize);
    m_opacity->setEnabled(hasOpacity);
    m_opacityLabel->setEnabled(hasOpacity);
    if (hasSize) {
        m_size->setValue(cspui::sizeToPosition(m_tool->brushSize(), m_tool->brushSizeMaximum()));
        m_sizeLabel->setText(cspui::formatSize(m_tool->brushSize()));
    } else {
        m_size->setValue(0);
        m_sizeLabel->setText(QStringLiteral("-"));
    }
    if (hasOpacity) {
        m_opacity->setValue(m_tool->brushOpacity());
        m_opacityLabel->setText(QStringLiteral("%1%").arg(std::lround(m_tool->brushOpacity() * 100)));
    } else {
        m_opacity->setValue(0);
        m_opacityLabel->setText(QStringLiteral("-"));
    }
    m_updating = false;
}

void ToolSliders::onSizeSlider(double position)
{
    if (m_updating || !m_tool || !m_tool->hasBrushSize())
        return;
    const double max = m_tool->brushSizeMaximum();
    double size = cspui::positionToSize(position, max);
    // Whole pixels from 10 px up keep the label and the stroke width in step.
    size = size >= 10 ? std::round(size) : std::round(size * 10) / 10;
    m_tool->setBrushSize(size);
    refresh();
}

void ToolSliders::onOpacitySlider(double position)
{
    if (m_updating || !m_tool || !m_tool->hasBrushOpacity())
        return;
    m_tool->setBrushOpacity(std::round(position * 100) / 100);
    refresh();
}

QString ToolSliders::sizeText() const
{
    return m_sizeLabel->text();
}

QString ToolSliders::opacityText() const
{
    return m_opacityLabel->text();
}

void ToolSliders::showPresets()
{
    if (!m_tool || !m_tool->hasBrushSize())
        return;
    QPointer<Tool> tool = m_tool;
    auto *popup = new cspui::PresetPopup(m_tool->brushSizeMaximum(), m_tool->brushSize(),
        [tool](double size) {
            if (tool)
                tool->setBrushSize(size);
        },
        this);
    popup->move(m_sizeButton->mapToGlobal(QPoint(m_sizeButton->width() + 4, 0)));
    popup->show();
}

} // namespace wp
