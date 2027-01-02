#include "agent/Connections.h"
#include "agent/LocalName.h"
#include "app/Application.h"
#include "app/SpinSteps.h"
#include "app/pen/HandSide.h"
#include "app/pen/TabletDriver.h"

#include "app/MainWindow.h"
#include "agent/Mcp.h"
#include "app/Preferences.h"
#include "app/Theme.h"
#include "io/ProjectIO.h"
#include "version.h"

#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QIcon>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSettings>
#include <QTextEdit>

namespace wp {

namespace {

    // While typing in a text field, plain keys (letters, digits, Return, Delete,
    // +/-, arrows...) must reach the field instead of triggering single-key
    // application shortcuts such as A (hide layer), K (show strokes) or
    // Return (play). Shortcuts with Ctrl/Alt/Meta still work.
    class TextInputShortcutGuard : public QObject {
    public:
        using QObject::QObject;

    protected:
        bool eventFilter(QObject *watched, QEvent *event) override
        {
            if (event->type() == QEvent::ShortcutOverride) {
                auto *ke = static_cast<QKeyEvent *>(event);
                const Qt::KeyboardModifiers mods
                    = ke->modifiers() & ~(Qt::ShiftModifier | Qt::KeypadModifier);
                if (mods == Qt::NoModifier && isTextInput(qobject_cast<QWidget *>(watched))) {
                    event->accept();
                    return false;
                }
            }
            return QObject::eventFilter(watched, event);
        }

    private:
        static bool isTextInput(QWidget *w)
        {
            if (!w)
                return false;
            if (qobject_cast<QLineEdit *>(w) || qobject_cast<QAbstractSpinBox *>(w)
                || qobject_cast<QTextEdit *>(w) || qobject_cast<QPlainTextEdit *>(w)
                || qobject_cast<QKeySequenceEdit *>(w))
                return true;
            if (auto *combo = qobject_cast<QComboBox *>(w))
                return combo->isEditable();
            return false;
        }
    };

} // namespace

int runApplication(int argc, char *argv[])
{
    QApplication::setApplicationName(QStringLiteral("WiderPro"));
    QApplication::setApplicationDisplayName(QStringLiteral("WiderPro"));
    QApplication::setApplicationVersion(QStringLiteral(WIDERPRO_VERSION));
    QApplication::setOrganizationName(QStringLiteral("qsynk"));
    QApplication::setDesktopFileName(QStringLiteral("widerpro"));
    QApplication::setHighDpiScaleFactorRoundingPolicy(
        Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

#ifdef Q_OS_WIN
    {
        // Pen input: Windows Ink or Wintab, by itself or as chosen in
        // Preferences (must be decided before QApplication is created).
        QSettings s(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("qsynk"),
            QStringLiteral("WiderPro"));
        if (tabletdriver::useWintab(s)
            && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
            qputenv("QT_QPA_PLATFORM", "windows:nowmpointer");
    }
#endif

    QApplication app(argc, argv);
    app.installEventFilter(new TextInputShortcutGuard(&app));
    app.installEventFilter(new HandSide(&app));
    app.installEventFilter(new SpinSteps(&app));
    app.setWindowIcon(QIcon(QStringLiteral(":/icons/widerpro.png")));
    // Tablet events drive the canvas; don't turn them into mouse events too early.
    QApplication::setAttribute(Qt::AA_SynthesizeMouseForUnhandledTabletEvents, true);
    // Every sample of a pen, mouse or finger is a point of the line: Qt must not
    // merge the ones that arrive while a picture is being painted.
    QApplication::setAttribute(Qt::AA_CompressHighFrequencyEvents, false);
    QApplication::setAttribute(Qt::AA_CompressTabletEvents, false);

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("WiderPro 2D animation"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("scene"), QStringLiteral("Scene file to open"));
    parser.addOption({ "mcp", QCoreApplication::translate("wp::Application", "Enable local MCP on a private connection name"), "name" });
    parser.addOption({ "minimized", QCoreApplication::translate("wp::Application", "Start minimized") });
    parser.process(app);

    Theme::apply(Preferences::instance()->theme());

    MainWindow window;
    const bool mcp = parser.isSet("mcp");
    window.setProperty("mcpStartup", mcp);
    const QStringList args = parser.positionalArguments();
    const bool file = !args.isEmpty() && QFileInfo::exists(args.first());
    // Before the window is shown, so that the editor is never seen first. The
    // start screen also lists work that was not closed properly.
    const bool start = !mcp && !file && atStart() == AtStart::Screen;
    if (start)
        window.showStart(false);
    if (parser.isSet("minimized"))
        window.showMinimized();
    else
        window.show();
    if (file)
        window.openFile(args.first());
    else if (!mcp && !start)
        window.recoverUntitledAutosave();
    agent::Connections::of(window.context())->restore();
    // Our helper starts us under the usual name, which may be in use already.
    if (mcp && !agent::listen(window.context(), parser.value("mcp")) && parser.value("mcp") != agent::localName())
        return 2;

    return app.exec();
}

} // namespace wp
