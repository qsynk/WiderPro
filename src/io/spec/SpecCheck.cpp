#include "io/spec/SpecCheck.h"

#include "render/Renderer.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>
#include <cmath>

namespace wp::io {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::io::SpecCheck", s);
}

constexpr int kMaxPatternLength = 256;
constexpr int kMaxFieldCount = 32;

QString cutField(const CutInfo &c, const QString &key)
{
    if (key == QLatin1String("title"))
        return c.title;
    if (key == QLatin1String("episode"))
        return c.episode;
    if (key == QLatin1String("part"))
        return c.part;
    if (key == QLatin1String("scene"))
        return c.scene;
    if (key == QLatin1String("cut"))
        return c.cut;
    if (key == QLatin1String("artist"))
        return c.artist;
    if (key == QLatin1String("memo"))
        return c.memo;
    return {};
}

QString cutFieldLabel(const QString &key)
{
    if (key == QLatin1String("title"))
        return tr("Title");
    if (key == QLatin1String("episode"))
        return tr("Episode");
    if (key == QLatin1String("part"))
        return tr("Part");
    if (key == QLatin1String("scene"))
        return tr("Scene");
    if (key == QLatin1String("cut"))
        return tr("Cut");
    if (key == QLatin1String("artist"))
        return tr("Artist");
    return tr("Memo");
}

} // namespace

const QStringList &SpecPreset::cutFieldKeys()
{
    static const QStringList keys { QStringLiteral("title"), QStringLiteral("episode"),
        QStringLiteral("part"), QStringLiteral("scene"), QStringLiteral("cut"),
        QStringLiteral("artist"), QStringLiteral("memo") };
    return keys;
}

QJsonObject SpecPreset::toJson() const
{
    return QJsonObject {
        { "name", name },
        { "description", description },
        { "width", width },
        { "height", height },
        { "fps", fps },
        { "minFrames", minFrames },
        { "maxFrames", maxFrames },
        { "layerNamePattern", layerNamePattern },
        { "noEmptyCels", noEmptyCels },
        { "noHiddenLayers", noHiddenLayers },
        { "noDraftLayers", noDraftLayers },
        { "paletteOnly", paletteOnly },
        { "maxGapPx", maxGapPx },
        { "requiredCutFields", QJsonArray::fromStringList(requiredCutFields) },
    };
}

SpecPreset SpecPreset::fromJson(const QJsonObject &o, QString *error)
{
    SpecPreset p;
    const QString name = o.value(QStringLiteral("name")).toString().trimmed().left(80);
    if (name.isEmpty()) {
        if (error)
            *error = tr("The preset has no name.");
        return p;
    }
    p.name = name;
    p.description = o.value(QStringLiteral("description")).toString().left(400);
    p.width = std::clamp(o.value(QStringLiteral("width")).toInt(), 0, 65535);
    p.height = std::clamp(o.value(QStringLiteral("height")).toInt(), 0, 65535);
    p.fps = std::clamp(o.value(QStringLiteral("fps")).toDouble(), 0.0, 1000.0);
    p.minFrames = std::clamp(o.value(QStringLiteral("minFrames")).toInt(), 0, 10000000);
    p.maxFrames = std::clamp(o.value(QStringLiteral("maxFrames")).toInt(), 0, 10000000);
    const QString pattern = o.value(QStringLiteral("layerNamePattern")).toString();
    if (pattern.size() <= kMaxPatternLength && QRegularExpression(pattern).isValid())
        p.layerNamePattern = pattern;
    p.noEmptyCels = o.value(QStringLiteral("noEmptyCels")).toBool();
    p.noHiddenLayers = o.value(QStringLiteral("noHiddenLayers")).toBool();
    p.noDraftLayers = o.value(QStringLiteral("noDraftLayers")).toBool();
    p.paletteOnly = o.value(QStringLiteral("paletteOnly")).toBool();
    p.maxGapPx = std::clamp(o.value(QStringLiteral("maxGapPx")).toInt(), 0, 200);
    const QJsonArray fields = o.value(QStringLiteral("requiredCutFields")).toArray();
    for (int i = 0; i < fields.size() && i < kMaxFieldCount; ++i) {
        const QString k = fields[i].toString();
        if (cutFieldKeys().contains(k) && !p.requiredCutFields.contains(k))
            p.requiredCutFields << k;
    }
    return p;
}

