#include "app/Theme.h"

#include <QApplication>
#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPalette>
#include <QStyleFactory>
#include <QSvgRenderer>

namespace wp {

namespace {

    ThemeColors g_colors;
    QString g_current;

    ThemeColors makeColors(const QString &theme)
    {
        ThemeColors c;
        if (theme == QLatin1String("light")) {
            c.dark = false;
            c.window = QColor("#eef0f3");
            c.panel = QColor("#f7f8fa");
            c.panelAlt = QColor("#eceef2");
            c.base = QColor("#ffffff");
            c.border = QColor("#d5d9e0");
            c.text = QColor("#1f2329");
            c.textDim = QColor("#6b7280");
            c.accent = QColor("#2f6fed");
            c.accentText = QColor("#ffffff");
            c.pasteboard = QColor("#c9cdd4");
            c.keyframe = QColor("#e0a100");
            c.exposure = QColor("#c9dcff");
            c.warning = QColor("#d97706");
        } else if (theme == QLatin1String("midnight")) {
            c.window = QColor("#0f1117");
            c.panel = QColor("#151821");
            c.panelAlt = QColor("#1b1f2a");
            c.base = QColor("#10131a");
            c.border = QColor("#252a36");
            c.text = QColor("#dfe3ec");
            c.textDim = QColor("#8a93a6");
            c.accent = QColor("#7c5cff");
            c.accentText = QColor("#ffffff");
            c.pasteboard = QColor("#090b10");
            c.keyframe = QColor("#ffc94d");
            c.exposure = QColor("#2d2a52");
            c.warning = QColor("#f59e0b");
        } else {
            c.window = QColor("#1c1d21");
            c.panel = QColor("#232429");
            c.panelAlt = QColor("#2a2c32");
            c.base = QColor("#1a1b1f");
            c.border = QColor("#33353c");
            c.text = QColor("#d9dce3");
            c.textDim = QColor("#8b8f99");
            c.accent = QColor("#3d8bff");
            c.accentText = QColor("#ffffff");
            c.pasteboard = QColor("#141518");
            c.keyframe = QColor("#ffc247");
            c.exposure = QColor("#2f4a73");
            c.warning = QColor("#f59e0b");
        }
        return c;
    }

