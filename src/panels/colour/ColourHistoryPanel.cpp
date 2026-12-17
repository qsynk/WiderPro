#include "panels/colour/ColourHistoryPanel.h"

#include "app/Preferences.h"
#include "app/Theme.h"
#include "core/Document.h"
#include "panels/colour/ColourOps.h"
#include "widgets/colour/ColourWidgets.h"

#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace wp {

namespace {

    constexpr const char *kHistoryPrefKey = "colour/history";
    constexpr int kTileSize = 24;
    constexpr int kTileGap = 4;

} // namespace

// Compact wrapping grid of recent colour tiles.
class ColourHistoryGrid : public QWidget {
public:
    std::function<void(int)> onClicked;
    std::function<void(int, const QPoint &)> onContextMenu;

    explicit ColourHistoryGrid(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setMouseTracking(true);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
        connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this,
            [this]() { update(); });
    }

    void setColors(const QVector<QColor> &colors)
    {
        m_colors = colors;
        updateGeometry();
        update();
    }

    QSize sizeHint() const override
    {
        const int cols = columnsForWidth(std::max(width(), 180));
        const int rows = std::max(1, (int(m_colors.size()) + cols - 1) / cols);
        return QSize(cols * (kTileSize + kTileGap) + kTileGap,
            rows * (kTileSize + kTileGap) + kTileGap);
    }

    QSize minimumSizeHint() const override { return { 120, kTileSize + kTileGap * 2 }; }

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override
    {
        const int cols = columnsForWidth(w);
        const int rows = std::max(1, (int(m_colors.size()) + cols - 1) / cols);
        return rows * (kTileSize + kTileGap) + kTileGap;
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const ThemeColors &tc = Theme::colors();

        if (m_colors.isEmpty()) {
            p.setPen(tc.textDim);
            p.drawText(rect().adjusted(6, 6, -6, -6), Qt::AlignCenter | Qt::TextWordWrap,
                ColourHistoryPanel::tr("Recently used colours appear here."));
            return;
        }

        const int cols = columnsForWidth(width());
        for (int i = 0; i < m_colors.size(); ++i) {
            const QRect r = tileRect(i, cols);
            if (m_colors[i].alpha() < 255)
                paintChecker(&p, r.adjusted(1, 1, -1, -1), 4);
            p.setPen(Qt::NoPen);
            p.setBrush(m_colors[i]);
            p.drawRoundedRect(r, 3, 3);

            const bool hovered = (i == m_hover);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(hovered ? tc.accent : tc.border, hovered ? 2.0 : 1.0));
            p.drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
        }
    }

    void mouseMoveEvent(QMouseEvent *e) override
    {
        const int idx = indexAt(e->position().toPoint());
        if (idx != m_hover) {
            m_hover = idx;
            setCursor(idx >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
            update();
        }
    }

    void leaveEvent(QEvent *) override
    {
        if (m_hover != -1) {
            m_hover = -1;
            update();
        }
    }

    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() != Qt::LeftButton)
            return;
        const int idx = indexAt(e->position().toPoint());
        if (idx >= 0 && onClicked)
            onClicked(idx);
    }

    void contextMenuEvent(QContextMenuEvent *e) override
    {
        const int idx = indexAt(e->pos());
        if (idx >= 0 && onContextMenu)
            onContextMenu(idx, e->globalPos());
    }

    bool event(QEvent *e) override
    {
        if (e->type() == QEvent::ToolTip) {
            auto *he = static_cast<QHelpEvent *>(e);
            const int idx = indexAt(he->pos());
            if (idx >= 0 && idx < m_colors.size()) {
                const QColor &c = m_colors[idx];
                QToolTip::showText(he->globalPos(),
                    ColourHistoryPanel::tr("%1  (R %2, G %3, B %4, A %5)")
                        .arg(c.name(QColor::HexRgb).toUpper())
                        .arg(c.red())
                        .arg(c.green())
                        .arg(c.blue())
                        .arg(c.alpha()),
                    this);
            } else {
                QToolTip::hideText();
            }
            return true;
        }
        return QWidget::event(e);
    }

    void resizeEvent(QResizeEvent *e) override
    {
        QWidget::resizeEvent(e);
        updateGeometry();
    }

private:
    int columnsForWidth(int w) const
    {
        return std::max(1, (std::max(w, kTileSize) - kTileGap) / (kTileSize + kTileGap));
    }

    QRect tileRect(int index, int cols) const
    {
        const int row = index / cols;
        const int col = index % cols;
        return QRect(kTileGap + col * (kTileSize + kTileGap),
            kTileGap + row * (kTileSize + kTileGap), kTileSize, kTileSize);
    }

    int indexAt(const QPoint &pt) const
    {
        const int cols = columnsForWidth(width());
        for (int i = 0; i < m_colors.size(); ++i)
            if (tileRect(i, cols).contains(pt))
                return i;
        return -1;
    }

    QVector<QColor> m_colors;
    int m_hover = -1;
};

