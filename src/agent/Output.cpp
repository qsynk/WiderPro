#include "agent/Output.h"

#include "agent/FileOps.h"
#include "agent/Ids.h"
#include "agent/Objects.h"
#include "app/Preferences.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "io/export/PageExport.h"
#include "io/import/ImageImport.h"
#include "agent/SoundOps.h"
#include "app/sound/SoundFiles.h"
#include "io/export/BackgroundExport.h"
#include "render/Renderer.h"
#include "tools/inkpaint/FillOps.h"

#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QFuture>
#include <QJsonArray>
#include <QPainter>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThread>
#include <QtConcurrent>

#include <algorithm>
#include <atomic>
#include <cmath>

namespace wp::agent {

QJsonObject textResult(const QString &text, bool error)
{
    return { { "content", QJsonArray { QJsonObject { { "type", "text" }, { "text", text } } } },
        { "isError", error } };
}

namespace {

    constexpr const char *kFolderKey = "mcp/folder";

    // Runs `work` on another thread.
    class Background : public Job {
    public:
        using Work = std::function<QJsonObject(const std::atomic<bool> &stop)>;
        // `said` tells how far it is, when it can.
        explicit Background(Work work, std::function<QString()> said = {})
            : m_stop(std::make_shared<std::atomic<bool>>(false))
            , m_said(std::move(said))
            , m_future(QtConcurrent::run([work = std::move(work), stop = m_stop]() { return work(*stop); }))
        {
        }
        ~Background() override
        {
            *m_stop = true;
            m_future.waitForFinished();
        }
        bool step(int ms) override
        {
            if (ms < 0)
                m_future.waitForFinished();
            return m_future.isFinished();
        }
        QJsonObject result() override { return m_future.result(); }
        void cancel(const QString &) override { *m_stop = true; }
        QString progress() const override { return m_said ? m_said() : QString(); }

    private:
        std::shared_ptr<std::atomic<bool>> m_stop;
        std::function<QString()> m_said;
        QFuture<QJsonObject> m_future;
    };

    struct View { // What part of the page, and how
        QRectF part { 0, 0, 1, 1 }; // Of the page, 0..1
        double scale = 1; // Picture pixels in one page pixel
        bool clear = false; // No background
        Uid only = 0; // Just this layer
        int grid = 0;
        int node = 0; // Just this node of the shot's graph
    };

    Renderer::Options optionsFor(const Scene &scene, const View &view)
    {
        Renderer::Options o;
        o.drawBackground = false;
        o.output = true;
        if (view.only) {
            // The layer as it is, also when it is hidden or a draft; of a
            // group everything in it.
            o.ignoreVisibility = true;
            o.output = false;
            QSet<Uid> wanted;
            const std::function<void(const Layer &)> add = [&](const Layer &l) {
                wanted << l.uid;
                for (const auto &child : l.children)
                    add(*child);
            };
            if (const Layer *l = scene.findLayer(view.only))
                add(*l);
            o.filter = [wanted](const Layer &l) { return wanted.contains(l.uid); };
        }
        return o;
    }

    QImage picture(const Scene &scene, int frame, const View &view)
    {
        const QSizeF page(scene.width, scene.height);
        const bool whole = view.part == QRectF(0, 0, 1, 1);
        if (whole && !view.only && !view.node)
            return Renderer::renderFrame(scene, frame, view.scale, view.clear);
        const QSize size(std::max(1, qRound(page.width() * view.part.width() * view.scale)),
            std::max(1, qRound(page.height() * view.part.height() * view.scale)));
        QImage out(size, QImage::Format_ARGB32_Premultiplied);
        if (out.isNull())
            return out;
        out.fill(view.clear ? QColor(Qt::transparent) : scene.backgroundColor);
        QPainter p(&out);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        p.setTransform(scene.cameraToOutput(frame, view.scale)
            * QTransform::fromTranslate(-view.part.x() * page.width() * view.scale,
                -view.part.y() * page.height() * view.scale));
        Renderer::Options options = optionsFor(scene, view);
        options.viewNode = view.node;
        Renderer::drawLayer(p, scene, *scene.root, frame, options);
        return out;
    }

    void drawGrid(QImage &img, const View &view)
    {
        QPainter p(&img);
        p.setPen(QPen(QColor(128, 128, 128, 180), 1, Qt::DashLine));
        for (int k = 1; k < view.grid; ++k) {
            const double x = (double(k) / view.grid - view.part.x()) * img.width() / view.part.width();
            const double y = (double(k) / view.grid - view.part.y()) * img.height() / view.part.height();
            p.drawLine(QLineF(x, 0, x, img.height()));
            p.drawLine(QLineF(0, y, img.width(), y));
        }
    }