    QString styleSheet(const ThemeColors &c)
    {
        // Clean, minimal: flat panels, thin borders, accent for selection.
        QString qss = QStringLiteral(R"(
QMainWindow, QDialog { background: %window; }
QMainWindow::separator { background: %window; width: 4px; height: 4px; }
QMainWindow::separator:hover { background: %accent; }
QDockWidget { color: %textDim; font-weight: 600; titlebar-close-icon: none; }
QDockWidget::title { background: %window; padding: 6px 8px 4px 8px; text-align: left; }
QDockWidget > QWidget { background: %panel; border: 1px solid %border; border-radius: 6px; }
QToolBar { background: %window; border: none; spacing: 2px; padding: 3px; }
QToolBar::separator { background: %border; width: 1px; height: 1px; margin: 4px; }
QToolButton { background: transparent; border: 1px solid transparent; border-radius: 5px; padding: 3px; color: %text; }
QToolButton:hover { background: %panelAlt; border-color: %border; }
QToolButton:checked, QToolButton:pressed { background: %accentSoft; border-color: %accent; }
QToolButton[popupMode="1"] { padding-right: 10px; }
QToolButton::menu-indicator { image: none; width: 0px; }
QMenuBar { background: %window; color: %text; padding: 2px; }
QMenuBar::item { padding: 4px 10px; border-radius: 4px; background: transparent; }
QMenuBar::item:selected { background: %panelAlt; }
QMenu { background: %panel; color: %text; border: 1px solid %border; border-radius: 6px; padding: 4px; }
QMenu::item { padding: 5px 24px 5px 22px; border-radius: 4px; }
QMenu::item:selected { background: %accent; color: %accentText; }
QMenu::item:disabled { color: %textDim; }
QMenu::separator { height: 1px; background: %border; margin: 4px 6px; }
QMenu::indicator { width: 14px; height: 14px; left: 4px; }
QStatusBar { background: %window; color: %textDim; border-top: 1px solid %border; }
QStatusBar::item { border: none; }
QLabel { color: %text; background: transparent; }
QLabel[dim="true"] { color: %textDim; }
QPushButton { background: %panelAlt; color: %text; border: 1px solid %border; border-radius: 5px; padding: 5px 12px; }
QPushButton:hover { border-color: %accent; }
QPushButton:pressed, QPushButton:checked { background: %accentSoft; border-color: %accent; }
QPushButton:default { border-color: %accent; }
QPushButton:disabled { color: %textDim; }
QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox, QPlainTextEdit, QTextEdit, QKeySequenceEdit {
    background: %base; color: %text; border: 1px solid %border; border-radius: 5px; padding: 3px 6px;
    selection-background-color: %accent; selection-color: %accentText; }
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus, QPlainTextEdit:focus { border-color: %accent; }
QComboBox::drop-down { border: none; width: 18px; }
QComboBox QAbstractItemView { background: %panel; color: %text; border: 1px solid %border; selection-background-color: %accent; }
QSpinBox::up-button, QSpinBox::down-button, QDoubleSpinBox::up-button, QDoubleSpinBox::down-button { width: 14px; border: none; }
QCheckBox, QRadioButton { color: %text; spacing: 6px; background: transparent; }
QCheckBox::indicator { width: 14px; height: 14px; border: 1px solid %border; border-radius: 4px; background: %base; }
QCheckBox::indicator:hover { border-color: %accent; }
QCheckBox::indicator:checked { background: %accent; border-color: %accent; image: none; }
QRadioButton::indicator { width: 14px; height: 14px; border: 1px solid %border; border-radius: 7px; background: %base; }
QRadioButton::indicator:checked { background: %accent; border: 3px solid %base; outline: 1px solid %accent; }
QGroupBox { color: %textDim; border: 1px solid %border; border-radius: 6px; margin-top: 14px; padding-top: 6px; }
QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 4px; }
QTabWidget::pane { border: 1px solid %border; border-radius: 6px; background: %panel; top: -1px; }
QTabBar::tab { background: transparent; color: %textDim; padding: 5px 12px; border: none; border-bottom: 2px solid transparent; }
QTabBar::tab:selected { color: %text; border-bottom-color: %accent; }
QTabBar::tab:hover { color: %text; }
QSlider::groove:horizontal { height: 4px; background: %border; border-radius: 2px; }
QSlider::sub-page:horizontal { background: %accent; border-radius: 2px; }
QSlider::handle:horizontal { background: %text; width: 12px; height: 12px; margin: -4px 0; border-radius: 6px; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 0; }
QScrollBar::handle { background: %border; border-radius: 4px; min-height: 24px; min-width: 24px; }
QScrollBar::handle:hover { background: %textDim; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QListView, QTreeView, QTableView, QListWidget, QTreeWidget, QTableWidget {
    background: %base; color: %text; border: 1px solid %border; border-radius: 5px;
    alternate-background-color: %panelAlt; selection-background-color: %accent; selection-color: %accentText; outline: none; }
QHeaderView::section { background: %panelAlt; color: %textDim; border: none; border-right: 1px solid %border; padding: 4px; }
QToolTip { background: %panel; color: %text; border: 1px solid %border; border-radius: 4px; padding: 4px 6px; }
QSplitter::handle { background: %border; }
)");
        QColor soft = c.accent;
        soft.setAlpha(c.dark ? 70 : 45);
        const QString softStr = QStringLiteral("rgba(%1,%2,%3,%4)")
                                    .arg(soft.red())
                                    .arg(soft.green())
                                    .arg(soft.blue())
                                    .arg(soft.alpha());
        qss.replace("%accentSoft", softStr);
        qss.replace("%accentText", c.accentText.name());
        qss.replace("%accent", c.accent.name());
        qss.replace("%window", c.window.name());
        qss.replace("%panelAlt", c.panelAlt.name());
        qss.replace("%panel", c.panel.name());
        qss.replace("%base", c.base.name());
        qss.replace("%border", c.border.name());
        qss.replace("%textDim", c.textDim.name());
        qss.replace("%text", c.text.name());
        return qss;
    }

    QHash<QString, QIcon> &iconCache()
    {
        static QHash<QString, QIcon> cache;
        return cache;
    }

    QPixmap renderSvg(const QByteArray &svg, const QSize &size, qreal dpr)
    {
        QSvgRenderer renderer(svg);
        QPixmap pm(size * dpr);
        pm.setDevicePixelRatio(dpr);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        renderer.render(&p, QRectF(QPointF(0, 0), QSizeF(size)));
        return pm;
    }

    // Renders the SVG crisply at whatever size Qt asks for.
    class SvgIconEngine : public QIconEngine {
    public:
        SvgIconEngine(QByteArray normal, QByteArray active, QByteArray disabled)
            : m_normal(std::move(normal))
            , m_active(std::move(active))
            , m_disabled(std::move(disabled))
        {
        }
        void paint(QPainter *p, const QRect &rect, QIcon::Mode mode, QIcon::State state) override
        {
            QSvgRenderer r(svgFor(mode, state));
            r.render(p, rect);
        }
        QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
        {
            return scaledPixmap(size, mode, state, 1.0);
        }
        QPixmap scaledPixmap(
            const QSize &size, QIcon::Mode mode, QIcon::State state, qreal scale) override
        {
            return renderSvg(svgFor(mode, state), size, scale);
        }
        QIconEngine *clone() const override
        {
            return new SvgIconEngine(m_normal, m_active, m_disabled);
        }

