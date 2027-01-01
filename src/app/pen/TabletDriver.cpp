#include "app/pen/TabletDriver.h"

#include <QSettings>

#ifdef Q_OS_WIN
#include <qt_windows.h>

#include <vector>
#endif

namespace wp::tabletdriver {

QString chosen(const QSettings &settings)
{
    const QString stored = settings.value(QStringLiteral("pen/driver")).toString();
    if (stored == QLatin1String("ink") || stored == QLatin1String("wintab") || stored == QLatin1String("auto"))
        return stored;
    return settings.value(QStringLiteral("pen/useWintab"), false).toBool() ? QStringLiteral("wintab")
                                                                          : QStringLiteral("auto");
}

bool wintab(const QString &choice, bool wintabInstalled, bool windowsKnowsAPen)
{
    if (choice == QLatin1String("wintab"))
        return true;
    return choice == QLatin1String("auto") && wintabInstalled && !windowsKnowsAPen;
}

bool useWintab(const QSettings &settings)
{
#ifdef Q_OS_WIN
    const HMODULE driver = LoadLibraryExW(L"wintab32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (driver)
        FreeLibrary(driver);
    bool pen = false;
    UINT32 count = 0;
    if (GetPointerDevices(&count, nullptr) && count > 0) {
        std::vector<POINTER_DEVICE_INFO> devices(count);
        if (GetPointerDevices(&count, devices.data()))
            for (UINT32 i = 0; i < count && i < devices.size(); ++i)
                pen = pen || devices[i].pointerDeviceType == POINTER_DEVICE_TYPE_INTEGRATED_PEN
                    || devices[i].pointerDeviceType == POINTER_DEVICE_TYPE_EXTERNAL_PEN;
    }
    return wintab(chosen(settings), driver != nullptr, pen);
#else
    Q_UNUSED(settings);
    return false;
#endif
}

} // namespace wp::tabletdriver
