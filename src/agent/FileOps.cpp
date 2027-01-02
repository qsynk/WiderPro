#include "agent/FileOps.h"

#include "agent/Ids.h"
#include "app/MainWindow.h"
#include "comic/Book.h"
#include "core/BrushLibrary.h"
#include "core/Document.h"
#include "core/Storyboard.h"
#include "io/FileObjects.h"
#include "io/animate/AnimateImport.h"
#include "io/brushes/BrushImport.h"
#include "io/clip/ClipScene.h"
#include "io/export/BackgroundExport.h"
#include "io/export/PageExport.h"
#include "io/export/SlideExport.h"
#include "io/export/TimesheetCsv.h"
#include "io/import/ImageImport.h"
#include "io/import/VideoImport.h"
#include "io/oca/OcaExport.h"
#include "io/oca/OcaImport.h"
#include "io/opentoonz/OpenToonzExport.h"
#include "io/opentoonz/OpenToonzImport.h"
#include "io/package/Package.h"
#include "io/psd/PsdScene.h"
#include "io/svg/SvgExport.h"
#include "io/xdts/Xdts.h"
#include "panels/colour/ColourOps.h"
#include "panels/timesheet/TimesheetPdf.h"
#include "tools/inkpaint/FillOps.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace wp::agent {
namespace {

    const QString kExports = QStringLiteral("jpg bmp tga tif exr psd svg xdts csv pdf oca tnz wpkg cels cbz epub");
    const QString kImports = QStringLiteral(
        "png jpg (a layer; sequence for NAME.0001.png...) psd clip xdts tnz oca fla xfl mp4 mov webm wpkg gpl ase abr gbr kpp sut");

    std::unique_ptr<Job> answer(const QString &text, bool error = false)
    {
        return inBackground([=](const std::atomic<bool> &) { return textResult(text, error); });
    }

    qint64 sizeOf(const QString &path)
    {
        const QFileInfo file(path);
        if (!file.isDir())
            return file.size();
        qint64 sum = 0;
        for (const QFileInfo &f : QDir(path).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot))
            sum += sizeOf(f.filePath());
        return sum;
    }
}

bool isExportSuffix(const QString &suffix, const QStringList &words)
{
    static const QSet<QString> all = [] {
        const QStringList list = kExports.split(QLatin1Char(' '));
        return QSet<QString>(list.begin(), list.end());
    }();
    // A picture of the strip or of the slides has the ending of one picture.
    return all.contains(suffix) || words.contains(QLatin1String("strip")) || words.contains(QLatin1String("slides"));
}