QVector<SpecPreset> builtinSpecPresets()
{
    SpecPreset tv;
    tv.name = QStringLiteral("TV 1920x1080 24fps");
    tv.description = tr("Broadcast cut: HD canvas at 24 fps, clean named layers, painted from the palette.");
    tv.width = 1920;
    tv.height = 1080;
    tv.fps = 24;
    tv.minFrames = 12;
    tv.maxFrames = 1440;
    tv.layerNamePattern = QStringLiteral("^[A-Za-z][A-Za-z0-9_-]{0,15}$");
    tv.noEmptyCels = true;
    tv.noHiddenLayers = true;
    tv.noDraftLayers = true;
    tv.paletteOnly = true;
    tv.maxGapPx = 3;
    tv.requiredCutFields = { QStringLiteral("title"), QStringLiteral("episode"),
        QStringLiteral("scene"), QStringLiteral("cut") };

    SpecPreset web;
    web.name = QStringLiteral("Web 1280x720");
    web.description = tr("Web delivery: 720p, any frame rate, at most 2 minutes at 30 fps.");
    web.width = 1280;
    web.height = 720;
    web.minFrames = 1;
    web.maxFrames = 3600;
    web.noEmptyCels = true;
    web.noHiddenLayers = false;
    return { tv, web };
}

QString specPresetDirectory()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/specs");
}

QString specPresetFileName(const SpecPreset &p)
{
    QString n;
    for (const QChar c : p.name.toLower()) {
        if (c.isLetterOrNumber() && c.unicode() < 128)
            n += c;
        else if (!n.isEmpty() && !n.endsWith(QLatin1Char('-')))
            n += QLatin1Char('-');
    }
    while (n.endsWith(QLatin1Char('-')))
        n.chop(1);
    return (n.isEmpty() ? QStringLiteral("preset") : n) + QStringLiteral(".json");
}

bool saveSpecPreset(const SpecPreset &p, const QString &dir, QString *error)
{
    if (!QDir().mkpath(dir)) {
        if (error)
            *error = tr("Could not create the presets folder.");
        return false;
    }
    QSaveFile f(QDir(dir).filePath(specPresetFileName(p)));
    if (!f.open(QIODevice::WriteOnly)
        || f.write(QJsonDocument(p.toJson()).toJson(QJsonDocument::Indented)) < 0 || !f.commit()) {
        if (error)
            *error = tr("Could not write the preset.");
        return false;
    }
    return true;
}

QVector<SpecPreset> loadSpecPresets(const QString &dirIn)
{
    const QString dir = dirIn.isEmpty() ? specPresetDirectory() : dirIn;
    QDir d(dir);
    QStringList files = d.entryList({ QStringLiteral("*.json") }, QDir::Files, QDir::Name);
    if (files.isEmpty()) {
        for (const SpecPreset &p : builtinSpecPresets())
            saveSpecPreset(p, dir);
        files = d.entryList({ QStringLiteral("*.json") }, QDir::Files, QDir::Name);
    }
    QVector<SpecPreset> out;
    for (const QString &n : files) {
        QFile f(d.filePath(n));
        if (!f.open(QIODevice::ReadOnly) || f.size() > (1 << 20))
            continue;
        QString err;
        const SpecPreset p = SpecPreset::fromJson(QJsonDocument::fromJson(f.readAll()).object(), &err);
        if (!p.name.isEmpty() && out.size() < 200)
            out.push_back(p);
    }
    return out;
}

// ---- Line gap detection -----------------------------------------------------

