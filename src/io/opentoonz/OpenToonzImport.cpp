#include "io/opentoonz/OpenToonzImport.h"

#include "core/Document.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QRegularExpression>
#include <QXmlStreamReader>

#include <algorithm>
#include <limits>
#include <memory>
#include <set>

namespace wp::io {

namespace {

// Sanity limits so a hostile scene cannot loop for ~INT_MAX iterations.
constexpr int kMaxFrames = 1000000;
constexpr int kMaxRunCount = 100000;

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::io::OpenToonz", s);
}

QString unquote(QString s)
{
    s = s.trimmed();
    if (s.size() >= 2 && s.startsWith(QLatin1Char('"')) && s.endsWith(QLatin1Char('"')))
        s = s.mid(1, s.size() - 2);
    return s.trimmed();
}

QStringList tokens(const QString &s)
{
    return s.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

int leadingNumber(const QString &fid, bool *hasSuffix = nullptr)
{
    int i = 0;
    while (i < fid.size() && fid[i].isDigit())
        ++i;
    if (hasSuffix)
        *hasSuffix = i < fid.size();
    return fid.left(i).toInt();
}

void parseLevel(QXmlStreamReader &x, OtzScene *scene)
{
    OtzLevel level;
    level.id = x.attributes().value(QLatin1String("id")).toString();
    level.name = x.attributes().value(QLatin1String("name")).toString();
    QString text;
    int depth = 1;
    while (!x.atEnd() && depth > 0) {
        const auto t = x.readNext();
        if (t == QXmlStreamReader::StartElement) {
            ++depth;
            if (x.name() == QLatin1String("path")) {
                level.path = unquote(x.readElementText());
                --depth;
            } else if (x.name() == QLatin1String("info")) {
                level.type = x.attributes().value(QLatin1String("type")).toString();
            }
        } else if (t == QXmlStreamReader::EndElement) {
            --depth;
        } else if (t == QXmlStreamReader::Characters && depth == 1) {
            text += x.text().toString();
        }
    }
    if (level.name.isEmpty())
        level.name = unquote(text);
    if (level.id.isEmpty())
        level.id = level.name;
    if (!level.id.isEmpty())
        scene->levels.insert(level.id, level);
}

void parseCell(QXmlStreamReader &x, OtzColumn *column)
{
    QString before, after, levelId;
    bool seenChild = false;
    int depth = 1;
    while (!x.atEnd() && depth > 0) {
        const auto t = x.readNext();
        if (t == QXmlStreamReader::StartElement) {
            ++depth;
            if (x.name() == QLatin1String("level") && !seenChild) {
                levelId = x.attributes().value(QLatin1String("id")).toString();
                if (levelId.isEmpty())
                    levelId = x.attributes().value(QLatin1String("name")).toString();
                seenChild = true;
            }
        } else if (t == QXmlStreamReader::EndElement) {
            --depth;
        } else if (t == QXmlStreamReader::Characters && depth == 1) {
            (seenChild ? after : before) += x.text().toString() + QLatin1Char(' ');
        }
    }
    QStringList parts = tokens(before) + tokens(after);
    OtzCellRun run;
    if (parts.size() < 2)
        return;
    run.row = std::clamp(parts[0].toInt(), -kMaxFrames, kMaxFrames);
    run.count = std::clamp(parts[1].toInt(), 1, kMaxRunCount);
    int next = 2;
    if (!seenChild) { // Level given as plain id
        if (parts.size() < 3)
            return;
        levelId = unquote(parts[2]);
        next = 3;
    }
    run.levelId = levelId;
    run.fid = parts.value(next, QStringLiteral("1"));
    run.inc = std::clamp(parts.value(next + 1, QStringLiteral("1")).toInt(), -kMaxRunCount,
        kMaxRunCount);
    column->runs.push_back(run);
}

void parseColumn(QXmlStreamReader &x, OtzScene *scene, const QString &kind)
{
    OtzColumn col;
    col.kind = kind;
    int depth = 1;
    while (!x.atEnd() && depth > 0) {
        const auto t = x.readNext();
        if (t == QXmlStreamReader::StartElement) {
            if (x.name() == QLatin1String("cell")) {
                parseCell(x, &col);
            } else {
                ++depth;
            }
        } else if (t == QXmlStreamReader::EndElement) {
            --depth;
        }
    }
    scene->columns.push_back(col);
}

bool isRasterExtension(const QString &ext)
{
    static const QStringList raster { "png", "tif", "tiff", "jpg", "jpeg", "bmp", "tga", "gif",
        "webp" };
    return raster.contains(ext.toLower());
}

// Finds the files of one level directory entry list, case-insensitively.
QMap<int, QString> matchInDir(const QDir &dir, const QString &fileName)
{
    QMap<int, QString> result;
    if (!dir.exists())
        return result;
    const QStringList entries = dir.entryList(QDir::Files);
    const int dots = fileName.indexOf(QLatin1String(".."));
    if (dots > 0) {
        const QString base = fileName.left(dots);
        const QString ext = fileName.mid(dots + 2);
        const QRegularExpression re(QStringLiteral("^%1\\.(\\d+)\\.%2$")
                                        .arg(QRegularExpression::escape(base),
                                            QRegularExpression::escape(ext)),
            QRegularExpression::CaseInsensitiveOption);
        for (const QString &e : entries) {
            const QRegularExpressionMatch m = re.match(e);
            if (m.hasMatch())
                result.insert(m.captured(1).toInt(), dir.filePath(e));
        }
        return result;
    }
    for (const QString &e : entries)
        if (e.compare(fileName, Qt::CaseInsensitive) == 0) {
            result.insert(-1, dir.filePath(e));
            break;
        }
    return result;
}

} // namespace

bool parseTnz(const QByteArray &xml, OtzScene *out, QString *error)
{
    QXmlStreamReader x(xml);
    OtzScene scene;
    bool sawRoot = false;
    bool gotCamera = false, gotFps = false;
    bool inLevelSet = false, inOutput = false, outputIsMain = false;
    int columnsDepth = -1;
    QStringList stack;
    while (!x.atEnd()) {
        const auto t = x.readNext();
        if (t == QXmlStreamReader::StartElement) {
            const QString name = x.name().toString();
            if (!sawRoot) {
                if (name != QLatin1String("tnz")) {
                    if (error)
                        *error = tr("This is not an OpenToonz scene file.");
                    return false;
                }
                sawRoot = true;
                scene.frameCount = std::clamp(
                    x.attributes().value(QLatin1String("framecount")).toInt(), 0, kMaxFrames);
                stack << name;
                continue;
            }
            if (name == QLatin1String("levelSet")) {
                inLevelSet = true;
            } else if (inLevelSet && name == QLatin1String("level")) {
                parseLevel(x, &scene);
                continue; // Consumed through its end tag
            } else if (name == QLatin1String("columns")) {
                columnsDepth = int(stack.size());
            } else if (columnsDepth >= 0 && int(stack.size()) == columnsDepth + 1) {
                // Direct child of <columns>
                if (name == QLatin1String("levelColumn")) {
                    parseColumn(x, &scene, QStringLiteral("level"));
                    continue;
                }
                const QString kind = name.endsWith(QLatin1String("Column"))
                    ? name.left(name.size() - 6)
                    : name;
                scene.warnings << tr("The %1 column type is not imported.").arg(kind);
                x.skipCurrentElement();
                continue;
            } else if (name == QLatin1String("output")) {
                inOutput = true;
                const QString outName = x.attributes().value(QLatin1String("name")).toString();
                outputIsMain = outName.isEmpty() || outName == QLatin1String("main");
            } else if ((name == QLatin1String("fps") || name == QLatin1String("frameRate"))
                && !gotFps && (!inOutput || outputIsMain)) {
                const double v = x.readElementText().trimmed().toDouble();
                if (v > 0) {
                    scene.fps = v;
                    gotFps = true;
                }
                continue;
            } else if (name == QLatin1String("cameraRes") && !gotCamera) {
                const QStringList p = tokens(x.readElementText());
                if (p.size() >= 2 && p[0].toInt() > 0 && p[1].toInt() > 0) {
                    scene.width = p[0].toInt();
                    scene.height = p[1].toInt();
                    gotCamera = true;
                }
                continue;
            }
            stack << name;
        } else if (t == QXmlStreamReader::EndElement) {
            const QString name = x.name().toString();
            if (!stack.isEmpty())
                stack.removeLast();
            if (name == QLatin1String("levelSet"))
                inLevelSet = false;
            else if (name == QLatin1String("output"))
                inOutput = false;
            else if (name == QLatin1String("columns"))
                columnsDepth = -1;
        }
    }
    if (x.hasError() || !sawRoot) {
        if (error)
            *error = x.hasError() ? tr("The scene file is not valid XML: %1").arg(x.errorString())
                                  : tr("This is not an OpenToonz scene file.");
        return false;
    }
    for (const OtzColumn &c : scene.columns)
        for (const OtzCellRun &r : c.runs)
            scene.frameCount = std::min(kMaxFrames, std::max(scene.frameCount, r.row + r.count));
    *out = scene;
    return true;
}

QMap<int, QString> findLevelFiles(const QString &levelPath, const QString &sceneFile)
{
    QString p = levelPath;
    p.replace(QLatin1Char('\\'), QLatin1Char('/'));
    const QDir sceneDir(QFileInfo(sceneFile).absolutePath());
    QDir parentDir = sceneDir;
    parentDir.cdUp();
    QVector<QString> candidates; // Full candidate file paths (may contain the ".." pattern)
    // Level paths may not climb out of the scene's folders with "..".
    const QString dirPart = p.left(std::max(0, int(p.lastIndexOf(QLatin1Char('/')))));
    if (dirPart.split(QLatin1Char('/')).contains(QLatin1String("..")))
        return {};
    const QString sceneRoot = QDir::cleanPath(sceneDir.absolutePath());
    const QString parentRoot = QDir::cleanPath(parentDir.absolutePath());
    auto within = [](const QString &path, const QString &root) {
        const QString c = QDir::cleanPath(path);
        return c == root || c.startsWith(root + QLatin1Char('/'));
    };
    if (p.startsWith(QLatin1Char('+'))) {
        const int slash = p.indexOf(QLatin1Char('/'));
        const QString folder = slash < 0 ? p.mid(1) : p.mid(1, slash - 1);
        const QString rest = slash < 0 ? QString() : p.mid(slash + 1);
        for (const QString &root : { parentDir.filePath(folder), sceneDir.filePath(folder),
                 sceneDir.absolutePath(), parentDir.absolutePath() })
            candidates << root + QLatin1Char('/') + rest;
    } else if (p.startsWith(QLatin1String("$scenefolder/"))) {
        candidates << sceneDir.filePath(p.mid(13));
    } else if (QFileInfo(p).isAbsolute()) {
        if (within(p, sceneRoot))
            candidates << p;
        candidates << sceneDir.filePath(QFileInfo(p).fileName());
    } else {
        candidates << sceneDir.filePath(p);
    }
    for (const QString &c : candidates) {
        if (!within(c, sceneRoot) && !within(c, parentRoot))
            continue;
        const QFileInfo fi(c);
        const QMap<int, QString> m = matchInDir(QDir(fi.absolutePath()), fi.fileName());
        if (!m.isEmpty())
            return m;
    }
    return {};
}

bool importOpenToonzScene(
    Document *doc, const QString &tnzPath, OtzImportReport *report, QString *error)
{
    auto fail = [&](const QString &m) {
        if (error)
            *error = m;
        return false;
    };
    OtzImportReport localReport;
    OtzImportReport *rep = report ? report : &localReport;
    *rep = OtzImportReport();
    if (!doc)
        return fail(tr("No document."));
    QFile f(tnzPath);
    if (!f.open(QIODevice::ReadOnly))
        return fail(tr("Could not open %1.").arg(tnzPath));
    OtzScene os;
    QString err;
    if (!parseTnz(f.readAll(), &os, &err))
        return fail(err);
    rep->warnings = os.warnings;

    const int frameCount = std::clamp(os.frameCount, 1, 100000);
    const double fps = std::clamp(os.fps, 1.0, 120.0);
    const int width = std::clamp(os.width, 16, 16384);
    const int height = std::clamp(os.height, 16, 16384);

    // Cache of resolved level files
    QMap<QString, QMap<int, QString>> files;
    std::set<QString> placeholderSeen;
    QMap<QString, QStringList> placeholderIds; // "Name (path)" -> drawing names

    std::vector<std::unique_ptr<Layer>> built;
    int columnNo = 0;
    for (const OtzColumn &col : os.columns) {
        ++columnNo;
        if (col.kind != QLatin1String("level") || col.runs.isEmpty())
            continue;
        std::set<QString> levelIds;
        for (const OtzCellRun &r : col.runs)
            levelIds.insert(r.levelId);
        const bool single = levelIds.size() == 1;
        QString layerName = tr("Column %1").arg(columnNo);
        if (single) {
            const OtzLevel lv = os.levels.value(*levelIds.begin());
            if (!lv.name.isEmpty())
                layerName = lv.name;
        }
        auto layer = std::make_unique<Layer>(LayerType::Drawing, layerName);
        layer->artMode[int(ArtLayer::Colour)] = ArtMode::Bitmap;
        layer->resizeExposure(frameCount);

        for (const OtzCellRun &run : col.runs) {
            const OtzLevel lv = os.levels.value(run.levelId);
            bool suffix = false;
            const int base = leadingNumber(run.fid, &suffix);
            const int firstI = std::max(0, -run.row);
            const int lastI = std::min(run.count, frameCount - run.row);
            for (int i = firstI; i < lastI; ++i) {
                const int row = run.row + i;
                const int number = suffix ? base
                                         : int(std::clamp<qint64>(qint64(base) + qint64(i) * run.inc,
                                             std::numeric_limits<int>::min() / 2,
                                             std::numeric_limits<int>::max() / 2));
                const QString fidText = suffix ? run.fid : QString::number(number);
                const QString dname
                    = single ? fidText : QStringLiteral("%1_%2").arg(lv.name, fidText);
                layer->exposure[row] = dname;
                if (layer->drawings.count(dname))
                    continue;
                Drawing d;
                d.name = dname;
                bool loaded = false;
                const QString ext = QFileInfo(lv.path).suffix();
                if (!lv.path.isEmpty() && isRasterExtension(ext)) {
                    if (!files.contains(lv.path))
                        files.insert(lv.path, findLevelFiles(lv.path, tnzPath));
                    const QMap<int, QString> &m = files[lv.path];
                    const QString file = m.contains(number) ? m.value(number) : m.value(-1);
                    if (!file.isEmpty()) {
                        QImage img(file);
                        if (!img.isNull()) {
                            BitmapCanvas &bm = d.layer(ArtLayer::Colour).bitmap;
                            bm.setImage(img.convertToFormat(QImage::Format_ARGB32_Premultiplied));
                            bm.origin = QPointF(-img.width() / 2.0, -img.height() / 2.0);
                            bm.scale = 1.0;
                            loaded = true;
                            ++rep->loaded;
                        }
                    }
                }
                if (!loaded) {
                    const QString key = QStringLiteral("%1 (%2)").arg(
                        lv.name.isEmpty() ? run.levelId : lv.name,
                        lv.path.isEmpty() ? tr("no path") : lv.path);
                    placeholderIds[key] << dname;
                }
                layer->drawings[dname] = d;
                ++rep->drawings;
            }
        }
        ++rep->layers;
        built.push_back(std::move(layer));
    }
    for (auto it = placeholderIds.begin(); it != placeholderIds.end(); ++it)
        rep->placeholders << QStringLiteral("%1: %2").arg(it.key(), it.value().join(QStringLiteral(", ")));

    if (built.empty())
        return fail(tr("The scene has no drawing columns to import."));

    const Scene &scene = doc->scene();
    doc->beginMacro(QObject::tr("Import OpenToonz Scene"));
    if (scene.width != width || scene.height != height || scene.fps != fps
        || scene.frameCount != frameCount)
        doc->setSceneSettings(width, height, fps, frameCount, scene.backgroundColor);
    // Leftmost column is the bottom layer; the first inserted ends at the bottom.
    for (auto &l : built)
        doc->insertLayer(std::move(l), 0, 0, QObject::tr("Import Column"));
    doc->endMacro();
    return true;
}

} // namespace wp::io
