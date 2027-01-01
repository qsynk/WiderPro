// Qt thread pool calling Blood on QImage pixels, Rust and Qt in the same process.
#include "wpk.h"
#include <QCoreApplication>
#include <QImage>
#include <QThreadPool>
#include <atomic>
#include <cstdio>
extern "C" void rk_blur(uint32_t *, size_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    std::atomic<int> same { 0 };
    for (int i = 0; i < 64; ++i)
        QThreadPool::globalInstance()->start([&, i] {
            QImage a(400, 400, QImage::Format_ARGB32_Premultiplied);
            a.fill(qRgba(40, 20, 10, 80));
            a.setPixel(200, 200, 0xffffffffu);
            QImage b = a.copy();
            bk_blur(reinterpret_cast<uint32_t *>(a.bits()), size_t(160000), 400, 400, 6, 3, i % 8 ? 1 : 2);
            rk_blur(reinterpret_cast<uint32_t *>(b.bits()), size_t(160000), 400, 400, 6, 3, 1);
            same += a == b;
        });
    QThreadPool::globalInstance()->waitForDone();
    std::printf("Qt %s: %d of 64 pictures equal\n", qVersion(), same.load());
}