namespace {

struct Mask {
    int w = 0, h = 0;
    std::vector<uchar> d; // 1 = line
    bool at(int x, int y) const { return x >= 0 && y >= 0 && x < w && y < h && d[size_t(y) * w + x]; }
};

// Zhang-Suen thinning working on the list of line pixels only.
void thin(Mask &m)
{
    std::vector<int> pix;
    for (int y = 0; y < m.h; ++y)
        for (int x = 0; x < m.w; ++x)
            if (m.d[size_t(y) * m.w + x])
                pix.push_back(y * m.w + x);
    std::vector<int> remove;
    for (int iter = 0; iter < 400; ++iter) {
        bool changed = false;
        for (int pass = 0; pass < 2; ++pass) {
            remove.clear();
            for (int idx : pix) {
                const int x = idx % m.w, y = idx / m.w;
                const int p2 = m.at(x, y - 1), p3 = m.at(x + 1, y - 1), p4 = m.at(x + 1, y),
                          p5 = m.at(x + 1, y + 1), p6 = m.at(x, y + 1), p7 = m.at(x - 1, y + 1),
                          p8 = m.at(x - 1, y), p9 = m.at(x - 1, y - 1);
                const int b = p2 + p3 + p4 + p5 + p6 + p7 + p8 + p9;
                if (b < 2 || b > 6)
                    continue;
                const int a = (!p2 && p3) + (!p3 && p4) + (!p4 && p5) + (!p5 && p6) + (!p6 && p7)
                    + (!p7 && p8) + (!p8 && p9) + (!p9 && p2);
                if (a != 1)
                    continue;
                if (pass == 0 ? ((p2 && p4 && p6) || (p4 && p6 && p8)) : ((p2 && p4 && p8) || (p2 && p6 && p8)))
                    continue;
                remove.push_back(idx);
            }
            for (int idx : remove)
                m.d[size_t(idx)] = 0;
            if (!remove.empty()) {
                changed = true;
                pix.erase(std::remove_if(pix.begin(), pix.end(),
                              [&](int i) { return !m.d[size_t(i)]; }),
                    pix.end());
            }
        }
        if (!changed)
            break;
    }
}

} // namespace

QVector<LineGap> findLineGaps(const QImage &maskImage, int maxGap)
{
    QVector<LineGap> gaps;
    if (maskImage.isNull() || maxGap < 0)
        return gaps;
    const QImage src = maskImage.format() == QImage::Format_Alpha8
        ? maskImage
        : maskImage.convertToFormat(QImage::Format_Alpha8);
    if (qint64(src.width()) * src.height() > (qint64(1) << 25))
        return gaps; // Beyond 32 Mpx: skipped
    Mask m;
    m.w = src.width();
    m.h = src.height();
    m.d.assign(size_t(m.w) * m.h, 0);
    for (int y = 0; y < m.h; ++y) {
        const uchar *line = src.constScanLine(y);
        for (int x = 0; x < m.w; ++x)
            m.d[size_t(y) * m.w + x] = line[x] >= 128;
    }
    qint64 area = 0;
    for (uchar v : m.d)
        area += v;
    thin(m);
    qint64 skel = 0;
    for (uchar v : m.d)
        skel += v;
    // Mean line width; skeleton tips sit about half a width short of the true tip.
    const double lineWidth = skel > 0 ? std::max(1.0, double(area) / double(skel)) : 1.0;
    const double retreat = (lineWidth - 1.0) / 2.0;

    const double radius = 2.0 * maxGap + 8.0;
    const int r = int(std::ceil(radius));
    const int ownSteps = int(std::ceil(radius * 1.5)) + 2;

    // Endpoints of the skeleton.
    std::vector<QPoint> ends;
    for (int y = 0; y < m.h; ++y)
        for (int x = 0; x < m.w; ++x) {
            if (!m.at(x, y))
                continue;
            int n = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    if ((dx || dy) && m.at(x + dx, y + dy))
                        ++n;
            if (n == 1)
                ends.emplace_back(x, y);
        }

    for (const QPoint &e : ends) {
        // Pixels of the same line, walking along it from the end.
        QSet<int> own;
        std::vector<QPoint> frontier { e };
        own.insert(e.y() * m.w + e.x());
        QPointF back(e); // Where the line comes from: its direction at the end
        for (int step = 0; step < ownSteps && !frontier.empty(); ++step) {
            if (step == 6) {
                QPointF c;
                for (const QPoint &q : frontier)
                    c += QPointF(q);
                back = c / double(frontier.size());
            }
            std::vector<QPoint> next;
            for (const QPoint &p : frontier)
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = p.x() + dx, ny = p.y() + dy;
                        if ((dx || dy) && m.at(nx, ny) && !own.contains(ny * m.w + nx)) {
                            own.insert(ny * m.w + nx);
                            next.emplace_back(nx, ny);
                        }
                    }
            frontier.swap(next);
        }
        double best = 1e9;
        QPoint bestP;
        for (int dy = -r; dy <= r; ++dy)
            for (int dx = -r; dx <= r; ++dx) {
                const int nx = e.x() + dx, ny = e.y() + dy;
                if (!m.at(nx, ny) || own.contains(ny * m.w + nx))
                    continue;
                const double d = std::hypot(double(dx), double(dy));
                // Only what lies ahead of the line end counts (not behind or beside it).
                const QPointF dir = QPointF(e) - back;
                const double dl = std::hypot(dir.x(), dir.y());
                if (dl > 0.5 && d > 0
                    && (dir.x() * dx + dir.y() * dy) / (dl * d) < 0.5)
                    continue;
                if (d < best) {
                    best = d;
                    bestP = QPoint(nx, ny);
                }
            }
        if (best > radius)
            continue;
        int nb = 0;
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx)
                if ((dx || dy) && m.at(bestP.x() + dx, bestP.y() + dy))
                    ++nb;
        const double otherSide = nb == 1 ? retreat : lineWidth / 2.0;
        const double gap = std::max(0.0, best - 1.0 - retreat - otherSide);
        if (gap > maxGap)
            gaps.push_back({ e, bestP, gap });
    }
    return gaps;
}