    // PNG, or JPEG when a painted picture would get large.
    QJsonObject imageContent(const QImage &img)
    {
        const auto encode = [&img](const char *format, int quality) {
            QByteArray data;
            QBuffer buffer(&data);
            buffer.open(QIODevice::WriteOnly);
            return img.save(&buffer, format, quality) ? data : QByteArray();
        };
        // The lightest compression: a picture to look at is sent once, and
        // packing it harder takes longer than drawing it.
        QByteArray data = encode("PNG", 85);
        const char *mime = "image/png";
        if (data.size() > 300000 && !img.hasAlphaChannel())
            if (const QByteArray jpeg = encode("JPG", 90); !jpeg.isEmpty() && jpeg.size() < data.size()) {
                data = jpeg;
                mime = "image/jpeg";
            }
        if (data.isEmpty())
            return {};
        return { { "type", "image" }, { "mimeType", mime }, { "data", QString::fromLatin1(data.toBase64()) } };
    }

    // Frames the places where `now` differs from `before`, and names them on the
    // 0..1000 page. Cells of 16 pixels that touch are one place.
    QStringList markChanges(QImage &now, const QImage &before, const QRectF &part)
    {
        constexpr int cell = 16;
        const int columns = (now.width() + cell - 1) / cell, rows = (now.height() + cell - 1) / cell;
        std::vector<char> changed(size_t(columns) * rows, 0);
        const QImage a = now.convertToFormat(QImage::Format_ARGB32), b = before.convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < a.height(); ++y) {
            const QRgb *one = reinterpret_cast<const QRgb *>(a.constScanLine(y));
            const QRgb *two = reinterpret_cast<const QRgb *>(b.constScanLine(y));
            for (int x = 0; x < a.width(); ++x)
                if (one[x] != two[x])
                    changed[size_t(y / cell) * columns + x / cell] = 1;
        }
        QVector<QRect> places;
        for (int y = 0; y < rows; ++y)
            for (int x = 0; x < columns; ++x) {
                if (!changed[size_t(y) * columns + x])
                    continue;
                QRect place(x, y, 1, 1);
                std::vector<QPoint> open { QPoint(x, y) };
                changed[size_t(y) * columns + x] = 0;
                while (!open.empty()) {
                    const QPoint p = open.back();
                    open.pop_back();
                    place |= QRect(p, QSize(1, 1));
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx) {
                            const int nx = p.x() + dx, ny = p.y() + dy;
                            if (nx >= 0 && ny >= 0 && nx < columns && ny < rows && changed[size_t(ny) * columns + nx]) {
                                changed[size_t(ny) * columns + nx] = 0;
                                open.emplace_back(nx, ny);
                            }
                        }
                }
                places << QRect(place.x() * cell, place.y() * cell, place.width() * cell, place.height() * cell)
                              .intersected(now.rect());
            }
        QStringList out;
        QPainter p(&now);
        p.setPen(QPen(QColor(255, 0, 200), 2));
        for (const QRect &r : std::as_const(places)) {
            p.drawRect(r.adjusted(0, 0, -1, -1));
            if (out.size() < 6)
                out << QStringLiteral("%1 %2 %3 %4")
                           .arg(std::lround(1000 * (part.x() + part.width() * r.x() / now.width())))
                           .arg(std::lround(1000 * (part.y() + part.height() * r.y() / now.height())))
                           .arg(std::lround(1000 * part.width() * r.width() / now.width()))
                           .arg(std::lround(1000 * part.height() * r.height() / now.height()));
        }
        if (places.size() > out.size())
            out << QStringLiteral("and %1 more").arg(places.size() - out.size());
        return out;
    }

    // "x y w h" on the 0..1000 page, or in page pixels with "px" at the end.
    bool readRegion(const QString &text, const Scene &scene, QRectF *part)
    {
        QStringList w = text.simplified().split(QLatin1Char(' '));
        const bool pixels = w.size() == 5 && w.last() == QLatin1String("px");
        if (pixels)
            w.removeLast();
        double v[4];
        if (w.size() != 4)
            return false;
        for (int i = 0; i < 4; ++i) {
            bool ok = false;
            v[i] = w[i].toDouble(&ok);
            if (!ok || !std::isfinite(v[i]))
                return false;
        }
        const double sx = pixels ? scene.width : 1000, sy = pixels ? scene.height : 1000;
        *part = QRectF(v[0] / sx, v[1] / sy, v[2] / sx, v[3] / sy);
        return part->width() > 0 && part->height() > 0 && part->x() >= 0 && part->y() >= 0
            && part->right() <= 1 + 1e-9 && part->bottom() <= 1 + 1e-9;
    }

    // ---- Files ----

    QString cleanName(QString name)
    {
        static const QRegularExpression unwanted(QStringLiteral("[^\\w .()-]"),
            QRegularExpression::UseUnicodePropertiesOption);
        name.replace(unwanted, QStringLiteral("_"));
        while (name.startsWith(QLatin1Char('.')) || name.startsWith(QLatin1Char(' ')))
            name.remove(0, 1);
        return name.left(100).trimmed();
    }

} // namespace

