#include "app/Theme.h"

#include "app/Preferences.h"

#include <cmath>
#include <algorithm>
#include <memory>
#include <QApplication>
#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPalette>
#include <QProxyStyle>
#include <QStyleFactory>
#include <QSvgRenderer>

namespace wp {

namespace {

    // No little pictures on OK and Cancel, whatever the desktop likes.
    class PlainStyle : public QProxyStyle {
    public:
        PlainStyle()
            : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion")))
        {
        }
        int styleHint(StyleHint hint, const QStyleOption *option, const QWidget *widget,
            QStyleHintReturn *data) const override
        {
            return hint == SH_DialogButtonBox_ButtonsHaveIcons ? 0
                                                               : QProxyStyle::styleHint(hint, option, widget, data);
        }
    };


    ThemeColors g_colors;
    QString g_current;

    // The hue changes; how strong and how light the accent is stays the theme's.
    QColor accentFor(const QColor &like, int hue)
    {
        return QColor::fromHsv(std::clamp(hue, 0, 359), like.hsvSaturation(), like.value());
    }

    ThemeColors makeColors(const QString &theme)
    {
        ThemeColors c;
        if (theme == QLatin1String("light")) {
            c.dark = false;
            c.window = QColor("#ececee");
            c.panel = QColor("#f6f6f7");
            c.panelAlt = QColor("#e6e6e9");
            c.base = QColor("#ffffff");
            c.border = QColor("#d2d2d7");
            c.text = QColor("#1c1c1f");
            c.textDim = QColor("#76767e");
            c.accent = QColor("#3f8fdc");
            c.accentText = QColor("#ffffff");
            c.pasteboard = QColor("#dcdcdf");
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
            // Neutral greys: a tinted interface shifts how colours on the
            // canvas are seen.
            c.window = QColor("#1b1b1d");
            c.panel = QColor("#222224");
            c.panelAlt = QColor("#2c2c2f");
            c.base = QColor("#171719");
            c.border = QColor("#3a3a3e");
            c.text = QColor("#ededf0");
            c.textDim = QColor("#8e8e96");
            c.accent = QColor("#66b3f6");
            c.accentText = QColor("#0e1a26");
            c.pasteboard = QColor("#333336");
            c.keyframe = QColor("#f5b13d");
            c.exposure = QColor("#2b4468");
            c.warning = QColor("#f59e0b");
        }
        if (const int hue = Theme::accentHue(); hue >= 0) {
            c.accent = accentFor(c.accent, hue);
            c.accentText = qGray(c.accent.rgb()) > 140 ? QColor("#0e1a26") : QColor("#ffffff");
        }
        // Semantic colours shared by every theme.
        c.breakdown = QColor("#5aa0ff");
        c.inbetween = QColor("#9aa0ab");
        c.traceRed = QColor("#ff5252");
        c.traceBlue = QColor("#4f8cff");
        c.traceGreen = QColor("#3ccf7a");
        return c;
    }