// ---- Scene check ------------------------------------------------------------

namespace {

void add(QVector<SpecViolation> &out, const QString &rule, SpecSeverity sev, const QString &msg,
    Uid layer = 0, int frame = -1, const QString &drawing = {})
{
    out.push_back({ rule, sev, msg, layer, frame, drawing });
}

// Solid colours the palettes define (gradient stops included).
QVector<QRgb> paletteColours(const Scene &scene)
{
    QVector<QRgb> out;
    for (const Palette &p : scene.palettes.palettes)
        for (const Swatch &s : p.swatches) {
            out.push_back(s.color.rgb());
            for (const auto &st : s.stops)
                out.push_back(st.second.rgb());
        }
    return out;
}

bool nearPalette(const QVector<QRgb> &pal, QRgb c, int tol)
{
    for (QRgb p : pal)
        if (std::abs(qRed(p) - qRed(c)) <= tol && std::abs(qGreen(p) - qGreen(c)) <= tol
            && std::abs(qBlue(p) - qBlue(c)) <= tol)
            return true;
    return false;
}

// True when c lies (within tol) on the straight RGB segment between two palette colours, which
// is what anti-aliasing between two swatches produces.
bool blendOfPalette(const QVector<QRgb> &pal, QRgb c, double tol)
{
    if (pal.size() < 2 || pal.size() > 48)
        return false;
    const double cr = qRed(c), cg = qGreen(c), cb = qBlue(c);
    for (int i = 0; i < pal.size(); ++i)
        for (int j = i + 1; j < pal.size(); ++j) {
            const double ar = qRed(pal[i]), ag = qGreen(pal[i]), ab = qBlue(pal[i]);
            const double dr = qRed(pal[j]) - ar, dg = qGreen(pal[j]) - ag, db = qBlue(pal[j]) - ab;
            const double len2 = dr * dr + dg * dg + db * db;
            if (len2 <= 0)
                continue;
            const double t = ((cr - ar) * dr + (cg - ag) * dg + (cb - ab) * db) / len2;
            // Near an endpoint the colour is just an off-palette colour, not a blend.
            if (t < 0.1 || t > 0.9)
                continue;
            const double er = ar + t * dr - cr, eg = ag + t * dg - cg, eb = ab + t * db - cb;
            if (er * er + eg * eg + eb * eb <= tol * tol)
                return true;
        }
    return false;
}

// Distinct drawings a layer exposes: name -> first frame.
QVector<QPair<QString, int>> exposedDrawings(const Layer &l)
{
    QVector<QPair<QString, int>> out;
    QSet<QString> seen;
    for (int f = 0; f < l.exposure.size(); ++f) {
        const QString &n = l.exposure[f];
        if (!n.isEmpty() && !seen.contains(n)) {
            seen.insert(n);
            out.push_back({ n, f });
        }
    }
    return out;
}

void checkPalette(const Scene &scene, const Layer &l, const Drawing &d, int frame,
    const QVector<QRgb> &pal, QVector<SpecViolation> &out)
{
    const ArtContent &art = d.layer(ArtLayer::Colour);
    int badIds = 0;
    for (const VectorStroke &s : art.strokes)
        if (s.type != StrokeType::Invisible && !scene.palettes.resolve(s.color))
            ++badIds;
    for (const FillRegion &f : art.fills)
        if (!scene.palettes.resolve(f.color))
            ++badIds;
    if (badIds)
        add(out, QStringLiteral("palette"), SpecSeverity::Error,
            tr("Drawing %1 of \"%2\" uses %3 colours that are not in a palette.")
                .arg(d.name, l.name)
                .arg(badIds),
            l.uid, frame, d.name);

    if (art.bitmap.isNull())
        return;
    const QImage img = art.bitmap.image().convertToFormat(QImage::Format_ARGB32);
    qint64 bad = 0;
    QRgb example = 0;
    QRgb lastGood = 0, lastBad = 0;
    bool haveGood = false, haveBad = false;
    for (int y = 0; y < img.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            const QRgb c = line[x];
            const int a = qAlpha(c);
            if (a < 16)
                continue; // Nearly invisible
            const QRgb key = c | 0xFF000000u;
            if (haveGood && key == lastGood)
                continue;
            if (haveBad && key == lastBad) {
                ++bad;
                continue;
            }
            // Anti-aliased edges carry rounding error from premultiplication.
            if (nearPalette(pal, key, a == 255 ? 2 : 10) || blendOfPalette(pal, key, 3.0)) {
                lastGood = key;
                haveGood = true;
            } else {
                lastBad = key;
                haveBad = true;
                if (!bad)
                    example = key;
                ++bad;
            }
        }
    }
    if (bad)
        add(out, QStringLiteral("palette"), SpecSeverity::Error,
            tr("Drawing %1 of \"%2\" has %3 pixels outside the palette colours (for example %4).")
                .arg(d.name, l.name)
                .arg(bad)
                .arg(QColor(example).name()),
            l.uid, frame, d.name);
}