namespace {
    bool s_freePaths = false;
}

void setFreePaths(bool on) { s_freePaths = on; }

QString userPath(QString text)
{
    text = text.trimmed();
    if (text.size() > 1 && (text.startsWith(QLatin1Char('"')) || text.startsWith(QLatin1Char('\'')))
        && text.endsWith(text.front()))
        text = text.mid(1, text.size() - 2);
    if (text.startsWith(QLatin1String("~/")))
        text = QDir::homePath() + text.mid(1);
    return QDir::fromNativeSeparators(text);
}

bool isFullPath(const QString &path)
{
    // Also as Windows writes it, so that a wrong one is not taken for a name.
    return QDir::isAbsolutePath(path) || (path.size() > 2 && path[1] == QLatin1Char(':') && path[0].isLetter());
}

QString freshPath(const QString &name, const QString &suffix)
{
    QString folder = filesFolder();
    const bool full = isFullPath(name);
    if (folder.isEmpty() || (full && !s_freePaths))
        return {};
    if (full)
        folder = QFileInfo(name).absolutePath();
    if (!QDir().mkpath(folder))
        return {};
    QString base = cleanName(full ? QFileInfo(name).fileName() : name);
    if (base.endsWith(suffix, Qt::CaseInsensitive))
        base.chop(suffix.size());
    if (base.isEmpty())
        return {};
    const QDir dir(folder);
    QString path = dir.filePath(base + suffix);
    for (int i = 2; QFileInfo::exists(path); ++i)
        path = dir.filePath(QStringLiteral("%1-%2%3").arg(base).arg(i).arg(suffix));
    return path;
}

QString insideFolder(const QString &name)
{
    const QString folder = QDir(filesFolder()).canonicalPath();
    if (filesFolder().isEmpty() || folder.isEmpty() || QDir::isAbsolutePath(name))
        return {};
    // Neither a link nor ".." may lead out of the folder.
    const QString path = QFileInfo(QDir(folder).filePath(name)).canonicalFilePath();
    return path.startsWith(folder + QLatin1Char('/')) && QFileInfo(path).isFile() ? path : QString();
}

namespace {

    // A file that is in the folder already.
    QString knownPath(const QString &name)
    {
        const QString folder = filesFolder();
        const QString clean = cleanName(name);
        if (folder.isEmpty() || clean.isEmpty())
            return {};
        const QFileInfo file(QDir(folder).filePath(clean));
        // A link could lead out of the folder.
        return file.isFile() && !file.isSymLink() ? file.filePath() : QString();
    }

    QString megabytes(qint64 bytes)
    {
        return bytes < 1000000 ? QStringLiteral("%1 KB").arg((bytes + 999) / 1000)
                               : QStringLiteral("%1 MB").arg(bytes / 1e6, 0, 'f', 1);
    }

    std::optional<io::ExportFormat> movingFormat(const QString &suffix)
    {
        using F = io::ExportFormat;
        static const QHash<QString, F> all { { "mp4", F::VideoMp4 }, { "mov", F::VideoMov }, { "webm", F::VideoWebm },
            { "gif", F::Gif }, { "apng", F::Apng }, { "webp", F::AnimatedWebp } };
        const auto it = all.constFind(suffix);
        return it == all.cend() ? std::nullopt : std::optional<F>(*it);
    }

