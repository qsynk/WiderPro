// harness run  <reps> <threads> label=lib.so:prefix ...   timing + byte comparison
// harness mem  <kernel> <threads> <calls> lib.so:prefix   memory of one variant
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <string>
#include <vector>

using Blur = void (*)(uint32_t *, size_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
using Diff = uint64_t (*)(const uint32_t *, size_t, const uint32_t *, size_t, uint32_t *, size_t);
using Fill = void (*)(uint32_t *, size_t, uint32_t, uint32_t, const float *, size_t, const uint32_t *, size_t,
    const uint32_t *, size_t, uint32_t);

static const uint32_t W = 800, H = 3200, SHAPES = 470;
static uint32_t rng_state = 12345;
static uint32_t rnd()
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}
static uint32_t premul()
{
    const uint32_t a = rnd() % 256;
    return (a << 24) | ((rnd() % (a + 1)) << 16) | ((rnd() % (a + 1)) << 8) | (rnd() % (a + 1));
}

struct Data {
    std::vector<uint32_t> img, before, after, start, colour;
    std::vector<float> xy;
    Data()
    {
        img.resize(size_t(W) * H);
        for (auto &p : img)
            p = premul();
        before.assign(65536, 0);
        for (int i = 0; i < 65536; ++i) // flat paint areas with some noise
            before[i] = ((i / 256) / 64 % 2) ? 0xffd0b090u : ((rnd() % 8 == 0) ? premul() : 0);
        after = before;
        for (int t = 0; t < 2000; ++t) { // a soft brush stroke
            const double u = t / 2000.0, cx = 20 + 215 * u, cy = 128 + 90 * std::sin(u * 6.0);
            const int x = int(cx) + int(rnd() % 13) - 6, y = int(cy) + int(rnd() % 13) - 6;
            if (x >= 0 && x < 256 && y >= 0 && y < 256)
                after[size_t(y * 256 + x)] = premul();
        }
        start.push_back(0);
        for (uint32_t s = 0; s < SHAPES; ++s) {
            const float cx = float(rnd() % W), cy = float(rnd() % H), rad = float(12 + rnd() % 90);
            const int n = 26 + int(rnd() % 9);
            for (int i = 0; i < n; ++i) {
                const float a = float(i) / float(n) * 6.2831853f, r = rad * (0.6f + float(rnd() % 1000) / 1250.0f);
                xy.push_back(cx + r * std::cos(a));
                xy.push_back(cy + r * std::sin(a));
            }
            start.push_back(uint32_t(xy.size() / 2));
            colour.push_back(premul());
        }
    }
};

struct Lib {
    std::string label;
    Blur blur;
    Diff diff;
    Fill fill;
};

static Lib load(const std::string &spec)
{
    const auto eq = spec.find('='), colon = spec.rfind(':');
    const std::string label = spec.substr(0, eq), path = spec.substr(eq + 1, colon - eq - 1), p = spec.substr(colon + 1);
    void *h = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        std::printf("%s\n", dlerror());
        std::exit(1);
    }
    return { label, reinterpret_cast<Blur>(dlsym(h, (p + "_blur").c_str())),
        reinterpret_cast<Diff>(dlsym(h, (p + "_diff").c_str())), reinterpret_cast<Fill>(dlsym(h, (p + "_fill").c_str())) };
}

static double now()
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

static long status(const char *key)
{
    FILE *f = std::fopen("/proc/self/status", "r");
    char line[256];
    long v = 0;
    while (std::fgets(line, sizeof line, f))
        if (!std::strncmp(line, key, std::strlen(key)))
            v = std::atol(line + std::strlen(key) + 1);
    std::fclose(f);
    return v;
}

static const int DIFF_BATCH = 20;