ColourHistoryPanel::ColourHistoryPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    auto *header = new QHBoxLayout;
    header->setSpacing(4);
    m_countLabel = new QLabel;
    auto *addBtn = new QPushButton(tr("+ Current"));
    addBtn->setToolTip(tr("Record the current swatch colour into history"));
    m_clearBtn = new QPushButton(tr("Clear"));
    m_clearBtn->setToolTip(tr("Clear colour history"));
    header->addWidget(m_countLabel, 1);
    header->addWidget(addBtn);
    header->addWidget(m_clearBtn);
    root->addLayout(header);

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_grid = new ColourHistoryGrid(scroll);
    scroll->setWidget(m_grid);
    root->addWidget(scroll, 1);

    connect(addBtn, &QPushButton::clicked, this, [this]() { recordCurrentDocumentColor(); });
    connect(m_clearBtn, &QPushButton::clicked, this, [this]() { clearHistory(); });

    m_grid->onClicked = [this](int index) {
        if (index >= 0 && index < m_colors.size())
            pickColor(m_colors[index], false);
    };
    m_grid->onContextMenu = [this](int index, const QPoint &globalPos) {
        if (index < 0 || index >= m_colors.size())
            return;
        const QColor c = m_colors[index];
        QMenu menu(this);
        menu.addAction(tr("Use Colour"), this, [this, c]() { pickColor(c, false); });
        menu.addAction(tr("Add as New Swatch"), this, [this, c]() { pickColor(c, true); });
        menu.addSeparator();
        menu.addAction(tr("Remove from History"), this, [this, index]() { removeAt(index); });
        menu.exec(globalPos);
    };

    m_settleTimer.setSingleShot(true);
    m_settleTimer.setInterval(400);
    connect(&m_settleTimer, &QTimer::timeout, this, &ColourHistoryPanel::recordCurrentDocumentColor);

    if (m_ctx.doc) {
        connect(m_ctx.doc, &Document::currentColorChanged, this, [this](ColorId) {
            if (!m_internalPick)
                recordCurrentDocumentColor();
        });
        connect(m_ctx.doc, &Document::paletteChanged, this, [this]() {
            if (!m_internalPick)
                m_settleTimer.start();
        });
        connect(m_ctx.doc, &Document::documentReset, this, [this]() {
            m_settleTimer.stop();
        });
    }

    connect(Preferences::instance(), &Preferences::changed, this, [this](const QString &key) {
        if (key == QLatin1String(kHistoryPrefKey))
            loadFromPreferences();
    });
    loadFromPreferences();
    updateHeader();
}

void ColourHistoryPanel::setMaxEntries(int maxEntries)
{
    m_maxEntries = std::clamp(maxEntries, 1, 256);
    if (m_colors.size() > m_maxEntries) {
        m_colors.resize(m_maxEntries);
        m_grid->setColors(m_colors);
        saveToPreferences();
        updateHeader();
        emit historyChanged();
    }
}

void ColourHistoryPanel::recordColor(const QColor &color)
{
    if (!color.isValid())
        return;
    const QRgb rgba = color.rgba();
    for (int i = 0; i < m_colors.size(); ++i) {
        if (m_colors[i].rgba() == rgba) {
            if (i == 0)
                return;
            m_colors.removeAt(i);
            break;
        }
    }
    m_colors.prepend(color);
    if (m_colors.size() > m_maxEntries)
        m_colors.resize(m_maxEntries);
    m_grid->setColors(m_colors);
    saveToPreferences();
    updateHeader();
    emit historyChanged();
}

void ColourHistoryPanel::removeAt(int index)
{
    if (index < 0 || index >= m_colors.size())
        return;
    m_colors.removeAt(index);
    m_grid->setColors(m_colors);
    saveToPreferences();
    updateHeader();
    emit historyChanged();
}

void ColourHistoryPanel::clearHistory()
{
    if (m_colors.isEmpty())
        return;
    m_colors.clear();
    m_grid->setColors(m_colors);
    saveToPreferences();
    updateHeader();
    emit historyChanged();
}

ColorId ColourHistoryPanel::pickColor(const QColor &color, bool forceNewSwatch)
{
    if (!m_ctx.doc || !color.isValid())
        return 0;
    const PaletteList &pl = m_ctx.doc->scene().palettes;
    ColorId id = forceNewSwatch ? 0 : pl.findColor(color);
    if (!id && !pl.isEmpty()) {
        id = colourops::addSwatch(m_ctx.doc, pl.palettes.first().uid, {}, color);
    }
    if (id) {
        m_internalPick = true;
        m_ctx.doc->setCurrentColor(id);
        m_internalPick = false;
        recordColor(color);
    }
    return id;
}

void ColourHistoryPanel::recordCurrentDocumentColor()
{
    if (!m_ctx.doc)
        return;
    const Swatch *sw = m_ctx.doc->scene().palettes.resolve(m_ctx.doc->currentColor());
    if (sw)
        recordColor(sw->representativeColor());
}

void ColourHistoryPanel::loadFromPreferences()
{
    if (!m_persist)
        return;
    const QStringList hexList = Preferences::instance()->value(QLatin1String(kHistoryPrefKey))
                                    .toStringList();
    m_colors.clear();
    for (const QString &s : hexList) {
        const QColor c = QColor::fromString(s);
        if (c.isValid() && m_colors.size() < m_maxEntries)
            m_colors.push_back(c);
    }
    m_grid->setColors(m_colors);
    updateHeader();
}

void ColourHistoryPanel::saveToPreferences() const
{
    if (!m_persist)
        return;
    QStringList hexList;
    hexList.reserve(m_colors.size());
    for (const QColor &c : m_colors)
        hexList.push_back(c.name(QColor::HexArgb));
    Preferences::instance()->setValue(QLatin1String(kHistoryPrefKey), hexList);
}

void ColourHistoryPanel::updateHeader()
{
    m_countLabel->setText(tr("%n colour(s)", "", int(m_colors.size())));
    m_clearBtn->setEnabled(!m_colors.isEmpty());
}

WP_REGISTER_PANEL({ "colourhistory", QT_TRANSLATE_NOOP("wp::Panels", "Colour History"),
    Qt::RightDockWidgetArea, false, 34, "right-bottom",
    [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new ColourHistoryPanel(ctx, parent);
    } })

} // namespace wp
