#include "panels/colour/PrintPreview.h"

#include "app/CommandRegistry.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "render/Renderer.h"
#include "tools/inkpaint/FillOps.h"

#include <QFutureWatcher>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <array>

namespace wp::print {
// A conservative paper white, black point and maximum channel separation.
// Minimise squared RGB error by finding the best interval of that width.
QRgb nearest(QRgb rgb)
{
    constexpr int black = 16, white = 245, span = 184;
    const std::array channels { qRed(rgb), qGreen(rgb), qBlue(rgb) };
    auto [lo, hi] = std::minmax_element(channels.begin(), channels.end());
    if (*lo >= black && *hi <= white && *hi - *lo <= span)
        return rgb;
    int a = black, b = white - span;
    while (a < b) {
        const int m = (a + b) / 2;
        int change = 0;
        for (int c : channels) {
            const int d = c - std::clamp(c, m, m + span);
            const int next = c - std::clamp(c, m + 1, m + 1 + span);
            change += next * next - d * d;
        }
        if (change < 0)
            a = m + 1;
        else
            b = m;
    }
    auto clamp = [a](int c) { return std::clamp(c, a, a + span); };
    return qRgba(clamp(qRed(rgb)), clamp(qGreen(rgb)), clamp(qBlue(rgb)), qAlpha(rgb));
}
namespace {
    class Proof final : public QLabel {
        QTimer delay;
        QFutureWatcher<QImage> worker;
        bool stale = false;
        CanvasView *canvas;
        Document *doc;
        void refresh()
        {
            stale = true;
            clear();
            delay.start(90);
        }
        void start()
        {
            if (worker.isRunning() || !isVisible())
                return;
            stale = false;
            const auto scene = fillops::snapshotScene(doc->scene());
            const auto transform = canvas->stageToView();
            const int frame = doc->currentFrame();
            const auto size = canvas->size();
            worker.setFuture(QtConcurrent::run([scene, transform, frame, size] {
                QImage img(size, QImage::Format_ARGB32_Premultiplied);
                if (img.isNull() || !scene)
                    return QImage();
                img.fill(Qt::transparent);
                {
                    QPainter p(&img);
                    p.setRenderHint(QPainter::Antialiasing);
                    p.setTransform(transform);
                    Renderer::drawStage(p, *scene, frame, { });
                }
                for (int y = 0; y < img.height(); ++y) {
                    auto *row = reinterpret_cast<QRgb *>(img.scanLine(y));
                    for (int x = 0; x < img.width(); ++x)
                        if (qAlpha(row[x]))
                            row[x] = qPremultiply(nearest(qUnpremultiply(row[x])));
                }
                return img;
            }));
        }

    public:
        explicit Proof(const AppContext &c)
            : QLabel(c.canvas)
            , canvas(c.canvas)
            , doc(c.doc)
        {
            setObjectName("printEstimate");
            setAttribute(Qt::WA_TransparentForMouseEvents);
            delay.setSingleShot(true);
            connect(&delay, &QTimer::timeout, this, &Proof::start);
            connect(&worker, &QFutureWatcher<QImage>::finished, this, [this] {
                if (stale) {
                    refresh();
                    return;
                }
                setGeometry(canvas->rect());
                setPixmap(QPixmap::fromImage(worker.result()));
            });
            connect(doc, &Document::sceneChanged, this, &Proof::refresh);
            connect(doc, &Document::currentFrameChanged, this, &Proof::refresh);
            connect(canvas, &CanvasView::viewChanged, this, &Proof::refresh);
            show();
            refresh();
        }
    };
    QLabel *proof(const AppContext &c)
    {
        return c.canvas ? c.canvas->findChild<QLabel *>("printEstimate") : nullptr;
    }
}
WP_REGISTER_COMMAND({ "view.printEstimate",
    QT_TRANSLATE_NOOP("wp::Commands", "Print Preview (Estimate)"), "View", 535, { },
    [](const AppContext &c) {
        if (auto *old = proof(c)) {
            old->setObjectName({ });
            old->hide();
            old->deleteLater();
        } else if (c.canvas && c.doc)
            new Proof(c);
    },
    [](const AppContext &c) { return c.canvas && c.doc; },
    [](const AppContext &c) { return proof(c) != nullptr; } })
}