std::unique_ptr<Job> exportFile(const AppContext &ctx, QStringList words, const QString &revision, QString *error)
{
    Document &doc = *ctx.doc;
    const Scene &scene = doc.scene();
    const auto wrong = [error](const QString &why) {
        *error = why;
        return nullptr;
    };
    const QString name = words.takeFirst(), suffix = QFileInfo(name).suffix().toLower();
    if (!isExportSuffix(suffix, words))
        return wrong(QStringLiteral("render NAME.png|mp4|mov|webm|gif|apng|webp|wav|%1").arg(kExports.split(' ').join('|')));
    int from = doc.currentFrame() + 1, to = from, height = 1280, layout = 0;
    double scale = 1;
    QString kind;
    bool ranged = false, rightToLeft = false;
    for (const QString &w : std::as_const(words)) {
        static const QRegularExpression range(QStringLiteral("^(\\d+)(?:-(\\d+))?$")),
            times(QStringLiteral("^x(\\d*\\.?\\d+)$")), tall(QStringLiteral("^height=(\\d+)$"));
        if (const auto m = range.match(w); m.hasMatch()) {
            from = m.captured(1).toInt();
            to = m.captured(2).isEmpty() ? from : m.captured(2).toInt();
            ranged = true;
        } else if (const auto m = times.match(w); m.hasMatch()) {
            scale = m.captured(1).toDouble();
        } else if (const auto m = tall.match(w); m.hasMatch()) {
            height = m.captured(1).toInt();
        } else if (w == QLatin1String("strip") || w == QLatin1String("slides") || w == QLatin1String("storyboard")
            || w == QLatin1String("notes")) {
            if (w == QLatin1String("notes"))
                layout = 1;
            else
                kind = w;
        } else if (w == QLatin1String("rtl")) {
            rightToLeft = true;
        } else if (w == QLatin1String("rows") || w == QLatin1String("large")) {
            layout = w == QLatin1String("rows") ? 1 : 2;
        } else {
            return wrong(QStringLiteral("render NAME.%1 [A-B] [x2] [strip|slides|storyboard] [height=1280] [notes|rows|large], not \"%2\"")
                    .arg(suffix, w.left(30)));
        }
    }
    // Sequences without a range are the whole project.
    if (!ranged && (suffix == QLatin1String("cels") || suffix == QLatin1String("tga") || suffix == QLatin1String("tif")
                       || suffix == QLatin1String("exr"))) {
        from = 1;
        to = scene.frameCount;
    }
    if (from < 1 || to < from || to > scene.frameCount)
        return wrong(QStringLiteral("frames 1-%1").arg(scene.frameCount));
    if (!(scale >= 0.05) || scene.width * scale > 16384 || scene.height * scale > 16384)
        return wrong(QStringLiteral("x0.05..: 16384 on a side at most"));
    // A folder for what is many files, a file for the rest.
    const bool folder = suffix == QLatin1String("oca") || suffix == QLatin1String("tnz") || suffix == QLatin1String("cels");
    const QString path = freshPath(folder ? (isFullPath(name) ? QFileInfo(name).absolutePath() + QLatin1Char('/') : QString()) + QFileInfo(name).completeBaseName()
                + QLatin1Char('-') + suffix : name,
        folder ? QString() : QLatin1Char('.') + suffix);
    if (path.isEmpty())
        return wrong(QStringLiteral("the folder %1 cannot be written").arg(filesFolder()));

    // Read from the project here, written on another thread.
    const auto done = [path, revision](const QString &why) {
        if (!why.isEmpty())
            return textResult(why, true);
        const qint64 bytes = sizeOf(path);
        return textResult(QStringLiteral("rendered %1 %2 %3")
                .arg(path, bytes < 1000000 ? QStringLiteral("%1 KB").arg((bytes + 999) / 1000)
                                           : QStringLiteral("%1 MB").arg(bytes / 1e6, 0, 'f', 1),
                    revision));
    };
    const auto of = [](bool ok, const QString &why) {
        return ok ? QString() : why.isEmpty() ? QStringLiteral("it could not be written") : why;
    };
    if (kind == QLatin1String("storyboard")) {
        if (suffix != QLatin1String("pdf"))
            return wrong(QStringLiteral("render NAME.pdf storyboard [rows|large]"));
        QString why;
        // Reads the open project: on this thread.
        const bool ok = storyboard::exportPdf(doc, path, storyboard::Layout(layout), &why);
        const QJsonObject result = done(of(ok, why));
        return answer(result.value("content").toArray().at(0).toObject().value("text").toString(),
            result.value("isError").toBool());
    }
    if (kind == QLatin1String("slides")) {
        const auto slides = io::snapshotPages(scene);
        const bool pdf = suffix == QLatin1String("pdf"), notes = layout == 1;
        return inBackground([=](const std::atomic<bool> &) {
            QString why;
            QStringList files;
            const bool ok = pdf ? io::exportSlidesPdf(slides, path, notes, &why)
                                : io::exportSlidePictures(slides, path, &files, &why);
            if (ok && !pdf)
                return textResult(QStringLiteral("rendered %1 .. %2 slides %3").arg(files.value(0)).arg(files.size()).arg(revision));
            return done(of(ok, why));
        });
    }
    if (kind == QLatin1String("strip")) {
        io::StripSettings s;
        if (suffix == QLatin1String("pdf"))
            s.format = io::StripSettings::Format::Pdf;
        else if (suffix == QLatin1String("jpg") || suffix == QLatin1String("jpeg"))
            s.format = io::StripSettings::Format::Jpeg;
        else if (suffix != QLatin1String("png"))
            return wrong(QStringLiteral("render NAME.png|jpg|pdf strip [height=1280, 0 = one long picture]"));
        if (height < 0 || height > 16384)
            return wrong(QStringLiteral("height=0..16384"));
        s.sliceHeight = height;
        s.scale = scale;
        s.path = path;
        const auto pages = io::snapshotPages(scene);
        return inBackground([=](const std::atomic<bool> &stop) {
            const io::StripResult r = io::exportStrip(pages, s, stop);
            if (!r.ok)
                return textResult(r.error.isEmpty() ? QStringLiteral("stopped") : r.error, true);
            return textResult(QStringLiteral("rendered %1 .. %2 pictures %3").arg(r.files.value(0)).arg(r.files.size()).arg(revision));
        });
    }
    std::shared_ptr<Scene> copy = scene.snapshot();
    const int frame = from - 1;
    if (suffix == QLatin1String("cbz") || suffix == QLatin1String("epub")) {
        comic::BookSettings book;
        book.epub = suffix == QLatin1String("epub");
        book.rightToLeft = rightToLeft;
        book.scale = scale;
        book.path = path;
        book.title = scene.name;
        return inBackground([=](const std::atomic<bool> &stop) {
            fillops::detachScenePaths(*copy);
            return done(comic::writeBook(*copy, book, nullptr, [&stop](int, int) { return !stop.load(); }));
        });
    }
    if (suffix == QLatin1String("jpg") || suffix == QLatin1String("jpeg") || suffix == QLatin1String("bmp")
        || suffix == QLatin1String("tga") || suffix == QLatin1String("tif") || suffix == QLatin1String("exr")
        || suffix == QLatin1String("cels")) {
        io::ExportSettings s;
        using F = io::ExportFormat;
        s.format = suffix == QLatin1String("bmp") ? F::SingleBmp
            : suffix == QLatin1String("tga") ? F::TgaSequence
            : suffix == QLatin1String("tif") ? F::TiffSequence16
            : suffix == QLatin1String("exr") ? F::ExrSequence
            : suffix == QLatin1String("cels") ? F::CelSequence
                                              : F::SingleJpeg;
        s.path = path;
        s.from = from - 1;
        s.to = to - 1;
        s.scale = scale;
        s.transparent = suffix != QLatin1String("jpg") && suffix != QLatin1String("jpeg") && suffix != QLatin1String("bmp");
        s.cel.from = from - 1;
        s.cel.to = to - 1;
        s.cel.scale = scale;
        return inBackground([=](const std::atomic<bool> &stop) {
            fillops::detachScenePaths(*copy);
            if (io::exportFormatIsSequence(s.format))
                QDir().mkpath(s.format == F::CelSequence ? s.path : QFileInfo(s.path).path());
            const io::ExportOutcome r = io::runChunkedExport(*copy, s, 8, stop, {}, false);
            io::clearExportResumeData(s);
            if (!r.ok)
                return textResult(r.cancelled ? QStringLiteral("stopped") : r.error, true);
            if (io::exportFormatIsSequence(s.format))
                return textResult(QStringLiteral("rendered %1 frames as %2 %3").arg(r.framesRendered)
                        .arg(s.format == F::CelSequence ? s.path : io::sequenceFileName(s.path, s.from, QFileInfo(s.path).suffix()), revision));
            return done({});
        });
    }
    if (suffix == QLatin1String("csv")) {
        const io::TimesheetCsv sheet(*copy);
        return inBackground([=](const std::atomic<bool> &) {
            QString why;
            const bool ok = sheet.write(path, &why);
            return done(of(ok, why));
        });
    }
    if (suffix == QLatin1String("pdf")) {
        // The timesheet; the other PDFs are named: strip, slides, storyboard.
        QString why;
        const bool ok = exportTimesheetPdf(scene, path, &why);
        return inBackground([=](const std::atomic<bool> &) { return done(of(ok, why)); });
    }
    return inBackground([=](const std::atomic<bool> &) {
        fillops::detachScenePaths(*copy);
        QString why;
        if (suffix == QLatin1String("psd"))
            why = of(io::exportLayeredPsd(*copy, frame, 8, false, scale, path, &why), why);
        else if (suffix == QLatin1String("svg"))
            why = io::exportSvg(*copy, frame, path);
        else if (suffix == QLatin1String("xdts"))
            why = of(xdts::exportFile(*copy, path, &why), why);
        else if (suffix == QLatin1String("wpkg"))
            why = of(io::savePackage(*copy, path, &why), why);
        else // These make the folder themselves
            why = suffix == QLatin1String("oca") ? io::exportOca(*copy, path) : io::exportOpenToonz(*copy, path);
        if (why.isEmpty() && (suffix == QLatin1String("oca") || suffix == QLatin1String("tnz"))) {
            // The file to import it again from.
            const QStringList inside = QDir(path).entryList({ QStringLiteral("*.") + suffix }, QDir::Files);
            if (!inside.isEmpty())
                return textResult(QStringLiteral("rendered %1/%2 %3").arg(path, inside.first(), revision));
        }
        return done(why);
    });
}

