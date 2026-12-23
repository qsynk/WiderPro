#include "OpenToonzExport.h"

#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "io/spec/SpecCheckDialog.h"
#include "render/Renderer.h"
#include "tools/inkpaint/FillOps.h"

#include <QFileDialog>
#include <QMainWindow>
#include <QMessageBox>
#include <QProgressDialog>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTextStream>

#include <cmath>
#ifdef Q_OS_UNIX
#include <sys/stat.h>
#endif
namespace wp {
namespace {
    struct Run {
        int row, length;
    };
    struct Column {
        QString label;
        bool visible;
        QVector<Run> runs;
    };

    // TNZ uses a token stream inside XML-like tags. A level name is a quoted
    // token, and the first occurrence of a persistent object defines its id.
    bool writeScene(const Scene &s, const QVector<Column> &columns, const QString &path)
    {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly))
            return false;
        QTextStream out(&file);
        out.setRealNumberPrecision(12);
        auto camera = [&] {
            out << "<camera><cameraSize>" << s.width / 120.0 << " " << s.height / 120.0
                << "</cameraSize><cameraRes>" << s.width << " " << s.height
                << "</cameraRes></camera>";
        };
        out << "<tnz version=\"71.1\" framecount=\"" << s.frameCount
            << "\">\n<generator>WiderPro</generator><properties><cameras>";
        camera();
        out << "</cameras><outputs>";
        for (auto name : { "main", "preview" })
            out << "<output name=\"" << name << "\"><range>0 " << s.frameCount - 1
                << "</range><step>1</step><fps>" << s.fps << "</fps></output>";
        out << "</outputs></properties>\n<levelSet><levels>\n";
        int count = columns.size();
        for (int i = 1; i <= count; ++i)
            out << "<level id=\"" << i << "\"> \"" << columns[i - 1].label
                << "\" <info dpix=\"120\" dpiy=\"120\"/><path>\"$scenefolder/levels/L" << i
                << "..png\"</path></level>\n";
        out << "</levels></levelSet><xsheet><columns>\n";
        for (int i = 1; i <= count; ++i) {
            const auto &c = columns[i - 1];
            out << "<levelColumn id=\"" << count + i << "\"><status>" << (c.visible ? 0 : 3)
                << "</status><cells>\n";
            int fid = 0;
            for (auto r : c.runs)
                out << "<cell>" << r.row << " " << r.length << " <level id=\"" << i << "\"/> "
                    << ++fid << " 0</cell>\n";
            out << "</cells><fx><Toonz_columnFx id=\"" << 2 * count + i << "\"><fxId>Column" << i
                << "</fxId></Toonz_columnFx></fx></levelColumn>\n";
        }
        out << "</columns><pegbars><pegbar id=\"Camera1\" activeboth=\"yes\">";
        camera();
        out << "</pegbar>";
        for (int i = 1; i <= count; ++i)
            out << "<pegbar id=\"Col" << i << "\"><parent id=\"Table\"/><name>\""
                << columns[i - 1].label << "\"</name></pegbar>";
        out << "</pegbars><fxnodes><terminal>";
        for (int i = 1; i <= count; ++i)
            out << "<fxnode><Toonz_columnFx id=\"" << 2 * count + i << "\"/></fxnode>";
        out << "</terminal><xsheet><Toonz_xsheetFx id=\"" << 3 * count + 1
            << "\"><fxId>Xsheet1</fxId></Toonz_xsheetFx></xsheet>"
            << "<output><Toonz_outputFx id=\"" << 3 * count + 2
            << "\"><ports><source><Toonz_xsheetFx id=\"" << 3 * count + 1
            << "\"/></source></ports><fxId>Output1</fxId></Toonz_outputFx></output></fxnodes></"
               "xsheet></tnz>\n";
        out.flush();
        return out.status() == QTextStream::Ok && file.flush();
    }
    // A temporary folder is private. Give the published one the usual access.
    void useNormalPermissions(const QString &folder)
    {
#ifdef Q_OS_UNIX
        const QString probe = folder + "-mode";
        struct stat usual { };
        if (QDir().mkdir(probe) && stat(QFile::encodeName(probe).constData(), &usual) == 0)
            chmod(QFile::encodeName(folder).constData(), usual.st_mode & 07777);
        QDir().rmdir(probe);
#else
        Q_UNUSED(folder);
#endif
    }
}
QString io::exportOpenToonz(
    const Scene &s, const QString &directory, const std::function<bool(int, int)> &progress)
{
    auto layers = s.outputDrawingLayers();
    layers.removeIf([](Layer *l) {
        for (; l; l = l->parent)
            if (l->draft || l->selectionStore
                || (l->correction && !Scene::includeCorrectionsInOutput()))
                return true;
        return false;
    });
    if (layers.empty() || s.width <= 0 || s.height <= 0 || qint64(s.width) * s.height > 64000000
        || !std::isfinite(s.fps) || s.fps <= 0 || s.frameCount <= 0
        || layers.size() * qint64(s.frameCount) > 10000000)
        return QObject::tr(
            "Check drawing layers, frame rate and size (64 MP and ten million cells maximum).");
    QFileInfo dest(directory);
    if (directory.isEmpty() || dest.exists())
        return QObject::tr("Choose a new folder name.");
    QTemporaryDir tmp(dest.dir().filePath(".tnz-XXXXXX"));
    if (!tmp.isValid() || !QDir(tmp.path()).mkdir("levels"))
        return QObject::tr("Cannot create scene directory.");
    QVector<Column> columns;
    int total = layers.size() * s.frameCount;
    Renderer::Options options;
    options.output = true;
    options.ignoreVisibility = true;
    for (auto it = layers.crbegin(); it != layers.crend(); ++it) {
        auto *l = *it;
        int id = columns.size() + 1;
        QString name = l->name;
        name.replace(QRegularExpression(R"([^\p{L}\p{N} _.-])"), "_");
        Column col { QString("L%1 %2").arg(id).arg(name), l->isEffectivelyVisible(), { } };
        QImage previous;
        for (int f = 0; f < s.frameCount; ++f) {
            if (progress && !progress((id - 1) * s.frameCount + f, total))
                return QObject::tr("Cancelled");
            const bool drawing = l->drawingAt(l->sourceFrame(f));
            // Explicit transparent exposures preserve gaps in readers with
            // implicit holds, and also preserve the last row of the scene.
            QImage img(s.width, s.height, QImage::Format_ARGB32_Premultiplied);
            if (img.isNull())
                return QObject::tr("Cannot allocate frame.");
            img.fill(Qt::transparent);
            if (drawing) {
                QPainter p(&img);
                p.setRenderHint(QPainter::Antialiasing);
                p.setRenderHint(QPainter::SmoothPixmapTransform);
                p.setTransform(s.cameraToOutput(f));
                Renderer::drawLayer(p, s, *l, f, options);
            }
            if (img == previous) {
                ++col.runs.last().length;
                continue;
            }
            col.runs.append(Run { f, 1 });
            img.setDotsPerMeterX(4724);
            img.setDotsPerMeterY(4724);
            auto path = tmp.filePath(
                QString("levels/L%1.%2.png").arg(id).arg(col.runs.size(), 4, 10, QChar('0')));
            if (!img.save(path))
                return QObject::tr("Could not write level %1 at frame %2.").arg(id).arg(f + 1);
            previous = img;
        }
        columns.append(col);
    }
    if (!writeScene(s, columns, tmp.filePath("scene.tnz")))
        return QObject::tr("Cannot write the scene.");
    if (progress && !progress(total, total))
        return QObject::tr("Cancelled");
    useNormalPermissions(tmp.path());
    if (!QDir().rename(tmp.path(), dest.absoluteFilePath()))
        return QObject::tr("Cannot publish folder. Choose a new name and check permissions.");
    tmp.setAutoRemove(false);
    return { };
}
namespace {
    void saveTnz(const AppContext &ctx)
    {
        if (!ctx.doc || !specGateAllows(ctx.doc, ctx.window))
            return;
        auto title = QObject::tr("Export OpenToonz Scene — New Folder Name (PNG Levels)");
        auto path = QFileDialog::getSaveFileName(ctx.window, title,
            QStringLiteral("OpenToonz-scene"), { }, nullptr, QFileDialog::DontConfirmOverwrite);
        if (path.isEmpty())
            return;
        auto scene = fillops::snapshotScene(ctx.doc->scene());
        QProgressDialog bar(QObject::tr("Baking transforms into PNG levels…"),
            QObject::tr("Cancel"), 0, 1, ctx.window);
        bar.setWindowModality(Qt::WindowModal);
        bar.setAutoReset(false);
        bar.setMinimumDuration(0);
        auto error = io::exportOpenToonz(*scene, path, [&](int n, int total) {
            bar.setMaximum(total);
            bar.setValue(n);
            return !bar.wasCanceled();
        });
        if (!error.isEmpty() && !bar.wasCanceled())
            QMessageBox::warning(ctx.window, title, error);
    }
}
WP_REGISTER_COMMAND(
    { "file.exportOpenToonz", QT_TRANSLATE_NOOP("wp::Commands", "Export OpenToonz Scene (.tnz)..."),
        "File", 542, { }, saveTnz, { }, { }, "actions/export" })
}
