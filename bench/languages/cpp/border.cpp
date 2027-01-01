// All three static libraries in one C++ program: trap, panic, threads, thread churn.
#include "wpk.h"
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <stdexcept>
#include <string>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

extern "C" void rk_blur(uint32_t *, size_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
extern "C" uint32_t rk_panics();

static int tasks()
{
    DIR *d = opendir("/proc/self/task");
    int n = 0;
    while (dirent *e = readdir(d))
        n += e->d_name[0] != '.';
    closedir(d);
    return n;
}
static long rss()
{
    FILE *f = std::fopen("/proc/self/status", "r");
    char line[256];
    long v = 0;
    while (std::fgets(line, sizeof line, f))
        if (!std::strncmp(line, "VmRSS:", 6))
            v = std::atol(line + 6);
    std::fclose(f);
    return v;
}
template <class F> static void inChild(const char *what, F f)
{
    std::fflush(stdout);
    const pid_t p = fork();
    if (p == 0) {
        const auto r = f();
        std::printf("%s: returned %llu, last trap code %d\n", what, (unsigned long long)r, blood_last_trap_code());
        std::fflush(stdout);
        _exit(0);
    }
    int st = 0;
    waitpid(p, &st, 0);
    if (WIFSIGNALED(st))
        std::printf("%s: process killed by signal %d (%s)\n", what, WTERMSIG(st), strsignal(WTERMSIG(st)));
}

int main()
{
    std::vector<uint32_t> a(800 * 3200, 0x80402010u), b = a;
    std::printf("threads at start %d\n", tasks());
    rk_blur(a.data(), a.size(), 800, 3200, 8, 1, 2);
    std::printf("threads after Rust blur (2 threads) %d\n", tasks());
    bk_blur(b.data(), b.size(), 800, 3200, 8, 1, 2);
    std::printf("threads after Blood blur (2 threads) %d, equal bytes %d\n", tasks(), int(a == b));
    sleep(3);
    std::printf("threads 3 s later %d\n", tasks());
    std::printf("Rust panic caught in Rust, returned %u\n", rk_panics());
    try {
        throw std::runtime_error("x");
    } catch (const std::exception &) {
        std::puts("C++ exception still works");
    }
    uint32_t one = 1;
    inChild("Blood index out of range", [&] { return (unsigned long long)bk_trap(&one, 1, 5); });
    inChild("Blood integer overflow", [&] { return (unsigned long long)bk_add(0xffffffffu, 1); });
    inChild("Blood overlapping mutable slices", [&] { return (unsigned long long)bk_diff(&one, 1, &one, 1, &one, 2); });
    // 500 short-lived foreign threads, each allocating inside Blood
    for (int hooks = 0; hooks < 2; ++hooks) {
        const long before = rss();
        for (int i = 0; i < 500; ++i)
            std::thread([&] {
                std::vector<uint32_t> s(256 * 256, 0x80402010u);
                if (hooks)
                    blood_thread_enter();
                bk_blur(s.data(), s.size(), 256, 256, 4, 1, 1);
                if (hooks)
                    blood_thread_leave();
            }).join();
        std::printf("500 foreign threads %s thread hooks: RSS +%ld kB\n", hooks ? "with" : "without", rss() - before);
    }
    // concurrent callers
    std::vector<std::thread> pool;
    std::vector<int> ok(2, 1);
    for (int t = 0; t < 2; ++t)
        pool.emplace_back([&, t] {
            for (int i = 0; i < 200; ++i) {
                std::vector<uint32_t> x(256 * 256, 0x80402010u), y = x;
                bk_blur(x.data(), x.size(), 256, 256, 4, 1, i % 2 ? 2 : 1);
                rk_blur(y.data(), y.size(), 256, 256, 4, 1, 1);
                ok[t] &= x == y;
            }
        });
    for (auto &t : pool)
        t.join();
    std::printf("2 concurrent callers x 200: equal %d %d\n", ok[0], ok[1]);
}