    // render NAME.mp4|mov|webm|gif|apng|webp|wav [A-B] [xN]: with the sound, where there is one.
    std::unique_ptr<Job> film(const Scene &scene, QStringList words, std::optional<io::ExportFormat> format,
        const QString &revision, QString *error)
    {
        const auto wrong = [error](const QString &why) {
            *error = why;
            return nullptr;
        };
        const QString name = words.takeFirst(), suffix = QFileInfo(name).suffix().toLower();
        int from = 1, to = scene.frameCount;
        double scale = 1;
        for (const QString &w : std::as_const(words)) {
            static const QRegularExpression range(QStringLiteral("^(\\d+)-(\\d+)$")), times(QStringLiteral("^x(\\d*\\.?\\d+)$"));
            if (const auto m = range.match(w); m.hasMatch()) {
                from = m.captured(1).toInt();
                to = m.captured(2).toInt();
            } else if (const auto m = times.match(w); m.hasMatch() && format) {
                scale = m.captured(1).toDouble();
            } else {
                return wrong(QStringLiteral("render NAME.%1 [A-B] [x0.5], not \"%2\"").arg(suffix, w.left(30)));
            }
        }
        if (from < 1 || to < from || to > scene.frameCount)
            return wrong(QStringLiteral("frames 1-%1").arg(scene.frameCount));
        if (!(scale >= 0.05) || scene.width * scale > 8192 || scene.height * scale > 8192)
            return wrong(QStringLiteral("films have 8192 on a side at most"));
        const QString path = freshPath(name, QLatin1Char('.') + suffix);
        if (path.isEmpty())
            return wrong(QStringLiteral("the folder %1 cannot be written").arg(filesFolder()));
        if (!format) {
            if (scene.sound.isEmpty())
                return wrong(QStringLiteral("there is no sound"));
            const qint64 first = soundSample(from - 1, scene.fps), count = soundSample(to, scene.fps) - first;
            return std::make_unique<Background>([=, tracks = scene.sound](const std::atomic<bool> &stop) {
                const QString why = writeSound(path, tracks, first, count, [&stop] { return stop.load(); });
                if (!why.isEmpty())
                    return textResult(why, true);
                return textResult(QStringLiteral("rendered %1 F%2-%3 %4 %5").arg(path).arg(from).arg(to).arg(megabytes(QFileInfo(path).size()), revision));
            });
        }
        io::ExportSettings s;
        s.format = *format;
        s.path = path;
        s.from = from - 1;
        s.to = to - 1;
        s.scale = scale;
        std::shared_ptr<Scene> copy = scene.snapshot();
        const auto done = std::make_shared<std::atomic<int>>(0);
        const int total = to - from + 1;
        return std::make_unique<Background>(
            [=](const std::atomic<bool> &stop) {
                fillops::detachScenePaths(*copy);
                const io::ExportOutcome r = io::runChunkedExport(
                    *copy, s, 8, stop, [done](int n, int) { *done = n; }, false);
                io::clearExportResumeData(s);
                if (!r.ok)
                    return textResult(r.cancelled ? QStringLiteral("stopped") : r.error, true);
                const QSize size = io::exportSize(*copy, s.scale, io::exportFormatIsVideo(s.format));
                return textResult(QStringLiteral("rendered %1 %2 frames %3x%4 %5 %6")
                                      .arg(path)
                                      .arg(total)
                                      .arg(size.width())
                                      .arg(size.height())
                                      .arg(megabytes(QFileInfo(path).size()), revision));
            },
            [done, total] { return QStringLiteral("%1 of %2").arg(done->load()).arg(total); });
    }

} // namespace

// ---- wp_see ---------------------------------------------------------------------------

namespace {

    // The edited part of a webtoon with its neighbours, as a reader sees them.
    std::unique_ptr<Job> seeStrip(Document &doc, int size, const QString &revision)
    {
        const int here = doc.currentPage(), count = int(doc.pages().size());
        const int from = std::max(0, here - 1), to = std::min(count - 1, here + 1);
        QVector<int> which;
        for (int i = from; i <= to; ++i)
            which << i;
        const auto parts = io::snapshotPages(doc.scene(), which);
        int width = 1, height = 0;
        for (const auto &s : parts) {
            width = std::max(width, s->width);
            height += s->height;
        }
        const double scale = std::min(1.0, double(size) / std::max(width, height));
        const QString text = QStringLiteral("strip pg %1..%2 of %3, current %4 %5")
                                 .arg(from + 1)
                                 .arg(to + 1)
                                 .arg(count)
                                 .arg(here + 1)
                                 .arg(revision);
        return std::make_unique<Background>([=](const std::atomic<bool> &) {
            const io::StripPicture strip(parts, scale);
            const QJsonObject image = imageContent(strip.band(0, strip.height()));
            if (image.isEmpty())
                return textResult(QStringLiteral("the picture could not be written"), true);
            return QJsonObject { { "content",
                QJsonArray { QJsonObject { { "type", "text" }, { "text", text } }, image } } };
        });
    }

} // namespace

std::unique_ptr<Job> inBackground(std::function<QJsonObject(const std::atomic<bool> &stop)> work)
{
    return std::make_unique<Background>(std::move(work));
}

