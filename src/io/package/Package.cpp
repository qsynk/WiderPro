#include "io/package/Package.h"

#include "io/ProjectIO.h"
#include "io/package/ZipFile.h"
#include "version.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace wp::io {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::io::Package", s);
}

struct Assets {
    QVector<QPair<QString, QByteArray>> files;
    QHash<QByteArray, QString> byHash;
};

// Only the "png" of a bitmap canvas node (the value of a "bitmap" key) is moved into an
// asset file; a "png" / "asset" key anywhere else in project.json is ordinary data.
QJsonValue extractAssets(const QJsonValue &v, Assets &assets, bool bitmapNode = false);

QJsonObject extractObject(const QJsonObject &o, Assets &assets, bool bitmapNode = false)
{
    QJsonObject out;
    for (auto it = o.begin(); it != o.end(); ++it) {
        if (bitmapNode && it.key() == QLatin1String("png") && it.value().isString()
            && !it.value().toString().isEmpty()) {
            const QByteArray png = QByteArray::fromBase64(it.value().toString().toLatin1());
            const QByteArray hash
                = QCryptographicHash::hash(png, QCryptographicHash::Sha1).toHex();
            QString name = assets.byHash.value(hash);
            if (name.isEmpty()) {
                name = QStringLiteral("assets/bitmap_%1.png")
                           .arg(assets.files.size() + 1, 5, 10, QLatin1Char('0'));
                assets.files.push_back({ name, png });
                assets.byHash.insert(hash, name);
            }
            out.insert(QStringLiteral("asset"), name);
        } else {
            out.insert(it.key(),
                extractAssets(it.value(), assets, it.key() == QLatin1String("bitmap")));
        }
    }
    return out;
}

QJsonValue extractAssets(const QJsonValue &v, Assets &assets, bool bitmapNode)
{
    if (v.isObject())
        return extractObject(v.toObject(), assets, bitmapNode);
    if (v.isArray()) {
        QJsonArray a;
        for (const QJsonValue &e : v.toArray())
            a.append(extractAssets(e, assets));
        return a;
    }
    return v;
}

struct Resolver {
    const ZipReader *zip = nullptr;
    QString error;
    QHash<QString, QString> cache; // asset name -> base64
};

QJsonValue resolveAssets(const QJsonValue &v, Resolver &r, bool bitmapNode = false);

QJsonObject resolveObject(const QJsonObject &o, Resolver &r, bool bitmapNode = false)
{
    QJsonObject out;
    for (auto it = o.begin(); it != o.end(); ++it) {
        if (bitmapNode && it.key() == QLatin1String("asset") && it.value().isString()) {
            const QString name = it.value().toString();
            auto c = r.cache.find(name);
            if (c == r.cache.end()) {
                QByteArray png;
                if (!r.zip->read(name, &png, &r.error))
                    return out;
                c = r.cache.insert(name, QString::fromLatin1(png.toBase64()));
            }
            out.insert(QStringLiteral("png"), c.value());
        } else {
            out.insert(it.key(),
                resolveAssets(it.value(), r, it.key() == QLatin1String("bitmap")));
        }
        if (!r.error.isEmpty())
            return out;
    }
    return out;
}

QJsonValue resolveAssets(const QJsonValue &v, Resolver &r, bool bitmapNode)
{
    if (v.isObject())
        return resolveObject(v.toObject(), r, bitmapNode);
    if (v.isArray()) {
        QJsonArray a;
        for (const QJsonValue &e : v.toArray()) {
            a.append(resolveAssets(e, r));
            if (!r.error.isEmpty())
                break;
        }
        return a;
    }
    return v;
}

QJsonObject cutToJson(const CutInfo &c)
{
    return QJsonObject { { "title", c.title }, { "episode", c.episode }, { "part", c.part },
        { "scene", c.scene }, { "cut", c.cut }, { "artist", c.artist }, { "memo", c.memo } };
}

CutInfo cutFromJson(const QJsonObject &o)
{
    CutInfo c;
    c.title = o.value("title").toString();
    c.episode = o.value("episode").toString();
    c.part = o.value("part").toString();
    c.scene = o.value("scene").toString();
    c.cut = o.value("cut").toString();
    c.artist = o.value("artist").toString();
    c.memo = o.value("memo").toString();
    return c;
}