static uint64_t call(const Lib &l, int kernel, uint32_t threads, const Data &d, std::vector<uint32_t> &work)
{
    const size_t n = size_t(W) * H;
    uint64_t words = 0;
    if (kernel == 0)
        l.blur(work.data(), n, W, H, 8, 3, threads);
    else if (kernel == 1)
        for (int i = 0; i < DIFF_BATCH; ++i)
            words = l.diff(d.before.data(), 65536, d.after.data(), 65536, work.data(), 131072);
    else
        l.fill(work.data(), n, W, H, d.xy.data(), d.xy.size(), d.start.data(), d.start.size(), d.colour.data(),
            d.colour.size(), threads);
    return words;
}

int main(int argc, char **argv)
{
    const Data d;
    const char *names[3] = { "blur", "diff", "fill" };
    const size_t n = size_t(W) * H;
    if (std::string(argv[1]) == "mem") {
        const std::string k = argv[2];
        const int kernel = k == "blur" ? 0 : k == "diff" ? 1 : 2;
        const uint32_t threads = uint32_t(std::atoi(argv[3]));
        const int calls = std::atoi(argv[4]);
        const Lib l = load(argv[5]);
        std::vector<uint32_t> work = d.img;
        const long rss0 = status("VmRSS");
        FILE *f = std::fopen("/proc/self/clear_refs", "w"); // resets VmHWM
        std::fputs("5", f);
        std::fclose(f);
        call(l, kernel, threads, d, work);
        const long hwm = status("VmHWM"), rss1 = status("VmRSS");
        for (int i = 1; i < calls; ++i)
            call(l, kernel, threads, d, work);
        std::printf("%-14s %s t%u: peak during call +%ld kB, kept after 1 call +%ld kB, after %d calls +%ld kB\n",
            l.label.c_str(), k.c_str(), threads, hwm - rss0, rss1 - rss0, calls, status("VmRSS") - rss0);
        return 0;
    }
    const int reps = std::atoi(argv[2]);
    const uint32_t threads = uint32_t(std::atoi(argv[3]));
    std::vector<Lib> libs;
    for (int i = 4; i < argc; ++i)
        libs.push_back(load(argv[i]));
    int bad = 0;
    for (int kernel = 0; kernel < 3; ++kernel) {
        if (kernel == 1 && threads > 1)
            continue;
        std::vector<std::vector<double>> t(libs.size());
        std::vector<uint32_t> ref;
        uint64_t refWords = 0;
        for (int r = -2; r < reps; ++r) { // two warm-up rounds
            for (size_t v0 = 0; v0 < libs.size(); ++v0) {
                const size_t v = (v0 + size_t(r + 2)) % libs.size(); // interleaved, rotating order
                std::vector<uint32_t> work = kernel == 0 ? d.img
                    : std::vector<uint32_t>(kernel == 1 ? 131072 : n, kernel == 1 ? 0u : 0xff404040u);
                const double t0 = now();
                const uint64_t words = call(libs[v], kernel, threads, d, work);
                const double ms = (now() - t0) / (kernel == 1 ? DIFF_BATCH : 1);
                if (r >= 0)
                    t[v].push_back(ms);
                if (ref.empty()) {
                    ref = work;
                    refWords = words;
                } else if (ref != work || words != refWords) {
                    ++bad;
                }
            }
        }
        for (size_t v = 0; v < libs.size(); ++v) {
            std::sort(t[v].begin(), t[v].end());
            const size_t c = t[v].size();
            std::printf("%s t%u %-14s median %9.4f ms  p95 %9.4f ms  min %9.4f ms\n", names[kernel], threads, libs[v].label.c_str(),
                (t[v][(c - 1) / 2] + t[v][c / 2]) / 2, t[v][size_t(std::ceil(0.95 * double(c))) - 1], t[v][0]);
        }
        if (kernel == 1)
            std::printf("diff packed words: %llu of 65536\n", (unsigned long long)refWords);
        uint64_t hash = 1469598103934665603ull;
        for (uint32_t v : ref)
            hash = (hash ^ v) * 1099511628211ull;
        std::printf("%s output hash %016llx, mismatches so far: %d\n", names[kernel], (unsigned long long)hash, bad);
    }
    return bad != 0;
}