    private:
        const QByteArray &svgFor(QIcon::Mode mode, QIcon::State state) const
        {
            if (mode == QIcon::Disabled)
                return m_disabled;
            if (state == QIcon::On || mode == QIcon::Selected)
                return m_active;
            return m_normal;
        }
        QByteArray m_normal, m_active, m_disabled;
    };

} // namespace

QStringList Theme::available()
{
    return { QStringLiteral("dark"), QStringLiteral("light"), QStringLiteral("midnight") };
}

QString Theme::displayName(const QString &theme)
{
    if (theme == QLatin1String("light"))
        return QCoreApplication::translate("wp::Theme", "Light");
    if (theme == QLatin1String("midnight"))
        return QCoreApplication::translate("wp::Theme", "Midnight");
    return QCoreApplication::translate("wp::Theme", "Dark");
}

void Theme::apply(const QString &theme)
{
    g_current = available().contains(theme) ? theme : QStringLiteral("dark");
    g_colors = makeColors(g_current);
    const ThemeColors &c = g_colors;

    qApp->setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    QPalette pal;
    pal.setColor(QPalette::Window, c.window);
    pal.setColor(QPalette::WindowText, c.text);
    pal.setColor(QPalette::Base, c.base);
    pal.setColor(QPalette::AlternateBase, c.panelAlt);
    pal.setColor(QPalette::Text, c.text);
    pal.setColor(QPalette::Button, c.panelAlt);
    pal.setColor(QPalette::ButtonText, c.text);
    pal.setColor(QPalette::Highlight, c.accent);
    pal.setColor(QPalette::HighlightedText, c.accentText);
    pal.setColor(QPalette::ToolTipBase, c.panel);
    pal.setColor(QPalette::ToolTipText, c.text);
    pal.setColor(QPalette::PlaceholderText, c.textDim);
    pal.setColor(QPalette::Mid, c.border);
    pal.setColor(QPalette::Dark, c.border.darker(120));
    pal.setColor(QPalette::Light, c.panelAlt.lighter(110));
    pal.setColor(QPalette::Link, c.accent);
    pal.setColor(QPalette::Disabled, QPalette::Text, c.textDim);
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, c.textDim);
    pal.setColor(QPalette::Disabled, QPalette::WindowText, c.textDim);
    qApp->setPalette(pal);
    qApp->setStyleSheet(styleSheet(c));
    clearIconCache();
    emit ThemeNotifier::instance() -> themeChanged();
}

ThemeNotifier *ThemeNotifier::instance()
{
    static ThemeNotifier *notifier = new ThemeNotifier();
    return notifier;
}

const ThemeColors &Theme::colors()
{
    if (g_current.isEmpty())
        g_colors = makeColors(QStringLiteral("dark"));
    return g_colors;
}

QString Theme::current()
{
    return g_current.isEmpty() ? QStringLiteral("dark") : g_current;
}

QIcon icon(const QString &name)
{
    auto &cache = iconCache();
    auto it = cache.constFind(name);
    if (it != cache.cend())
        return *it;

    QFile f(QStringLiteral(":/icons/%1.svg").arg(name));
    QIcon result;
    if (f.open(QIODevice::ReadOnly)) {
        const QByteArray svg = f.readAll();
        // Optional "<name>-active.svg": a different drawing (e.g. filled or
        // duotone) shown when the button is checked/selected.
        QByteArray activeSvg = svg;
        QFile af(QStringLiteral(":/icons/%1-active.svg").arg(name));
        if (af.open(QIODevice::ReadOnly))
            activeSvg = af.readAll();
        const ThemeColors &c = Theme::colors();
        // Icons are drawn with #d0d4dc (main) and may use #8a90a0 (secondary
        // tone) and #4f8cff (accent detail); each is mapped to the theme.
        auto recolor = [&](QByteArray s, const QColor &main, const QColor &secondary) {
            s.replace("#d0d4dc", main.name().toLatin1());
            s.replace("#D0D4DC", main.name().toLatin1());
            s.replace("#8a90a0", secondary.name().toLatin1());
            s.replace("#8A90A0", secondary.name().toLatin1());
            s.replace("#4f8cff", c.accent.name().toLatin1());
            s.replace("#4F8CFF", c.accent.name().toLatin1());
            return s;
        };
        result = QIcon(new SvgIconEngine(recolor(svg, c.text, c.textDim),
            recolor(activeSvg, c.accent, c.accent.lighter(135)),
            recolor(svg, c.textDim, c.textDim)));
    } else {
        QPixmap png(QStringLiteral(":/icons/%1.png").arg(name));
        if (!png.isNull())
            result = QIcon(png);
    }
    cache.insert(name, result);
    return result;
}

void clearIconCache()
{
    iconCache().clear();
}

} // namespace wp