void checkLineGaps(const Scene &scene, const Layer &l, const Drawing &d, int frame, int maxGap,
    QVector<SpecViolation> &out)
{
    const ArtContent &art = d.layer(ArtLayer::Line);
    if (art.isEmpty())
        return;
    QRectF b = art.bounds();
    if (b.isEmpty() || !std::isfinite(b.width()) || !std::isfinite(b.height()))
        return;
    b.adjust(-4, -4, 4, 4);
    b = QRectF(std::floor(b.left()), std::floor(b.top()), std::ceil(b.width()) + 1,
        std::ceil(b.height()) + 1);
    if (b.width() > 4096 || b.height() > 4096)
        return;
    QImage img(b.size().toSize(), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    {
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.translate(-b.topLeft());
        Renderer::drawArt(p, art, scene.palettes);
    }
    QImage mask(img.size(), QImage::Format_Alpha8);
    for (int y = 0; y < img.height(); ++y) {
        const QRgb *src = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        uchar *dst = mask.scanLine(y);
        for (int x = 0; x < img.width(); ++x)
            dst[x] = uchar(qAlpha(src[x]));
    }
    const QVector<LineGap> gaps = findLineGaps(mask, maxGap);
    int reported = 0;
    for (const LineGap &g : gaps) {
        if (reported++ >= 5)
            break;
        const QPointF at = b.topLeft() + QPointF(g.end);
        add(out, QStringLiteral("lineGap"), SpecSeverity::Warning,
            tr("Line art of drawing %1 in \"%2\" has an open end about %3 px short of another "
               "line near (%4, %5); the limit is %6 px.")
                .arg(d.name, l.name)
                .arg(g.width, 0, 'f', 0)
                .arg(at.x(), 0, 'f', 0)
                .arg(at.y(), 0, 'f', 0)
                .arg(maxGap),
            l.uid, frame, d.name);
    }
}

} // namespace