    QString styleSheet(const ThemeColors &c)
    {
        // Clean, minimal: flat panels, thin borders, accent for selection.
        QString qss = QStringLiteral(R"(
QMainWindow, QDialog { background: %window; }
QToolBar { background: %window; border: none; spacing: 2px; padding: 4px; }
QToolBar::separator { background: %border; width: 1px; height: 1px; margin: 4px; }
QToolButton { background: transparent; border: 1px solid transparent; border-radius: 6px; padding: 3px; color: %text; }
QToolButton:hover { background: %panelAlt; border-color: %border; }
QToolButton:checked, QToolButton:pressed { background: %accentSoft; border-color: %accent; }
QToolButton:disabled { color: %textDim; }
QToolButton[popupMode="1"] { padding-right: 3px; }
QToolButton::menu-indicator { image: none; width: 0px; }
QToolButton#topChip { background: transparent; border: none; border-radius: 7px; padding: 3px 10px; color: %text; }
QToolButton#topChip:hover { background: %panelAlt; }
QLabel#toast { background: rgba(40,40,43,235); color: #f2f2f4; border-radius: 6px; padding: 6px 12px; }
QFrame#barSeparator { background: %border; border: none; margin: 0px 5px; }
QMenuBar { background: transparent; color: %text; padding: 0px; spacing: 0px; }
QMenuBar::item { padding: 5px 8px; margin: 0px 1px; border-radius: 6px; background: transparent; }
QMenuBar::item:selected, QMenuBar::item:pressed { background: %panelAlt; }
QMenu { background: %panel; color: %text; border: 1px solid %border; border-radius: 8px; padding: 5px; }
QMenu::item { padding: 5px 22px 5px 30px; border-radius: 5px; margin: 0px; }
QMenu::item:selected { background: %accent; color: %accentText; }
QMenu::item:disabled { color: %textDim; background: transparent; }
QMenu::icon { left: 8px; }
QMenu::separator { height: 1px; background: %border; margin: 5px 8px; }
QMenu::indicator { width: 14px; height: 14px; left: 8px; }
QMenu::right-arrow { margin-right: 6px; }
QLabel { color: %text; background: transparent; }
QScrollArea { background: transparent; border: none; }
QScrollArea > QWidget > QWidget { background: transparent; }
QLabel[dim="true"] { color: %textDim; }
QWidget[card="true"] { background: %panelAlt; border-radius: 12px; }
QPushButton { background: %panelAlt; color: %text; border: 1px solid %border; border-radius: 6px; padding: 3px 14px; min-height: 18px; }
QPushButton:hover { border-color: %accent; }
QPushButton:pressed, QPushButton:checked { background: %accentSoft; border-color: %accent; }
QPushButton:default { border-color: %accent; }
QPushButton:disabled { color: %textDim; }
QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox, QPlainTextEdit, QTextEdit, QKeySequenceEdit {
    background: %base; color: %text; border: 1px solid %border; border-radius: 6px; padding: 3px 8px; min-height: 18px;
    selection-background-color: %accent; selection-color: %accentText; }
QPlainTextEdit, QTextEdit { min-height: 0px; }
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus, QPlainTextEdit:focus, QTextEdit:focus { border-color: %accent; }
QLineEdit:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled, QComboBox:disabled { color: %textDim; }
QDoubleSpinBox[buttonSymbols="2"], QSpinBox[buttonSymbols="2"] { padding: 2px 6px; }
QComboBox::drop-down { border: none; width: 18px; }
QComboBox QAbstractItemView { background: %panel; color: %text; border: 1px solid %border; selection-background-color: %accent; outline: none; }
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
QTabBar::tab { background: transparent; color: %textDim; padding: 6px 12px; border: none; border-bottom: 2px solid transparent; }
QTabBar::tab:selected { color: %text; border-bottom-color: %accent; }
QTabBar::tab:hover { color: %text; }
QSlider::groove:horizontal { height: 4px; background: %border; border-radius: 2px; }
QSlider::sub-page:horizontal { background: %accent; border-radius: 2px; }
QSlider::handle:horizontal { background: %text; width: 12px; height: 12px; margin: -4px 0; border-radius: 6px; }
QSlider::handle:horizontal:hover { background: %accent; }
QSlider::groove:horizontal:disabled { background: %border; }
QSlider::sub-page:horizontal:disabled { background: %textDim; }
QSlider::handle:horizontal:disabled { background: %textDim; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 2px 2px 2px 0px; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 0px 2px 2px 2px; }
QScrollBar::handle { background: %border; border-radius: 3px; min-height: 28px; min-width: 28px; }
QScrollBar::handle:hover, QScrollBar::handle:pressed { background: %textDim; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QListView, QTreeView, QTableView, QListWidget, QTreeWidget, QTableWidget {
    background: %base; color: %text; border: 1px solid %border; border-radius: 6px;
    alternate-background-color: %panelAlt; selection-background-color: %accent; selection-color: %accentText; outline: none; }
QHeaderView::section { background: %panelAlt; color: %textDim; border: none; border-right: 1px solid %border; padding: 4px; }
QToolTip { background: %panel; color: %text; border: 1px solid %border; border-radius: 6px; padding: 4px 8px; }
QSplitter::handle { background: %border; }
QLineEdit#paletteEdit { background: transparent; border: none; border-radius: 0px; padding: 0px 18px; }
QAbstractItemView[flat="true"] { background: transparent; border: none; border-radius: 0px; padding: 0px; }
QListView#paletteList { background: transparent; border: none; border-radius: 0px; padding: 4px 0px; }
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
            // An icon is painted again and again at one size and on whole
            // pixels: kept as a picture then, which takes a tenth of the time.
            const double dpr = p->device()->devicePixelRatioF();
            const QPointF at = (p->transform().map(QPointF(rect.topLeft()))) * dpr;
            if (p->transform().type() <= QTransform::TxTranslate && !rect.isEmpty() && rect.width() <= 128
                && std::abs(at.x() - std::round(at.x())) < 1e-3 && std::abs(at.y() - std::round(at.y())) < 1e-3
                && std::abs(dpr - std::round(dpr)) < 1e-3) {
                const int v = variantFor(mode, state);
                Kept &kept = m_kept[v];
                if (kept.size != rect.size() || kept.dpr != dpr) {
                    kept = { rect.size(), dpr, renderSvg(svgFor(mode, state), rect.size(), dpr) };
                }
                p->drawPixmap(rect.topLeft(), kept.picture);
                return;
            }
            rendererFor(mode, state).render(p, rect);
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
        int variantFor(QIcon::Mode mode, QIcon::State state) const
        {
            if (mode == QIcon::Disabled)
                return 2;
            if (state == QIcon::On || mode == QIcon::Selected)
                return 1;
            return 0;
        }
        const QByteArray &svgFor(QIcon::Mode mode, QIcon::State state) const
        {
            const int v = variantFor(mode, state);
            return v == 2 ? m_disabled : (v == 1 ? m_active : m_normal);
        }
        // Parsed once per colour variant instead of on every paint.
        QSvgRenderer &rendererFor(QIcon::Mode mode, QIcon::State state)
        {
            const int v = variantFor(mode, state);
            if (!m_renderers[v])
                m_renderers[v] = std::make_unique<QSvgRenderer>(svgFor(mode, state));
            return *m_renderers[v];
        }
        struct Kept {
            QSize size;
            double dpr = 0;
            QPixmap picture;
        };
        Kept m_kept[3];
        QByteArray m_normal, m_active, m_disabled;
        std::unique_ptr<QSvgRenderer> m_renderers[3];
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

    qApp->setStyle(new PlainStyle);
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
    static const QFont systemFont = qApp->font();
    QFont font = systemFont;
    if (fontSize() > 0)
        font.setPointSize(fontSize());
    qApp->setFont(font);
    qApp->setPalette(pal);
    qApp->setStyleSheet(styleSheet(c));
    clearIconCache();
    emit ThemeNotifier::instance() -> themeChanged();
}

int Theme::accentHue()
{
    return std::clamp(Preferences::instance()->value("appearance/accentHue", -1).toInt(), -1, 359);
}

void Theme::setAccentHue(int hue)
{
    Preferences::instance()->setValue("appearance/accentHue", std::clamp(hue, -1, 359));
}

QColor Theme::accentForHue(int hue)
{
    const QColor like(current() == QLatin1String("light") ? "#3f8fdc"
            : current() == QLatin1String("midnight")      ? "#7c5cff"
                                                          : "#66b3f6");
    return accentFor(like, hue);
}

int Theme::fontSize()
{
    const int v = Preferences::instance()->value("appearance/fontSize", 0).toInt();
    return v <= 0 ? 0 : std::clamp(v, 8, 20);
}

void Theme::setFontSize(int points)
{
    Preferences::instance()->setValue("appearance/fontSize", points <= 0 ? 0 : std::clamp(points, 8, 20));
}

ThemeNotifier *ThemeNotifier::instance()
{
    static ThemeNotifier *notifier = []() {
        auto *n = new ThemeNotifier();
        // Whoever changes the setting, the window follows at once.
        QObject::connect(Preferences::instance(), &Preferences::changed, n, [](const QString &key) {
            if (key == QLatin1String("appearance/theme"))
                Theme::apply(Preferences::instance()->theme());
            else if (key == QLatin1String("appearance/accentHue") || key == QLatin1String("appearance/fontSize"))
                Theme::apply(Theme::current());
        });
        return n;
    }();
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
