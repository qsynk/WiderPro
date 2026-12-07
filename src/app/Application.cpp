#include "app/Application.h"

#include "app/MainWindow.h"
#include "app/Preferences.h"
#include "app/Theme.h"
#include "io/ProjectIO.h"
#include "version.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QIcon>
#include <QSettings>

namespace wp {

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
        // Pen input: Windows Ink by default; Wintab when chosen in Preferences
        // (must be decided before QApplication is created).
        QSettings s(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("qsynk"),
            QStringLiteral("WiderPro"));
        if (s.value("pen/useWintab", false).toBool()
            && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
            qputenv("QT_QPA_PLATFORM", "windows:nowmpointer");
    }
#endif

    QApplication app(argc, argv);
    app.setWindowIcon(QIcon(QStringLiteral(":/icons/widerpro.png")));
    // Tablet events drive the canvas; don't turn them into mouse events too early.
    QApplication::setAttribute(Qt::AA_SynthesizeMouseForUnhandledTabletEvents, true);

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("WiderPro 2D animation"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("scene"), QStringLiteral("Scene file to open"));
    parser.process(app);

    Theme::apply(Preferences::instance()->theme());

    MainWindow window;
    window.show();
    const QStringList args = parser.positionalArguments();
    if (!args.isEmpty() && QFileInfo::exists(args.first()))
        window.openFile(args.first());

    return app.exec();
}

} // namespace wp