std::unique_ptr<Job> importFile(const AppContext &ctx, const QString &line, QString *error)
{
    Document &doc = *ctx.doc;
    const Scene &scene = doc.scene();
    const auto wrong = [error](const QString &why) {
        *error = why;
        return nullptr;
    };
    // The name may have spaces and lie in a folder inside the MCP folder.
    static const QRegularExpression form(QStringLiteral("^import\\s+(.+?\\.[A-Za-z0-9]+)((?:\\s+\\S+)*)$"));
    const auto parts = form.match(line.simplified());
    if (!parts.hasMatch())
        return wrong(QStringLiteral("import NAME.ext: %1").arg(kImports));
    const QString path = insideFolder(parts.captured(1));
    if (path.isEmpty())
        return wrong(QStringLiteral("no file \"%1\" in the MCP folder %2. files lists them")
                .arg(parts.captured(1).left(100), filesFolder()));
    const QStringList options = parts.captured(2).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const QString suffix = QFileInfo(path).suffix().toLower();
    static const QStringList known { "sequence", "fill", "cels", "flatten", "extend", "linked" };
    for (const QString &o : options)
        if (!known.contains(o))
            return wrong(QStringLiteral("import NAME.ext [sequence|fill|linked|cels|flatten|extend], not \"%1\"").arg(o.left(30)));
    QString why;
    const auto layerDone = [&](Layer *layer, const QString &what) -> std::unique_ptr<Job> {
        if (!layer)
            return wrong(why.isEmpty() ? QStringLiteral("it could not be read") : why);
        const Uid uid = layer->uid;
        doc.setCurrentLayer(uid);
        return answer(QStringLiteral("ok %1 %2").arg(ids::layer(doc, uid), what));
    };
    const auto ok = [&](bool good, const QString &what) -> std::unique_ptr<Job> {
        if (!good)
            return wrong(why.isEmpty() ? QStringLiteral("it could not be read") : why);
        return answer(QStringLiteral("ok ") + what);
    };

    if (isBrushFile(path)) {
        const BrushImport brushes = importBrushes(path);
        if (brushes.brushes.isEmpty())
            return wrong(brushes.error.isEmpty() ? QStringLiteral("no brush in it") : brushes.error);
        const QStringList added = BrushLibrary::instance()->addPresets(brushes.brushes);
        return answer(QStringLiteral("ok %1 brushes: %2").arg(added.size()).arg(added.mid(0, 8).join(QLatin1Char(' '))));
    }
    if (QStringList { "gpl", "ase", "act", "aco", "hex", "wppal" }.contains(suffix)) {
        const Uid palette = colourops::importPalette(&doc, path, &why);
        return ok(palette != 0, QStringLiteral("palette"));
    }
    // A layer that follows the file, as File > Import > Link does.
    if (options.contains(QLatin1String("linked"))) {
        const BitmapCanvas bitmap = io::readFileObject(path, QSize(scene.width, scene.height), &why);
        Layer *layer = bitmap.isNull() ? nullptr : io::insertFileObject(doc, path, bitmap);
        return layerDone(layer, QStringLiteral("linked"));
    }
    if (suffix == QLatin1String("psd") || suffix == QLatin1String("psb")) {
        io::PsdImportOptions o;
        o.resizeScene = false;
        o.mode = options.contains(QLatin1String("cels")) ? io::PsdImportMode::AnimationCels
            : options.contains(QLatin1String("flatten")) ? io::PsdImportMode::Flatten
                                                         : io::PsdImportMode::Layers;
        io::PsdImportReport report;
        const bool good = io::importPsdFile(&doc, path, o, &report, &why);
        return ok(good, QStringLiteral("%1 layers %2 folders").arg(report.layers).arg(report.groups));
    }
    if (suffix == QLatin1String("clip")) {
        io::ClipImportOptions o;
        o.resizeScene = false;
        io::ClipImportReport report;
        const bool good = io::importClipFile(&doc, path, o, &report, &why);
        return ok(good, QStringLiteral("%1 layers %2 folders").arg(report.layers).arg(report.groups));
    }
    if (suffix == QLatin1String("xdts")) {
        const xdts::ImportResult r = xdts::importFile(&doc, path);
        why = r.error;
        return ok(r.ok, QStringLiteral("%1 layers %2 frames").arg(r.layers).arg(r.frames));
    }
    if (suffix == QLatin1String("tnz")) {
        io::OtzImportReport report;
        const bool good = io::importOpenToonzScene(&doc, path, &report, &why);
        return ok(good, QStringLiteral("%1 layers %2 drawings").arg(report.layers).arg(report.drawings));
    }
    if (suffix == QLatin1String("oca") || suffix == QLatin1String("json")) {
        io::OcaImport read;
        why = io::readOca(path, read);
        const qsizetype layers = qsizetype(read.layers.size());
        const bool good = why.isEmpty() && io::applyOca(doc, std::move(read));
        return ok(good, QStringLiteral("%1 layers").arg(layers));
    }
    if (suffix == QLatin1String("fla") || suffix == QLatin1String("xfl")) {
        io::AnimateImport read;
        why = io::readAnimate(path, read);
        const qsizetype layers = qsizetype(read.layers.size());
        const bool good = why.isEmpty() && io::applyAnimate(doc, std::move(read));
        return ok(good, QStringLiteral("%1 layers").arg(layers));
    }
    if (suffix == QLatin1String("cbz")) {
        int pages = 0;
        why = comic::readBook(doc, path, &pages);
        return ok(why.isEmpty(), QStringLiteral("%1 pages").arg(pages));
    }
    if (suffix == QLatin1String("wpkg")) {
        auto *window = qobject_cast<MainWindow *>(ctx.window);
        auto read = io::loadPackage(path, &why);
        if (!read || !window)
            return ok(false, {});
        window->showProject(std::move(read));
        return answer(QStringLiteral("ok opened in a tab of its own"));
    }
    if (QStringList { "mp4", "mov", "webm", "avi", "mkv", "gif" }.contains(suffix)) {
        io::VideoImportOptions o;
        o.sceneFps = scene.fps;
        o.target = QSize(scene.width, scene.height);
        o.placeAtFrame = doc.currentFrame();
        o.extendScene = options.contains(QLatin1String("extend"));
        Layer *layer = io::importVideoAsLayer(&doc, path, o, {}, &why);
        return layerDone(layer, QStringLiteral("draft reference"));
    }
    if (io::isSupportedImageFile(path)) {
        io::ImageImportOptions o;
        o.fillWidth = options.contains(QLatin1String("fill"));
        if (options.contains(QLatin1String("sequence"))) {
            // All files beside it whose names differ only in the number.
            static const QRegularExpression numbered(QStringLiteral("^(.*?)(\\d+)(\\.[^.]+)$"));
            const auto m = numbered.match(QFileInfo(path).fileName());
            if (!m.hasMatch())
                return wrong(QStringLiteral("a sequence needs numbers in the names: NAME.0001.png"));
            QStringList files;
            const QDir dir = QFileInfo(path).dir();
            for (const QString &file : dir.entryList(QDir::Files | QDir::NoSymLinks)) {
                const auto other = numbered.match(file);
                if (other.hasMatch() && other.captured(1) == m.captured(1) && other.captured(3) == m.captured(3))
                    files << dir.filePath(file);
            }
            Layer *layer = io::importImageSequence(&doc, io::naturalSorted(files), o, options.contains(QLatin1String("extend")), &why);
            return layerDone(layer, QStringLiteral("%1 drawings").arg(files.size()));
        }
        return layerDone(io::importImageAsLayer(&doc, path, o, &why), QStringLiteral("layer"));
    }
    return wrong(QStringLiteral("cannot import .%1. import takes %2").arg(suffix, kImports));
}

} // namespace wp::agent
