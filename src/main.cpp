#include "MainWindow.h"
#include "version.h"

#include <QApplication>
#include <QIcon>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("WiderPro"));
    QApplication::setApplicationDisplayName(QStringLiteral("WiderPro"));
    QApplication::setApplicationVersion(QStringLiteral(WIDERPRO_VERSION));
    QApplication::setOrganizationName(QStringLiteral("qsynk"));
    QApplication::setDesktopFileName(QStringLiteral("widerpro"));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/icons/widerpro.png")));

    MainWindow window;
    window.show();
    return app.exec();
}