QVector<SpecViolation> checkSpec(const Scene &scene, const SpecPreset &p)
{
    QVector<SpecViolation> out;
    if ((p.width && scene.width != p.width) || (p.height && scene.height != p.height))
        add(out, QStringLiteral("canvas"), SpecSeverity::Error,
            tr("The canvas is %1 x %2 px; the spec requires %3 x %4 px.")
                .arg(scene.width)
                .arg(scene.height)
                .arg(p.width ? p.width : scene.width)
                .arg(p.height ? p.height : scene.height));
    if (p.fps > 0 && std::abs(scene.fps - p.fps) > 0.001)
        add(out, QStringLiteral("fps"), SpecSeverity::Error,
            tr("The frame rate is %1 fps; the spec requires %2 fps.").arg(scene.fps).arg(p.fps));
    if (p.minFrames > 0 && scene.frameCount < p.minFrames)
        add(out, QStringLiteral("frames"), SpecSeverity::Error,
            tr("The cut is %1 frames long; the spec requires at least %2.")
                .arg(scene.frameCount)
                .arg(p.minFrames));
    if (p.maxFrames > 0 && scene.frameCount > p.maxFrames)
        add(out, QStringLiteral("frames"), SpecSeverity::Error,
            tr("The cut is %1 frames long; the spec allows at most %2.")
                .arg(scene.frameCount)
                .arg(p.maxFrames));
    for (const QString &key : p.requiredCutFields)
        if (cutField(scene.cut, key).trimmed().isEmpty())
            add(out, QStringLiteral("cutField"), SpecSeverity::Error,
                tr("The cut information field \"%1\" is empty.").arg(cutFieldLabel(key)));

    QRegularExpression nameRe;
    if (!p.layerNamePattern.isEmpty() && p.layerNamePattern.size() <= kMaxPatternLength)
        nameRe = QRegularExpression(p.layerNamePattern);
    const bool checkNames = !p.layerNamePattern.isEmpty() && nameRe.isValid();
    const QVector<QRgb> pal = p.paletteOnly ? paletteColours(scene) : QVector<QRgb>();

    for (Layer *l : scene.drawingLayers()) {
        if (l->draft) {
            if (p.noDraftLayers)
                add(out, QStringLiteral("draftLayer"), SpecSeverity::Warning,
                    tr("\"%1\" is a draft layer; remove it before hand-off.").arg(l->name),
                    l->uid);
            continue;
        }
        if (checkNames && !nameRe.match(l->name).hasMatch())
            add(out, QStringLiteral("layerName"), SpecSeverity::Error,
                tr("The layer name \"%1\" does not match the required pattern %2.")
                    .arg(l->name, p.layerNamePattern),
                l->uid);
        if (p.noHiddenLayers && !l->isEffectivelyVisible() && !l->reference)
            add(out, QStringLiteral("hiddenLayer"), SpecSeverity::Warning,
                tr("\"%1\" is hidden but not marked as draft: delete it or flag it as a draft.")
                    .arg(l->name),
                l->uid);
        if (p.noEmptyCels) {
            int firstExposed = -1, lastExposed = -1;
            for (int f = 0; f < l->exposure.size(); ++f) {
                if (l->exposure[f].isEmpty())
                    continue;
                if (firstExposed < 0)
                    firstExposed = f;
                lastExposed = f;
            }
            QSet<QString> reported;
            for (int f = firstExposed; firstExposed >= 0 && f <= lastExposed; ++f) {
                const QString &n = l->exposure[f];
                if (n.isEmpty()) {
                    int e = f;
                    while (e + 1 <= lastExposed && l->exposure[e + 1].isEmpty())
                        ++e;
                    add(out, QStringLiteral("emptyCel"), SpecSeverity::Error,
                        tr("\"%1\" has blank cells in frames %2-%3 inside its exposed range.")
                            .arg(l->name)
                            .arg(f + 1)
                            .arg(e + 1),
                        l->uid, f);
                    f = e;
                    continue;
                }
                const Drawing *d = l->findDrawing(n);
                if ((!d || d->isEmpty()) && !reported.contains(n)) {
                    reported.insert(n);
                    add(out, QStringLiteral("emptyCel"), SpecSeverity::Error,
                        tr("\"%1\" exposes drawing %2 at frame %3, but it is %4.")
                            .arg(l->name, n)
                            .arg(f + 1)
                            .arg(d ? tr("empty") : tr("missing")),
                        l->uid, f, n);
                }
            }
        }
        if ((p.paletteOnly || p.maxGapPx > 0) && !l->reference) {
            for (const auto &e : exposedDrawings(*l)) {
                const Drawing *d = l->findDrawing(e.first);
                if (!d)
                    continue;
                if (p.paletteOnly)
                    checkPalette(scene, *l, *d, e.second, pal, out);
                if (p.maxGapPx > 0)
                    checkLineGaps(scene, *l, *d, e.second, p.maxGapPx, out);
            }
        }
    }
    return out;
}

} // namespace wp::io
