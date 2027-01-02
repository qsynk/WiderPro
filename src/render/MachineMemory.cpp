#include "render/MachineMemory.h"

#include <QByteArrayList>
#include <QFile>

#include <algorithm>

#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX // std::min and std::max below
#endif
#include <windows.h>
#include <psapi.h>
#elif defined(Q_OS_MACOS)
#include <mach/mach.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#else
#include <unistd.h>
#endif

namespace wp::machine {

qint64 memoryBytes()
{
    constexpr qint64 kUnknown = qint64(8) << 30;
#if defined(Q_OS_WIN)
    MEMORYSTATUSEX state;
    state.dwLength = sizeof state;
    return GlobalMemoryStatusEx(&state) ? qint64(state.ullTotalPhys) : kUnknown;
#elif defined(Q_OS_MACOS)
    qint64 bytes = 0;
    size_t size = sizeof bytes;
    return sysctlbyname("hw.memsize", &bytes, &size, nullptr, 0) == 0 ? bytes : kUnknown;
#else
    const long pages = sysconf(_SC_PHYS_PAGES), page = sysconf(_SC_PAGE_SIZE);
    return pages > 0 && page > 0 ? qint64(pages) * page : kUnknown;
#endif
}

qint64 usedBytes()
{
#if defined(Q_OS_WIN)
    PROCESS_MEMORY_COUNTERS counters;
    return K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof counters)
        ? qint64(counters.WorkingSetSize)
        : 0;
#elif defined(Q_OS_MACOS)
    mach_task_basic_info info;
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    return task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count)
            == KERN_SUCCESS
        ? qint64(info.resident_size)
        : 0;
#else
    QFile f(QStringLiteral("/proc/self/statm"));
    if (!f.open(QIODevice::ReadOnly))
        return 0;
    return f.readAll().split(' ').value(1).toLongLong() * sysconf(_SC_PAGE_SIZE);
#endif
}

int frameCacheMiB()
{
    const qint64 total = memoryBytes() >> 20;
    return int(std::clamp<qint64>(std::min(total / 4, total * 300 / 8192), 64, 1024));
}

} // namespace wp::machine