bool parseManifest(const QByteArray &bytes, PackageInfo *info, QString *error)
{
    const QJsonObject m = QJsonDocument::fromJson(bytes).object();
    if (m.value("format").toString() != QLatin1String("widerpro-package")) {
        if (error)
            *error = tr("This is not a WiderPro package.");
        return false;
    }
    if (m.value("packageVersion").toInt() > kPackageVersion) {
        if (error)
            *error = tr("This package was made by a newer version of WiderPro.");
        return false;
    }
    if (info) {
        info->appVersion = m.value("appVersion").toString();
        info->created = QDateTime::fromString(m.value("created").toString(), Qt::ISODate);
        const QJsonObject s = m.value("scene").toObject();
        info->sceneName = s.value("name").toString();
        info->width = s.value("width").toInt();
        info->height = s.value("height").toInt();
        info->fps = s.value("fps").toDouble();
        info->frameCount = s.value("frameCount").toInt();
        info->assetCount = m.value("assetCount").toInt();
        info->cut = cutFromJson(m.value("cut").toObject());
    }
    return true;
}

bool writeZip(const Scene &scene, QIODevice *dev, QString *error,
    const std::function<bool()> &goOn = {})
{
    QJsonObject project = sceneToJson(scene);
    Assets assets;
    project = extractObject(project, assets);

    const QJsonObject manifest {
        { "format", "widerpro-package" },
        { "packageVersion", kPackageVersion },
        { "app", "WiderPro" },
        { "appVersion", QStringLiteral(WIDERPRO_VERSION) },
        { "created", QDateTime::currentDateTimeUtc().toString(Qt::ISODate) },
        { "scene",
            QJsonObject { { "name", scene.name }, { "width", scene.width },
                { "height", scene.height }, { "fps", scene.fps },
                { "frameCount", scene.frameCount } } },
        { "cut", cutToJson(scene.cut) },
        { "assetCount", int(assets.files.size()) },
    };
    ZipWriter zip(dev);
    bool ok = zip.add(QStringLiteral("manifest.json"),
        QJsonDocument(manifest).toJson(QJsonDocument::Indented));
    ok = ok && zip.add(QStringLiteral("project.json"), QJsonDocument(project).toJson(QJsonDocument::Compact));
    for (const auto &a : assets.files) {
        if (goOn && !goOn())
            return false;
        ok = ok && zip.add(a.first, a.second);
    }
    ok = ok && zip.finish();
    if (!ok && error)
        *error = zip.error();
    return ok;
}

std::unique_ptr<Scene> readZip(QIODevice *dev, QString *error, PackageInfo *info)
{
    ZipReader zip;
    if (!zip.open(dev, error))
        return nullptr;
    QByteArray manifest, projectBytes;
    if (!zip.contains(QStringLiteral("manifest.json"))
        || !zip.read(QStringLiteral("manifest.json"), &manifest, error)
        || !parseManifest(manifest, info, error)) {
        if (error && error->isEmpty())
            *error = tr("This is not a WiderPro package.");
        return nullptr;
    }
    if (!zip.read(QStringLiteral("project.json"), &projectBytes, error))
        return nullptr;
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(projectBytes, &pe);
    if (!doc.isObject()) {
        if (error)
            *error = tr("The project data in the package is damaged.");
        return nullptr;
    }
    Resolver r;
    r.zip = &zip;
    const QJsonObject resolved = resolveObject(doc.object(), r);
    if (!r.error.isEmpty()) {
        if (error)
            *error = r.error;
        return nullptr;
    }
    return sceneFromJson(resolved, error);
}

} // namespace

QByteArray packageToBytes(const Scene &scene, QString *error)
{
    QByteArray bytes;
    QBuffer buf(&bytes);
    buf.open(QIODevice::WriteOnly);
    if (!writeZip(scene, &buf, error))
        return {};
    return bytes;
}

std::unique_ptr<Scene> packageFromBytes(const QByteArray &bytes, QString *error, PackageInfo *info)
{
    QBuffer buf;
    buf.setData(bytes);
    buf.open(QIODevice::ReadOnly);
    return readZip(&buf, error, info);
}

bool savePackage(const Scene &scene, const QString &path, QString *error,
    const std::function<bool()> &goOn)
{
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error)
            *error = tr("Could not write %1.").arg(path);
        return false;
    }
    if (!writeZip(scene, &f, error, goOn) || (goOn && !goOn())) {
        f.cancelWriting();
        return false;
    }
    if (!f.commit()) {
        if (error)
            *error = tr("Could not write %1.").arg(path);
        return false;
    }
    return true;
}

std::unique_ptr<Scene> loadPackage(const QString &path, QString *error, PackageInfo *info)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = tr("Could not open %1.").arg(path);
        return nullptr;
    }
    return readZip(&f, error, info);
}

bool readPackageInfo(const QString &path, PackageInfo *info, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = tr("Could not open %1.").arg(path);
        return false;
    }
    ZipReader zip;
    QByteArray manifest;
    return zip.open(&f, error) && zip.read(QStringLiteral("manifest.json"), &manifest, error)
        && parseManifest(manifest, info, error);
}

} // namespace wp::io
