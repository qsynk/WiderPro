#include "app/Application.h"

#ifdef __linux__
#include <QCoreApplication>
#include <QFile>
#include <cstring>
#include <unistd.h>
#endif

int main(int argc, char *argv[])
{
#ifdef __linux__
    // AppImage paths inside the mount change between runs. Re-enter the image
    // and execute its sibling adapter without booting a GUI or touching stdout.
    if (argc == 3 && std::strcmp(argv[1], "--mcp-stdio") == 0) {
        QCoreApplication app(argc, argv);
        const auto path = QFile::encodeName(app.applicationDirPath() + "/widerpro-mcp");
        execl(path.constData(), "widerpro-mcp", argv[2], static_cast<char *>(nullptr));
        return 1;
    }
#endif
    return wp::runApplication(argc, argv);
}