std::unique_ptr<Job> see(Document &doc, const QJsonObject &args, const QString &revision,
    const std::shared_ptr<Looked> &looked, QString *error)
{
    const Scene &scene = doc.scene();
    const int first = args.value("frame").toInt(doc.currentFrame() + 1);
    const int size = args.value("size").toInt(512), count = args.value("count").toInt(1),
              step = args.value("step").toInt(1);
    const auto wrong = [&](const QString &text) {
        *error = text;
        return nullptr;
    };
    if (count < 1 || count > 16)
        return wrong(QStringLiteral("count 1..16"));
    if (size < 64 || size > 2048)
        return wrong(QStringLiteral("size 64..2048 (long edge). For the full size: wp_do render NAME.png"));
    if (args.value("strip").toBool())
        return seeStrip(doc, size, revision);
    if (first < 1 || step < 1 || first + qint64(count - 1) * step > scene.frameCount)
        return wrong(QStringLiteral("frames %1..%2, the scene has 1..%3")
                .arg(first)
                .arg(first + qint64(count - 1) * step)
                .arg(scene.frameCount));
    View view;
    const QString region = args.value("region").toString();
    if (!region.isEmpty() && !readRegion(region, scene, &view.part))
        return wrong(QStringLiteral("region \"x y w h\" inside 0..1000, or \"x y w h px\" inside %1x%2")
                .arg(scene.width)
                .arg(scene.height));
    view.grid = args.value("grid").toInt();
    if (view.grid < 0 || view.grid > 100)
        return wrong(QStringLiteral("grid 0..100 divisions"));
    if (const QString layer = args.value("layer").toString(); !layer.isEmpty()) {
        view.only = ids::find(doc, layer);
        if (!doc.layer(view.only))
            return wrong(QStringLiteral("no layer \"%1\". wp_get layers lists them").arg(layer.left(20)));
        view.clear = true;
    }
    if (const QString node = args.value("node").toString(); !node.isEmpty()) {
        const Node *n = scene.nodes.node(node.mid(1).toInt());
        if (!node.startsWith(QLatin1Char('n')) || !n || view.only)
            return wrong(QStringLiteral("node \"nID\" (not with layer). wp_get nodes lists them"));
        view.node = n->id;
        view.clear = n->kind != NodeKind::Output || !n->name.isEmpty();
    }
    const QSizeF part(scene.width * view.part.width(), scene.height * view.part.height());
    view.scale = size / std::max(part.width(), part.height());
    if (view.scale > 64)
        return wrong(QStringLiteral("the region is too small for this size"));

    // Another picture beside, over or subtracted: "NAME.png side", "NAME.png over 40", "NAME.png diff".
    QString reference, how;
    int strength = 50;
    const bool since = args.value("ref").toString() == QLatin1String("last");
    if (since && count != 1)
        return wrong(QStringLiteral("ref last takes one frame"));
    if (const QString ref = args.value("ref").toString().simplified(); !ref.isEmpty() && !since) {
        QStringList w = ref.split(QLatin1Char(' '));
        bool ok = false;
        if (w.size() > 2 && w[w.size() - 2] == QLatin1String("over") && w.last().toInt(&ok) > 0 && ok) {
            strength = std::min(100, w.takeLast().toInt());
            how = w.takeLast();
        } else if (w.size() > 1 && QStringList { "side", "over", "diff" }.contains(w.last())) {
            how = w.takeLast();
        } else {
            how = QStringLiteral("side");
        }
        reference = knownPath(w.join(QLatin1Char(' ')));
        if (reference.isEmpty())
            return wrong(QStringLiteral("no picture \"%1\" in the MCP folder %2")
                    .arg(w.join(QLatin1Char(' ')).left(60), filesFolder()));
    }

    // Copies share the artwork, so this takes no time and other threads may read it.
    std::vector<std::shared_ptr<Scene>> frames;
    for (int i = 0; i < count; ++i)
        frames.push_back(scene.snapshotForFrame(first - 1 + i * step));
    QString text = count == 1 ? QStringLiteral("F%1 %2").arg(first).arg(revision)
                              : QStringLiteral("F%1..%2 step %3 %4").arg(first).arg(first + (count - 1) * step).arg(step).arg(revision);
    if (!region.isEmpty())
        text += QStringLiteral(" region ") + region;
    return std::make_unique<Background>([=](const std::atomic<bool> &stop) {
        QImage strip;
        // More than four frames go into rows, so that they stay readable.
        const int columns = count <= 4 ? count : int(std::ceil(std::sqrt(count)));
        for (int i = 0; i < count; ++i) {
            if (stop)
                return textResult(QStringLiteral("stopped"), true);
            fillops::detachScenePaths(*frames[size_t(i)]);
            QImage frame = picture(*frames[size_t(i)], first - 1 + i * step, view);
            if (frame.isNull())
                return textResult(QStringLiteral("not enough memory for this picture"), true);
            if (view.grid)
                drawGrid(frame, view);
            if (count == 1) {
                strip = frame;
                break;
            }
            if (strip.isNull()) {
                strip = QImage(frame.width() * columns, frame.height() * ((count + columns - 1) / columns),
                    view.clear ? QImage::Format_ARGB32_Premultiplied : QImage::Format_RGB32);
                strip.fill(view.clear ? Qt::transparent : Qt::white);
            }
            QPainter(&strip).drawImage(i % columns * frame.width(), i / columns * frame.height(), frame);
        }
        if (!view.clear && strip.hasAlphaChannel())
            strip = strip.convertToFormat(QImage::Format_RGB32);
        QString note = text;
        if (count == 1 && looked) {
            const QString seen = QStringLiteral("%1 %2x%3 %4 %5").arg(region).arg(strip.width()).arg(strip.height())
                                     .arg(view.only).arg(view.node);
            const QImage plain = strip;
            if (since) {
                if (looked->view != seen)
                    note += QStringLiteral(" (no earlier look at this part and size to compare with)");
                else if (const QStringList places = markChanges(strip, looked->picture, view.part); places.isEmpty())
                    note += QStringLiteral(" unchanged");
                else
                    note += QStringLiteral(" changed: ") + places.join(QStringLiteral("; "));
            }
            *looked = { seen, plain };
        }
        if (!reference.isEmpty() && count == 1) {
            // Never stretched: the whole picture fits into the page.
            const QImage other = io::loadImageFile(reference, strip.size());
            if (other.isNull())
                return textResult(QStringLiteral("the reference picture cannot be read"), true);
            const QImage fitted = other.scaled(strip.size(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
            const QPoint at((strip.width() - fitted.width()) / 2, (strip.height() - fitted.height()) / 2);
            if (how == QLatin1String("side")) {
                QImage both(strip.width() + fitted.width() + 8, strip.height(), QImage::Format_RGB32);
                both.fill(QColor(128, 128, 128));
                QPainter p(&both);
                p.drawImage(0, 0, strip);
                p.drawImage(strip.width() + 8, at.y(), fitted);
                p.end();
                strip = both;
            } else {
                QPainter p(&strip);
                if (how == QLatin1String("diff"))
                    p.setCompositionMode(QPainter::CompositionMode_Difference);
                else
                    p.setOpacity(strength / 100.0);
                p.drawImage(at, fitted);
            }
            note += QStringLiteral(" ref %1 %2x%3 %4").arg(QFileInfo(reference).fileName()).arg(other.width()).arg(other.height()).arg(how);
        }
        const QJsonObject image = imageContent(strip);
        if (image.isEmpty())
            return textResult(QStringLiteral("the picture could not be written"), true);
        return QJsonObject { { "content",
            QJsonArray { QJsonObject { { "type", "text" }, { "text", note } }, image } } };
    });
}

// ---- Files ------------------------------------------------------------------------------

QString filesFolder()
{
    auto *prefs = Preferences::instance();
    if (!prefs->value(QStringLiteral("mcp/files"), true).toBool())
        return {};
    const QString chosen = prefs->value(QLatin1String(kFolderKey)).toString();
    if (!chosen.isEmpty())
        return chosen;
    QString base = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (base.isEmpty())
        base = QDir::homePath();
    return QDir(base).filePath(QStringLiteral("WiderPro MCP"));
}

void setFilesFolder(const QString &path)
{
    Preferences::instance()->setValue(QLatin1String(kFolderKey), path);
}

bool isFileOperation(const QString &verb)
{
    return verb == QLatin1String("render") || verb == QLatin1String("save") || verb == QLatin1String("ref")
        || verb == QLatin1String("files") || verb == QLatin1String("import") || isSoundJob(verb);
}

std::unique_ptr<Job> files(const AppContext &ctx, const QString &line, const QString &revision, QString *error)
{
    Document &doc = *ctx.doc;
    const Scene &scene = doc.scene();
    QStringList words = line.simplified().split(QLatin1Char(' '));
    const QString op = words.takeFirst();
    const auto wrong = [&](const QString &text) {
        *error = text;
        return nullptr;
    };
    if (filesFolder().isEmpty())
        return wrong(QStringLiteral("the user has switched files off: Window > MCP Settings > Files"));
    if (op == QLatin1String("files")) {
        QStringList out { filesFolder() };
        for (const QFileInfo &f : QDir(filesFolder()).entryInfoList(QDir::Files | QDir::NoSymLinks, QDir::Time))
            if (out.size() < 40)
                out << QStringLiteral("%1 %2").arg(f.fileName(), megabytes(f.size()));
        return std::make_unique<Background>([text = out.join(QLatin1Char('\n'))](const std::atomic<bool> &) { return textResult(text); });
    }
    if (words.isEmpty())
        return wrong(QStringLiteral("%1 NAME ...: wp_help files").arg(op));
    if (op == QLatin1String("render")) {
        // A full path may have spaces: it ends with its suffix.
        static const QRegularExpression form(QStringLiteral("^render\\s+[\"']?(.+?\\.[A-Za-z0-9]{2,5})[\"']?(\\s+.*|)$"));
        if (const auto m = form.match(line.trimmed()); m.hasMatch() && isFullPath(userPath(m.captured(1)))) {
            if (!s_freePaths)
                return wrong(QStringLiteral("this connection may only write into the MCP folder"));
            words = { userPath(m.captured(1)) };
            words += m.captured(2).split(QLatin1Char(' '), Qt::SkipEmptyParts);
        }
    }
    if (op == QLatin1String("import"))
        return importFile(ctx, line, error);
    if (op == QLatin1String("render")
        && isExportSuffix(QFileInfo(words.first()).suffix().toLower(), words))
        return exportFile(ctx, words, revision, error);

    if (isSoundJob(op)) {
        // The name may have spaces; what follows it has the form key=value.
        QStringList name;
        for (const QString &w : std::as_const(words)) {
            if (w.contains(QLatin1Char('=')))
                break;
            name << w;
        }
        return soundJob(ctx, line, op == QLatin1String("snd+") ? knownPath(name.join(QLatin1Char(' '))) : QString(), error);
    }

    if (op == QLatin1String("save")) {
        const QString path = freshPath(words.join(QLatin1Char(' ')), QStringLiteral(".wpro"));
        if (path.isEmpty())
            return wrong(QStringLiteral("save NAME: the folder %1 cannot be written").arg(filesFolder()));
        std::shared_ptr<Scene> copy = scene.snapshot();
        return std::make_unique<Background>([=](const std::atomic<bool> &) {
            fillops::detachScenePaths(*copy);
            QString why;
            if (!io::saveScene(*copy, path, &why))
                return textResult(QStringLiteral("not saved: %1").arg(why), true);
            return textResult(QStringLiteral("saved %1 %2 %3").arg(path, megabytes(QFileInfo(path).size()), revision));
        });
    }

    if (op == QLatin1String("ref")) {
        // ref NAME.png [op=40] [cover]: a picture to draw after, never exported.
        double opacity = 40;
        bool cover = false;
        while (words.size() > 1) {
            bool ok = true;
            if (words.last() == QLatin1String("cover"))
                cover = true;
            else if (words.last().startsWith(QLatin1String("op=")))
                opacity = words.last().mid(3).toDouble(&ok);
            else
                break;
            if (!ok || opacity < 0 || opacity > 100)
                return wrong(QStringLiteral("ref NAME.png op=0..100 [cover]"));
            words.removeLast();
        }
        const QString path = knownPath(words.join(QLatin1Char(' ')));
        if (path.isEmpty())
            return wrong(QStringLiteral("no picture \"%1\" in the MCP folder %2. files lists them")
                    .arg(words.join(QLatin1Char(' ')).left(60), filesFolder()));
        QString why;
        const QImage img = io::loadImageFile(path, QSize(scene.width, scene.height), &why)
                               .convertToFormat(QImage::Format_ARGB32_Premultiplied);
        if (img.isNull())
            return wrong(QStringLiteral("the picture cannot be read: %1").arg(why));
        auto layer = std::make_unique<Layer>(LayerType::Drawing, scene.uniqueLayerName(QFileInfo(path).completeBaseName()));
        layer->artMode.fill(ArtMode::Bitmap);
        layer->draft = true;
        layer->locked = true;
        layer->transform.channel(Channel::Opacity).setBaseValue(opacity);
        Drawing d;
        d.name = QStringLiteral("1");
        BitmapCanvas &canvas = d.layer(ArtLayer::Underlay).bitmap;
        const double sx = double(scene.width) / img.width(), sy = double(scene.height) / img.height();
        canvas.setImage(img);
        canvas.scale = cover ? std::max(sx, sy) : std::min(sx, sy);
        canvas.origin = -QPointF(img.width(), img.height()) * canvas.scale / 2;
        layer->drawings[d.name] = d;
        layer->exposure.fill(d.name, scene.frameCount);
        const Uid uid = doc.insertLayer(std::move(layer), doc.rootLayer()->uid, 0, QObject::tr("Reference Picture"))->uid;
        const QString text = QStringLiteral("ok %1 draft and locked, %2x%3 is %4:1, the page %5:1")
                                 .arg(ids::layer(doc, uid))
                                 .arg(img.width())
                                 .arg(img.height())
                                 .arg(double(img.width()) / img.height(), 0, 'f', 2)
                                 .arg(double(scene.width) / scene.height, 0, 'f', 2);
        return std::make_unique<Background>([text](const std::atomic<bool> &) { return textResult(text); });
    }

    if (const QString kind = QFileInfo(words.first()).suffix().toLower(); kind != QLatin1String("png"))
        if (const auto format = movingFormat(kind); format || kind == QLatin1String("wav"))
            return film(scene, words, format, revision, error);

    // render NAME.png [FRAME|A-B] [xN|WxH] [alpha] [layer=ID]
    View view;
    int from = doc.currentFrame() + 1, to = from;
    static const QRegularExpression range(QStringLiteral("^(\\d+)(?:-(\\d+))?$")),
        times(QStringLiteral("^x(\\d+(?:\\.\\d+)?)$")), pixels(QStringLiteral("^(\\d+)x(\\d+)$"));
    const QString name = words.takeFirst();
    for (const QString &w : std::as_const(words)) {
        if (const auto m = pixels.match(w); m.hasMatch()) {
            const double a = m.captured(1).toDouble() / scene.width, b = m.captured(2).toDouble() / scene.height;
            if (std::abs(a - b) > 0.01 * a)
                return wrong(QStringLiteral("%1 has other proportions than the page (%2x%3). Choose one side with xN")
                        .arg(w).arg(scene.width).arg(scene.height));
            view.scale = a;
        } else if (const auto m = times.match(w); m.hasMatch()) {
            view.scale = m.captured(1).toDouble();
        } else if (const auto m = range.match(w); m.hasMatch()) {
            from = m.captured(1).toInt();
            to = m.captured(2).isEmpty() ? from : m.captured(2).toInt();
        } else if (w == QLatin1String("alpha")) {
            view.clear = true;
        } else if (w.startsWith(QLatin1String("layer="))) {
            const QString id = w.mid(6);
            view.only = ids::find(doc, id);
            view.clear = true;
            if (!doc.layer(view.only))
                return wrong(QStringLiteral("no layer \"%1\"").arg(id.left(20)));
        } else {
            return wrong(QStringLiteral("render NAME.png [FRAME or A-B] [x2 or 3840x2160] [alpha] [layer=ID], not \"%1\"").arg(w.left(30)));
        }
    }
    if (from < 1 || to < from || to > scene.frameCount || to - from >= 2000)
        return wrong(QStringLiteral("frames 1-%1, 2000 at once").arg(scene.frameCount));
    const double w = scene.width * view.scale, h = scene.height * view.scale;
    if (!(view.scale > 0) || w > 16384 || h > 16384 || w * h > 140e6)
        return wrong(QStringLiteral("%1x%2 is too large (16384 on a side, 140 megapixels)").arg(std::lround(w)).arg(std::lround(h)));
    QStringList paths;
    for (int f = from; f <= to; ++f) {
        const QString base = isFullPath(name) ? QFileInfo(name).absolutePath() + QLatin1Char('/') + QFileInfo(name).completeBaseName()
                                              : QFileInfo(cleanName(name)).completeBaseName();
        const QString path = freshPath(from == to ? base : QStringLiteral("%1.%2").arg(base).arg(f, 4, 10, QLatin1Char('0')), QStringLiteral(".png"));
        if (path.isEmpty())
            return wrong(QStringLiteral("render NAME.png: the folder %1 cannot be written").arg(filesFolder()));
        paths << path;
    }
    // One copy of the scene; all frames of it stay as they are now.
    std::shared_ptr<Scene> copy = scene.snapshot();
    return std::make_unique<Background>([=](const std::atomic<bool> &stop) {
        fillops::detachScenePaths(*copy);
        qint64 bytes = 0;
        QSize size;
        for (int i = 0; i < paths.size(); ++i) {
            if (stop)
                return textResult(QStringLiteral("stopped after %1 of %2 pictures").arg(i).arg(paths.size()), true);
            const QImage img = picture(*copy, from - 1 + i, view);
            if (img.isNull())
                return textResult(QStringLiteral("not enough memory for %1x%2").arg(std::lround(w)).arg(std::lround(h)), true);
            if (!img.save(paths[i], "PNG"))
                return textResult(QStringLiteral("%1 could not be written. Is the disk full?").arg(paths[i]), true);
            bytes += QFileInfo(paths[i]).size();
            size = img.size();
        }
        return textResult(QStringLiteral("rendered %1%2 %3x%4 sRGB %5 %6 %7")
                .arg(paths.first(), paths.size() > 1 ? QStringLiteral(" .. %1 pictures").arg(paths.size()) : QString())
                .arg(size.width())
                .arg(size.height())
                .arg(view.clear ? QStringLiteral("alpha") : QStringLiteral("opaque"), megabytes(bytes), revision));
    });
}

} // namespace wp::agent
