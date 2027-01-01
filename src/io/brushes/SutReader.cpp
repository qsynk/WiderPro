#include "io/brushes/SutReader.h"

#include "core/BrushLibrary.h"
#include "io/clip/ClipFile.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QTemporaryFile>
#include <QUuid>
#include <QVariantMap>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <vector>

namespace wp {

namespace {

    QString tr(const char *s)
    {
        return QCoreApplication::translate("wp::Sut", s);
    }

    constexpr qint64 kMaxTableBytes = Q_INT64_C(256) * 1024 * 1024;
    constexpr int kMaxTreeDepth = 64;

    using Row = QVariantMap;
    using Table = std::vector<Row>;

    quint32 be32(const uchar *p)
    {
        return (quint32(p[0]) << 24) | (quint32(p[1]) << 16) | (quint32(p[2]) << 8) | quint32(p[3]);
    }

    double be64Double(const uchar *p)
    {
        quint64 bits = 0;
        for (int i = 0; i < 8; ++i)
            bits = (bits << 8) | p[i];
        double out = 0.0;
        std::memcpy(&out, &bits, sizeof(double));
        return out;
    }

    bool isSqliteHeader(const QByteArray &data)
    {
        static const char kMagic[] = "SQLite format 3";
        return data.size() >= 16 && std::memcmp(data.constData(), kMagic, 16) == 0;
    }

    // Read-only SQLite wrapper using a temporary file and unique connection name.
    class SqlReader {
    public:
        bool open(const QByteArray &bytes, QString *error)
        {
            if (!QSqlDatabase::isDriverAvailable(QStringLiteral("QSQLITE"))) {
                *error = tr("The SQLite driver is not available.");
                return false;
            }
            if (!m_file.open()) {
                *error = tr("Could not create a temporary file.");
                return false;
            }
            if (m_file.write(bytes) != bytes.size()) {
                *error = tr("Could not write the temporary database.");
                return false;
            }
            m_file.flush();
            m_name = QStringLiteral("wp_sut_") + QUuid::createUuid().toString(QUuid::Id128);
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_name);
            db.setDatabaseName(m_file.fileName());
            db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
            if (!db.open()) {
                *error = tr("Could not open the brush database.");
                return false;
            }
            return true;
        }

        ~SqlReader()
        {
            if (m_name.isEmpty())
                return;
            {
                QSqlDatabase db = QSqlDatabase::database(m_name, false);
                if (db.isOpen())
                    db.close();
            }
            QSqlDatabase::removeDatabase(m_name);
        }

        QStringList tables() const { return QSqlDatabase::database(m_name, false).tables(); }

        Table readTable(
            const QString &name, int maxRows, int maxBlobBytes, QStringList *warnings = nullptr) const
        {
            Table out;
            const QStringList allTables = tables();
            QString exactName;
            for (const QString &t : allTables) {
                if (t.compare(name, Qt::CaseInsensitive) == 0) {
                    exactName = t;
                    break;
                }
            }
            if (exactName.isEmpty())
                return out;

            QSqlQuery q(QSqlDatabase::database(m_name, false));
            q.setForwardOnly(true);
            if (!q.exec(QStringLiteral("SELECT * FROM \"%1\" LIMIT %2")
                            .arg(exactName)
                            .arg(maxRows + 1)))
                return out;

            const QSqlRecord rec = q.record();
            qint64 totalBytes = 0;
            while (q.next()) {
                if (int(out.size()) >= maxRows || totalBytes > kMaxTableBytes) {
                    if (warnings)
                        *warnings << tr("The \"%1\" table exceeded the safety limit; remaining "
                                        "entries were skipped.")
                                         .arg(exactName);
                    break;
                }
                Row row;
                for (int i = 0; i < rec.count(); ++i) {
                    QVariant v = q.value(i);
                    if (v.isNull())
                        continue;
                    if (v.typeId() == QMetaType::QByteArray) {
                        QByteArray ba = v.toByteArray();
                        if (ba.size() > maxBlobBytes) {
                            if (warnings)
                                *warnings << tr("Skipped an oversized binary field in \"%1\".")
                                                 .arg(exactName);
                            ba.clear();
                        }
                        totalBytes += ba.size();
                        v = ba;
                    } else if (v.typeId() == QMetaType::QString) {
                        QString str = v.toString();
                        if (str.size() > 65536)
                            str.truncate(65536);
                        totalBytes += qint64(str.size()) * 2;
                        v = str;
                    } else {
                        totalBytes += 8;
                    }
                    // Store keys lower-cased so column-name casing variants match reliably.
                    row.insert(rec.fieldName(i).toLower(), v);
                }
                out.push_back(std::move(row));
            }
            return out;
        }

    private:
        QTemporaryFile m_file;
        QString m_name;
    };

    const QVariant *findField(const Row &r, const char *lowerKey)
    {
        const auto it = r.constFind(QString::fromLatin1(lowerKey));
        if (it == r.constEnd() || it->isNull())
            return nullptr;
        return &(*it);
    }

    const QVariant *findFieldFallback(
        const Row *primary, const Row *fallback, const char *lowerKey)
    {
        if (primary) {
            if (const QVariant *v = findField(*primary, lowerKey))
                return v;
        }
        if (fallback) {
            if (const QVariant *v = findField(*fallback, lowerKey))
                return v;
        }
        return nullptr;
    }

    qint64 intField(const Row &r, const char *lowerKey, qint64 def = 0)
    {
        const QVariant *v = findField(r, lowerKey);
        if (!v)
            return def;
        bool ok = false;
        const qint64 n = v->toLongLong(&ok);
        return ok ? n : def;
    }

    bool readInt(const Row *primary, const Row *fallback, const char *lowerKey, qint64 *out)
    {
        const QVariant *v = findFieldFallback(primary, fallback, lowerKey);
        if (!v)
            return false;
        bool ok = false;
        const qint64 n = v->toLongLong(&ok);
        if (!ok)
            return false;
        *out = n;
        return true;
    }

    bool readReal(const Row *primary, const Row *fallback, const char *lowerKey, double *out)
    {
        const QVariant *v = findFieldFallback(primary, fallback, lowerKey);
        if (!v)
            return false;
        bool ok = false;
        const double d = v->toDouble(&ok);
        if (!ok || !std::isfinite(d))
            return false;
        *out = d;
        return true;
    }

    QString stringField(const Row &r, const char *lowerKey)
    {
        const QVariant *v = findField(r, lowerKey);
        if (!v)
            return {};
        if (v->typeId() == QMetaType::QByteArray) {
            const QByteArray ba = v->toByteArray();
            return QString::fromUtf8(ba);
        }
        return v->toString();
    }

    QByteArray uuidKey(const Row &r, const char *lowerKey)
    {
        const QVariant *v = findField(r, lowerKey);
        if (!v)
            return {};
        if (v->typeId() == QMetaType::QByteArray) {
            const QByteArray ba = v->toByteArray();
            // Treat all-zero 16-byte UUIDs as null/empty.
            const bool allZero = !ba.isEmpty()
                && std::all_of(ba.cbegin(), ba.cend(), [](char c) { return c == '\0'; });
            return allZero ? QByteArray() : ba;
        }
        const QString s = v->toString().trimmed();
        if (s.isEmpty() || s == QLatin1String("00000000-0000-0000-0000-000000000000"))
            return {};
        return s.toUtf8();
    }

    // Normalizes percentage/byte-range values from CSP Variant columns to 0..1.
    double normalizeFraction(double raw, double maxScale = 100.0)
    {
        if (!std::isfinite(raw))
            return 1.0;
        if (raw > maxScale && raw <= 256.0)
            return std::clamp(raw / 256.0, 0.0, 1.0);
        return std::clamp(raw / maxScale, 0.0, 1.0);
    }

    // ---- Effector blob parser --------------------------------------------------

    // CSP effector blobs store a big-endian enable bitmask and per-input minimum
    // values (plus optional monotone response curve points).
    // Enable bits: 0x01 Pressure, 0x02 Tilt, 0x04 Velocity, 0x08 Random, 0x10 Direction/Fade.
    struct ParsedEffector {
        bool valid = false;
        quint32 flags = 0;
        double pressureMin = 0.0;
        double tiltMin = 0.0;
        double velocityMin = 0.0;
        double randomMin = 0.0;
        ResponseCurve curve;
    };

    double sanitizeMinFraction(double v)
    {
        if (!std::isfinite(v) || v < 0.0)
            return 0.0;
        if (v > 1.0 && v <= 100.0)
            return std::clamp(v / 100.0, 0.0, 1.0);
        return std::clamp(v, 0.0, 1.0);
    }

    ParsedEffector parseEffectorBlob(const QByteArray &blob)
    {
        ParsedEffector out;
        if (blob.size() < 16 || blob.size() > 65536)
            return out;
        const auto *p = reinterpret_cast<const uchar *>(blob.constData());
        const quint32 header = be32(p);
        // Accept known CSP effector headers: version 1..4 or struct size 44/48.
        if (header == 0 || (header > 4 && header != 44 && header != 48))
            return out;

        out.valid = true;
        out.flags = be32(p + 4);
        out.pressureMin = sanitizeMinFraction(be64Double(p + 8));

        if (blob.size() >= 40) {
            out.tiltMin = sanitizeMinFraction(be64Double(p + 16));
            out.velocityMin = sanitizeMinFraction(be64Double(p + 24));
            out.randomMin = sanitizeMinFraction(be64Double(p + 32));
        }

        // Optional trailing curve table after the 40-byte header: u32 count, count * (f64 x, f64 y).
        if (blob.size() >= 44) {
            const quint32 count = be32(p + 40);
            if (count >= 2 && count <= 64 && qint64(44) + qint64(count) * 16 <= blob.size()) {
                QVector<QPointF> pts;
                pts.reserve(int(count));
                bool ok = true;
                for (quint32 i = 0; i < count; ++i) {
                    const double x = be64Double(p + 44 + i * 16);
                    const double y = be64Double(p + 44 + i * 16 + 8);
                    if (!std::isfinite(x) || !std::isfinite(y)) {
                        ok = false;
                        break;
                    }
                    pts.push_back(QPointF(std::clamp(x, 0.0, 1.0), std::clamp(y, 0.0, 1.0)));
                }
                if (ok)
                    out.curve = ResponseCurve(std::move(pts));
            }
        }
        return out;
    }

    BrushDynamic dynamicFromEffector(const ParsedEffector &eff)
    {
        BrushDynamic dyn;
        if (!eff.valid || eff.flags == 0)
            return dyn;
        // Pick the highest-priority enabled pen input.
        if (eff.flags & 0x01u) {
            dyn.input = PenInput::Pressure;
            dyn.minimum = eff.pressureMin;
        } else if (eff.flags & 0x02u) {
            dyn.input = PenInput::TiltAltitude;
            dyn.minimum = eff.tiltMin;
        } else if (eff.flags & 0x04u) {
            dyn.input = PenInput::Velocity;
            dyn.minimum = eff.velocityMin;
        } else if (eff.flags & 0x08u) {
            dyn.input = PenInput::Random;
            dyn.minimum = eff.randomMin;
        } else if (eff.flags & 0x10u) {
            dyn.input = PenInput::Fade;
            dyn.minimum = eff.pressureMin;
        }
        dyn.curve = eff.curve;
        return dyn;
    }

    // ---- Material image extraction & decoding ----------------------------------

    // Extracts candidate path / UUID tokens from a CSP material reference blob
    // (which may hold UTF-8 strings, UTF-16BE strings, or length-prefixed UTF-16BE).
    QStringList extractMaterialTokens(const QVariant &value)
    {
        QStringList tokens;
        auto pushToken = [&](const QString &raw) {
            const QString t = raw.trimmed();
            if (t.size() >= 3 && !tokens.contains(t))
                tokens.push_back(t);
        };

        if (value.typeId() == QMetaType::QString) {
            const QString s = value.toString();
            for (const QString &part : s.split(QChar(0), Qt::SkipEmptyParts))
                pushToken(part);
            return tokens;
        }
        if (value.typeId() != QMetaType::QByteArray)
            return tokens;

        const QByteArray ba = value.toByteArray();
        const int n = std::min<int>(ba.size(), 65536);
        const auto *u = reinterpret_cast<const uchar *>(ba.constData());

        // 1. Length-prefixed UTF-16BE strings (u32 charCount followed by UTF-16BE code units).
        for (int i = 0; i + 4 <= n; ++i) {
            const quint32 len = be32(u + i);
            if (len < 4 || len > 512 || i + 4 + qint64(len) * 2 > n)
                continue;
            QString s;
            s.reserve(int(len));
            bool ok = true;
            for (quint32 k = 0; k < len; ++k) {
                const ushort ch = ushort((quint16(u[i + 4 + k * 2]) << 8)
                    | quint16(u[i + 4 + k * 2 + 1]));
                if (ch < 0x20 || ch == 0x7f || (ch >= 0xd800 && ch <= 0xdfff)) {
                    ok = false;
                    break;
                }
                s.append(QChar(ch));
            }
            if (ok && (s.contains(QLatin1Char(':')) || s.contains(QLatin1Char('/'))
                    || s.contains(QLatin1Char('.')) || s.contains(QLatin1Char('-'))))
                pushToken(s);
        }

        // 2. Contiguous UTF-16BE ASCII runs (common in CSP blobs without a matching u32 prefix).
        for (int parity = 0; parity < 2; ++parity) {
            QString run;
            for (int i = parity; i + 1 < n; i += 2) {
                if (u[i] == 0 && u[i + 1] >= 0x20 && u[i + 1] <= 0x7e) {
                    run.append(QChar(u[i + 1]));
                } else {
                    if (run.size() >= 4)
                        pushToken(run);
                    run.clear();
                }
            }
            if (run.size() >= 4)
                pushToken(run);
        }

        // 3. Contiguous UTF-8 / ASCII printable runs.
        {
            QByteArray run;
            for (int i = 0; i < n; ++i) {
                if (u[i] >= 0x20 && u[i] <= 0x7e) {
                    run.append(char(u[i]));
                } else {
                    if (run.size() >= 4)
                        pushToken(QString::fromUtf8(run));
                    run.clear();
                }
            }
            if (run.size() >= 4)
                pushToken(QString::fromUtf8(run));
        }

        return tokens;
    }

    QImage scaleDownIfLarge(const QImage &img)
    {
        if (img.width() <= sut::kStoredTipSize && img.height() <= sut::kStoredTipSize)
            return img;
        return img.scaled(
            sut::kStoredTipSize, sut::kStoredTipSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }

    // Converts a decoded image to WiderPro's Format_Grayscale8 brush tip mask
    // (white = full paint, black = transparent). Transparent images use their
    // alpha channel (matching CSP .layer grayscale tips and BrushLibrary); opaque
    // images treat dark pixels as paint (black ink on white background).
    QImage toTipMask(const QImage &source)
    {
        if (source.isNull())
            return {};
        const QImage scaled = scaleDownIfLarge(source);
        const QImage argb = scaled.convertToFormat(QImage::Format_ARGB32);
        bool hasTransparency = false;
        if (scaled.hasAlphaChannel()) {
            for (int y = 0; y < argb.height() && !hasTransparency; ++y) {
                const auto *in = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
                for (int x = 0; x < argb.width(); ++x) {
                    if (qAlpha(in[x]) < 255) {
                        hasTransparency = true;
                        break;
                    }
                }
            }
        }
        QImage mask(argb.size(), QImage::Format_Grayscale8);
        for (int y = 0; y < argb.height(); ++y) {
            const auto *in = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
            uchar *out = mask.scanLine(y);
            for (int x = 0; x < argb.width(); ++x) {
                out[x] = uchar(hasTransparency ? qAlpha(in[x]) : 255 - qGray(in[x]));
            }
        }
        return mask;
    }

    // Paper grain mask (Format_Grayscale8, white = paint passes).
    QImage toTextureMask(const QImage &source)
    {
        if (source.isNull())
            return {};
        const QImage scaled = scaleDownIfLarge(source);
        const QImage argb = scaled.convertToFormat(QImage::Format_ARGB32);
        bool hasTransparency = false;
        if (scaled.hasAlphaChannel()) {
            for (int y = 0; y < argb.height() && !hasTransparency; ++y) {
                const auto *in = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
                for (int x = 0; x < argb.width(); ++x) {
                    if (qAlpha(in[x]) < 255) {
                        hasTransparency = true;
                        break;
                    }
                }
            }
        }
        QImage mask(argb.size(), QImage::Format_Grayscale8);
        for (int y = 0; y < argb.height(); ++y) {
            const auto *in = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
            uchar *out = mask.scanLine(y);
            for (int x = 0; x < argb.width(); ++x) {
                out[x] = uchar(hasTransparency ? qAlpha(in[x]) : qGray(in[x]));
            }
        }
        return mask;
    }

    void compositeClipLayer(QPainter &p, const io::clip::ClipLayer &layer)
    {
        if (!layer.visible || layer.placeholder)
            return;
        if (layer.folder) {
            // ClipLayer::children are ordered top-to-bottom; draw back-to-front.
            for (auto it = layer.children.rbegin(); it != layer.children.rend(); ++it)
                compositeClipLayer(p, *it);
            return;
        }
        if (layer.image.isNull())
            return;
        const qreal prevOpacity = p.opacity();
        p.setOpacity(prevOpacity * std::clamp(layer.opacity / 256.0, 0.0, 1.0));
        p.drawImage(layer.pos, layer.image);
        p.setOpacity(prevOpacity);
    }

    QImage decodeBoundedImage(
        const QByteArray &bytes, qint64 *pixelBudget, QStringList *warnings, const QString &label)
    {
        if (bytes.isEmpty() || bytes.size() > sut::kMaxMaterialBytes)
            return {};

        // 1. Embedded CSFCHUNK (.layer / mini .clip material).
        if (bytes.size() >= 24 && bytes.startsWith("CSFCHUNK")) {
            io::clip::ClipDocument clipDoc;
            QString clipErr;
            if (!io::clip::readClipData(bytes, &clipDoc, &clipErr)) {
                if (warnings)
                    *warnings << tr("Could not decode material \"%1\": %2").arg(label, clipErr);
                return {};
            }
            if (clipDoc.width <= 0 || clipDoc.height <= 0 || clipDoc.width > sut::kMaxTipSide
                || clipDoc.height > sut::kMaxTipSide) {
                if (warnings)
                    *warnings << tr("Material \"%1\" is too large and was skipped.").arg(label);
                return {};
            }
            const qint64 pixels = qint64(clipDoc.width) * clipDoc.height;
            if (*pixelBudget + pixels > sut::kMaxTotalPixels) {
                if (warnings)
                    *warnings << tr("Image pixel budget exceeded; skipped material \"%1\".")
                                     .arg(label);
                return {};
            }
            *pixelBudget += pixels;
            QImage canvas(clipDoc.width, clipDoc.height, QImage::Format_ARGB32_Premultiplied);
            if (canvas.isNull())
                return {};
            canvas.fill(Qt::transparent);
            QPainter painter(&canvas);
            compositeClipLayer(painter, clipDoc.root);
            painter.end();
            return canvas;
        }

        // 2. C2F material container wrapping either CSFCHUNK or a standard raster image.
        if (bytes.size() > 16
            && (bytes.startsWith("\x89" "C2F") || bytes.startsWith("C2F"))) {
            static const QByteArray kCsf("CSFCHUNK", 8);
            static const QByteArray kPng("\x89PNG\r\n\x1a\n", 8);
            static const QByteArray kJpg("\xff\xd8\xff", 3);
            if (const int csfPos = bytes.indexOf(kCsf, 4); csfPos > 0)
                return decodeBoundedImage(bytes.mid(csfPos), pixelBudget, warnings, label);
            if (const int pngPos = bytes.indexOf(kPng, 4); pngPos > 0)
                return decodeBoundedImage(bytes.mid(pngPos), pixelBudget, warnings, label);
            if (const int jpgPos = bytes.indexOf(kJpg, 4); jpgPos > 0)
                return decodeBoundedImage(bytes.mid(jpgPos), pixelBudget, warnings, label);
            if (warnings)
                *warnings << tr("Material \"%1\" uses an unsupported C2F payload.").arg(label);
            return {};
        }

        // 3. Direct standard image (PNG, BMP, JPEG, TIFF, WebP).
        QBuffer buf;
        buf.setData(bytes);
        if (!buf.open(QIODevice::ReadOnly))
            return {};
        QImageReader reader(&buf);
        if (!reader.canRead())
            return {};
        const QSize sz = reader.size();
        if (sz.isValid()) {
            if (sz.width() <= 0 || sz.height() <= 0 || sz.width() > sut::kMaxTipSide
                || sz.height() > sut::kMaxTipSide) {
                if (warnings)
                    *warnings << tr("Material \"%1\" is too large and was skipped.").arg(label);
                return {};
            }
            const qint64 pixels = qint64(sz.width()) * sz.height();
            if (*pixelBudget + pixels > sut::kMaxTotalPixels) {
                if (warnings)
                    *warnings << tr("Image pixel budget exceeded; skipped material \"%1\".")
                                     .arg(label);
                return {};
            }
        }
        const QImage img = reader.read();
        if (img.isNull())
            return {};
        if (img.width() > sut::kMaxTipSide || img.height() > sut::kMaxTipSide) {
            if (warnings)
                *warnings << tr("Material \"%1\" is too large and was skipped.").arg(label);
            return {};
        }
        const qint64 pixels = qint64(img.width()) * img.height();
        if (!sz.isValid() && *pixelBudget + pixels > sut::kMaxTotalPixels) {
            if (warnings)
                *warnings << tr("Image pixel budget exceeded; skipped material \"%1\".").arg(label);
            return {};
        }
        *pixelBudget += pixels;
        return img;
    }

    struct MaterialEntry {
        qint64 id = 0;
        QString originalPath;
        QString catalogPath;
        QString uuid;
        QByteArray data;
    };

    const MaterialEntry *matchMaterial(
        const std::vector<MaterialEntry> &materials, const QStringList &tokens)
    {
        if (materials.empty() || tokens.isEmpty())
            return nullptr;

        // Pass 1: exact match against OriginalPath, CatalogPath, or MaterialUuid.
        for (const QString &tok : tokens) {
            for (const MaterialEntry &m : materials) {
                if (m.data.isEmpty())
                    continue;
                if ((!m.originalPath.isEmpty()
                        && m.originalPath.compare(tok, Qt::CaseInsensitive) == 0)
                    || (!m.catalogPath.isEmpty()
                        && m.catalogPath.compare(tok, Qt::CaseInsensitive) == 0)
                    || (!m.uuid.isEmpty() && m.uuid.compare(tok, Qt::CaseInsensitive) == 0))
                    return &m;
            }
        }

        // Pass 2: suffix or basename match (CSP paths sometimes use `.:a:b:file.layer`).
        auto tailOf = [](const QString &s) {
            qsizetype cut
                = std::max(s.lastIndexOf(QLatin1Char('/')), s.lastIndexOf(QLatin1Char('\\')));
            cut = std::max(cut, s.lastIndexOf(QLatin1Char(':')));
            return cut >= 0 ? s.mid(cut + 1) : s;
        };
        for (const QString &tok : tokens) {
            const QString tokTail = tailOf(tok);
            if (tokTail.size() < 3)
                continue;
            for (const MaterialEntry &m : materials) {
                if (m.data.isEmpty())
                    continue;
                if ((!m.originalPath.isEmpty()
                        && tailOf(m.originalPath).compare(tokTail, Qt::CaseInsensitive) == 0)
                    || (!m.catalogPath.isEmpty()
                        && tailOf(m.catalogPath).compare(tokTail, Qt::CaseInsensitive) == 0)
                    || (!m.originalPath.isEmpty()
                        && m.originalPath.contains(tok, Qt::CaseInsensitive)))
                    return &m;
            }
        }
        return nullptr;
    }

    // Masks already made from each material, so that brushes sharing one are
    // decoded and charged against the pixel budget once.
    struct MaskCache {
        std::map<const MaterialEntry *, QImage> tips, textures;
        std::set<const MaterialEntry *> charged;

        QImage mask(const MaterialEntry *material, bool texture, qint64 *pixelBudget,
            QStringList *warnings, const QString &label)
        {
            auto &cache = texture ? textures : tips;
            const auto it = cache.find(material);
            if (it != cache.end())
                return it->second;
            qint64 spent = 0; // The other kind of mask already paid for this material.
            const QImage decoded = decodeBoundedImage(material->data,
                charged.contains(material) ? &spent : pixelBudget, warnings, label);
            if (!decoded.isNull())
                charged.insert(material);
            const QImage result = texture ? toTextureMask(decoded) : toTipMask(decoded);
            cache.emplace(material, result);
            return result;
        }
    };

    QString inferBrushGroup(const BrushPreset &preset, const QString &folder)
    {
        if (!folder.isEmpty())
            return folder;
        if (preset.blend == BrushBlend::Erase)
            return QString::fromLatin1(brushgroup::Eraser);
        if (preset.blend == BrushBlend::Blur || preset.blend == BrushBlend::Smudge)
            return QString::fromLatin1(brushgroup::Blend);
        if (preset.mixing >= 0.25)
            return QString::fromLatin1(brushgroup::Paint);
        if (!preset.texture.isNull() && preset.texture.strength >= 0.2)
            return QString::fromLatin1(brushgroup::Pencil);
        if (preset.tip.shape == BrushTip::Shape::Round && preset.tip.hardness <= 0.35)
            return QString::fromLatin1(brushgroup::Airbrush);
        if (preset.tip.shape == BrushTip::Shape::Image && preset.scatter >= 0.15)
            return QString::fromLatin1(brushgroup::Decoration);
        return QString::fromLatin1(brushgroup::Pen);
    }

    // Maps one CSP Variant pair (current + init fallback) to a WiderPro BrushPreset.
    BrushPreset buildPresetFromVariant(const QString &name, const QString &folder,
        const Row *var, const Row *initVar, const std::vector<MaterialEntry> &materials,
        bool singleBrushFallback, MaskCache &masks, qint64 *pixelBudget, QStringList *warnings)
    {
        BrushPreset p = BrushPreset::defaultPen();
        p.id.clear();
        p.builtin = false;
        p.name = name.trimmed().isEmpty() ? tr("Clip Studio Brush") : name.trimmed();

        // --- Size & size dynamics ---
        double rawSize = 0.0;
        if (readReal(var, initVar, "brushsize", &rawSize) && rawSize > 0.0) {
            qint64 sizeUnit = 0;
            if (readInt(var, initVar, "brushsizeunit", &sizeUnit) && sizeUnit == 1)
                rawSize *= 300.0 / 25.4; // Millimetres at 300 DPI
            p.size = std::clamp(rawSize, 0.5, 2000.0);
        }
        if (const QVariant *effVar = findFieldFallback(var, initVar, "brushsizeeffector")) {
            const ParsedEffector eff = parseEffectorBlob(effVar->toByteArray());
            if (eff.valid)
                p.sizeDynamic = dynamicFromEffector(eff);
        }

        // --- Opacity & flow (BrushDensity) ---
        double rawOpacity = 0.0;
        if (readReal(var, initVar, "opacity", &rawOpacity))
            p.opacity = std::clamp(normalizeFraction(rawOpacity), 0.01, 1.0);
        if (const QVariant *effVar = findFieldFallback(var, initVar, "opacityeffector")) {
            const ParsedEffector eff = parseEffectorBlob(effVar->toByteArray());
            if (eff.valid)
                p.opacityDynamic = dynamicFromEffector(eff);
        }

        double rawDensity = 0.0;
        if (readReal(var, initVar, "brushdensity", &rawDensity)
            || readReal(var, initVar, "brushflow", &rawDensity))
            p.flow = std::clamp(normalizeFraction(rawDensity), 0.01, 1.0);
        if (const QVariant *effVar = findFieldFallback(var, initVar, "brushdensityeffector")) {
            const ParsedEffector eff = parseEffectorBlob(effVar->toByteArray());
            if (eff.valid)
                p.flowDynamic = dynamicFromEffector(eff);
        }

        // --- Tip hardness, roundness (thickness), angle ---
        double rawHardness = 0.0;
        if (readReal(var, initVar, "brushhardness", &rawHardness)) {
            if (rawHardness >= 1.0 && rawHardness <= 5.0 && std::floor(rawHardness) == rawHardness) {
                // Older 5-step CSP hardness scale (1 = softest .. 5 = hardest).
                p.tip.hardness = std::clamp((rawHardness - 1.0) / 4.0, 0.0, 1.0);
            } else {
                p.tip.hardness = normalizeFraction(rawHardness);
            }
        }

        double rawAngle = 0.0;
        if (readReal(var, initVar, "brushdirection", &rawAngle))
            p.tip.angle = std::fmod(rawAngle, 360.0);

        double rawThickness = 0.0;
        if (readReal(var, initVar, "brushthickness", &rawThickness) && rawThickness > 0.0) {
            if (rawThickness <= 100.0) {
                p.tip.roundness = std::clamp(rawThickness / 100.0, 0.05, 1.0);
            } else {
                // CSP > 100% elongates vertically: invert ratio and rotate 90 degrees.
                p.tip.roundness = std::clamp(100.0 / rawThickness, 0.05, 1.0);
                p.tip.angle = std::fmod(p.tip.angle + 90.0, 360.0);
            }
        }
        qint64 thickDir = 0;
        if (readInt(var, initVar, "brushthicknessdirection", &thickDir) && thickDir == 1
            && p.tip.roundness < 0.999)
            p.tip.angle = std::fmod(p.tip.angle + 90.0, 360.0);

        if (const QVariant *effVar = findFieldFallback(var, initVar, "brushthicknesseffector")) {
            const ParsedEffector eff = parseEffectorBlob(effVar->toByteArray());
            if (eff.valid)
                p.tip.roundnessDynamic = dynamicFromEffector(eff);
        }

        qint64 dirType = 0;
        if (readInt(var, initVar, "brushdirectiontype", &dirType)
            || readInt(var, initVar, "brushdirectionmode", &dirType)) {
            switch (dirType) {
            case 1:
                p.tip.angleInput = PenInput::StrokeDirection;
                break;
            case 2:
                p.tip.angleInput = PenInput::TiltDirection;
                break;
            case 3:
                p.tip.angleInput = PenInput::Random;
                p.tip.angleJitter = 180.0;
                break;
            case 4:
                p.tip.angleInput = PenInput::Rotation;
                break;
            default:
                p.tip.angleInput = PenInput::None;
                break;
            }
        }
        if (const QVariant *effVar = findFieldFallback(var, initVar, "brushdirectioneffector")) {
            const ParsedEffector eff = parseEffectorBlob(effVar->toByteArray());
            if (eff.valid && eff.flags != 0) {
                if (eff.flags & 0x08u) {
                    p.tip.angleInput = PenInput::Random;
                    p.tip.angleJitter = 180.0;
                } else if (eff.flags & 0x02u) {
                    p.tip.angleInput = PenInput::TiltDirection;
                } else if (eff.flags & 0x10u) {
                    p.tip.angleInput = PenInput::StrokeDirection;
                }
            }
        }

        // --- Spacing / interval ---
        qint64 intervalType = 3; // Default to explicit BrushInterval when present
        const bool hasIntervalType = readInt(var, initVar, "brushintervaltype", &intervalType);
        double rawInterval = 0.0;
        const bool hasInterval = readReal(var, initVar, "brushinterval", &rawInterval);
        if (hasIntervalType && intervalType != 3) {
            if (intervalType == 0)
                p.spacing = 0.25; // Wide
            else if (intervalType == 1)
                p.spacing = 0.12; // Normal
            else if (intervalType == 2)
                p.spacing = 0.05; // Narrow
        } else if (hasInterval && rawInterval > 0.0) {
            p.spacing = std::clamp(rawInterval / 100.0, 0.02, 4.0);
        }

        // --- Spray / scatter ---
        qint64 useSpray = 0;
        if (readInt(var, initVar, "brushusespray", &useSpray) && useSpray != 0) {
            double sprayVal = 0.0;
            if (readReal(var, initVar, "brushspraydeviation", &sprayVal)
                || readReal(var, initVar, "brushsprayspread", &sprayVal)
                || readReal(var, initVar, "brushspraydensity", &sprayVal)) {
                p.scatter = std::clamp(sprayVal / 100.0, 0.0, 2.0);
            } else {
                p.scatter = 0.5;
            }
        }

        // --- Blend mode, erase, colour mixing ---
        qint64 eraseFlag = 0;
        qint64 compositeMode = 0;
        readInt(var, initVar, "compositemode", &compositeMode);
        if ((readInt(var, initVar, "erase", &eraseFlag) && eraseFlag != 0)
            || (readInt(var, initVar, "brushorerase", &eraseFlag) && eraseFlag != 0)
            || (readInt(var, initVar, "drawtotransparent", &eraseFlag) && eraseFlag != 0)
            || compositeMode == 26) {
            p.blend = BrushBlend::Erase;
        } else if (compositeMode == 15) {
            p.blend = BrushBlend::Behind;
        }

        qint64 useMix = 0;
        if (readInt(var, initVar, "brushusemixcolor", &useMix) && useMix != 0) {
            qint64 mixMode = 0;
            readInt(var, initVar, "brushmixcolormode", &mixMode);
            double mixAmount = 50.0;
            double mixStretch = 50.0;
            readReal(var, initVar, "brushmixcoloramount", &mixAmount);
            readReal(var, initVar, "brushmixcolorstretch", &mixStretch);
            const double stretchFrac = normalizeFraction(mixStretch);
            const double amountFrac = normalizeFraction(mixAmount);
            if (mixMode == 2 && amountFrac <= 0.05) {
                p.blend = BrushBlend::Blur;
                p.mixing = std::clamp(std::max(stretchFrac, 0.5), 0.0, 1.0);
            } else if (amountFrac <= 0.05) {
                p.blend = BrushBlend::Smudge;
                p.mixing = std::clamp(std::max(stretchFrac, 0.5), 0.0, 1.0);
            } else {
                p.mixing = std::clamp(stretchFrac * (1.0 - amountFrac * 0.5), 0.0, 1.0);
            }
        }

        // --- Colour jitter ---
        qint64 useJitter = 0;
        if (readInt(var, initVar, "brushusecolorjitter", &useJitter) && useJitter != 0) {
            double jh = 0.0, js = 0.0, jv = 0.0;
            if (readReal(var, initVar, "brushjitterhue", &jh))
                p.hueJitter = std::clamp(jh > 100.0 ? jh / 360.0 : jh / 200.0, 0.0, 0.5);
            if (readReal(var, initVar, "brushjittersaturation", &js))
                p.saturationJitter = normalizeFraction(js);
            if (readReal(var, initVar, "brushjitterluminance", &jv)
                || readReal(var, initVar, "brushjittervalue", &jv))
                p.valueJitter = normalizeFraction(jv);
        }

        // --- Anti-aliasing, stabilizer, smoothing, taper ---
        qint64 antiAlias = 1;
        if (readInt(var, initVar, "antialias", &antiAlias))
            p.antialias = (antiAlias != 0);

        double correction = 0.0;
        if (readReal(var, initVar, "correction", &correction)
            || readReal(var, initVar, "brushcorrection", &correction)
            || readReal(var, initVar, "stabilization", &correction)) {
            p.stabilizerAmount = normalizeFraction(correction);
            p.stabilizerMode = p.stabilizerAmount > 0.0 ? 1 : 0;
        }
        double postCorr = 0.0;
        if (readReal(var, initVar, "postcorrection", &postCorr)
            || readReal(var, initVar, "brushpostcorrection", &postCorr))
            p.smoothing = normalizeFraction(postCorr);

        double taperStart = 0.0;
        if (readReal(var, initVar, "brushstarttaper", &taperStart)
            || readReal(var, initVar, "brushstartlength", &taperStart))
            p.taperStart = std::clamp(taperStart, 0.0, 500.0);
        double taperEnd = 0.0;
        if (readReal(var, initVar, "brushendtaper", &taperEnd)
            || readReal(var, initVar, "brushendlength", &taperEnd))
            p.taperEnd = std::clamp(taperEnd, 0.0, 500.0);

        // --- Texture / paper grain material ---
        const MaterialEntry *textureMat = nullptr;
        qint64 useTexture = 0;
        readInt(var, initVar, "brushusetexture", &useTexture);
        const QVariant *texRef = findFieldFallback(var, initVar, "brushtextureimage");
        if (useTexture != 0 || (texRef && !texRef->toByteArray().isEmpty())) {
            if (texRef)
                textureMat = matchMaterial(materials, extractMaterialTokens(*texRef));
            if (textureMat) {
                const QImage mask = masks.mask(textureMat, true, pixelBudget, warnings,
                    textureMat->originalPath.isEmpty() ? p.name : textureMat->originalPath);
                if (!mask.isNull()) {
                    p.texture.image = mask;
                    double texDensity = 50.0;
                    if (readReal(var, initVar, "brushtexturedensity", &texDensity))
                        p.texture.strength = normalizeFraction(texDensity);
                    else
                        p.texture.strength = 0.5;
                    double texScale = 100.0;
                    if (readReal(var, initVar, "brushtexturescale", &texScale) && texScale > 0.0)
                        p.texture.scale = std::clamp(100.0 / texScale, 0.1, 10.0);
                    qint64 texInvert = 0;
                    if (readInt(var, initVar, "brushtextureinvert", &texInvert))
                        p.texture.invert = (texInvert != 0);
                    if (const QVariant *effVar
                        = findFieldFallback(var, initVar, "brushtexturedensityeffector")) {
                        const ParsedEffector eff = parseEffectorBlob(effVar->toByteArray());
                        if (eff.valid)
                            p.texture.strengthDynamic = dynamicFromEffector(eff);
                    }
                }
            }
        }

        // --- Brush tip image material ---
        qint64 usePattern = 0;
        const bool hasUsePattern = readInt(var, initVar, "brushusepatternimage", &usePattern);
        const QVariant *tipRef = findFieldFallback(var, initVar, "brushpatternimagearray");
        const MaterialEntry *tipMat = nullptr;
        if (tipRef && (!hasUsePattern || usePattern != 0)) {
            tipMat = matchMaterial(materials, extractMaterialTokens(*tipRef));
        }
        // Single-brush .sut fallback: if a tip pattern is requested (or no explicit
        // usePattern=0) and there is an unclaimed decodable material, use it.
        if (!tipMat && singleBrushFallback && (!hasUsePattern || usePattern != 0)
            && (usePattern != 0 || (tipRef && !tipRef->toByteArray().isEmpty()))) {
            for (const MaterialEntry &m : materials) {
                if (&m != textureMat && !m.data.isEmpty()) {
                    tipMat = &m;
                    break;
                }
            }
        }
        if (tipMat) {
            const QImage mask = masks.mask(tipMat, false, pixelBudget, warnings,
                tipMat->originalPath.isEmpty() ? p.name : tipMat->originalPath);
            if (!mask.isNull()) {
                p.tip.shape = BrushTip::Shape::Image;
                p.tip.image = mask;
            }
        }
        // A list of several tip pictures: each further one the reference names.
        if (p.tip.shape == BrushTip::Shape::Image && tipRef) {
            for (const QString &token : extractMaterialTokens(*tipRef)) {
                const MaterialEntry *more = matchMaterial(materials, { token });
                if (!more || more == tipMat || more == textureMat
                    || p.tip.imageCount() >= BrushTip::kMaxImages)
                    continue;
                const QImage mask = masks.mask(more, false, pixelBudget, warnings, p.name);
                if (!mask.isNull() && mask != p.tip.image && !p.tip.moreImages.contains(mask))
                    p.tip.moreImages.push_back(mask);
            }
        }

        p.group = inferBrushGroup(p, folder);
        return p;
    }

    // ---- Node tree traversal ---------------------------------------------------

    struct NodeRecord {
        qint64 id = 0;
        QByteArray uuid;
        QString name;
        qint64 variantId = 0;
        qint64 initVariantId = 0;
        qint64 firstChildIdx = 0;
        qint64 nextIdx = 0;
        QByteArray firstChildUuid;
        QByteArray nextUuid;
    };

    struct TreeWalker {
        std::vector<NodeRecord> nodes;
        std::map<qint64, size_t> byId;
        std::map<QByteArray, size_t> byUuid;
        std::map<qint64, const Row *> variants;
        std::vector<MaterialEntry> materials;
        QString fallbackName;
        SutFile *out = nullptr;
        qint64 pixelBudget = 0;
        MaskCache masks;
        std::set<size_t> visited;

        const NodeRecord *resolveChild(const NodeRecord &n, size_t *outIdx) const
        {
            if (n.firstChildIdx > 0) {
                const auto it = byId.find(n.firstChildIdx);
                if (it != byId.end()) {
                    *outIdx = it->second;
                    return &nodes[it->second];
                }
            }
            if (!n.firstChildUuid.isEmpty()) {
                const auto it = byUuid.find(n.firstChildUuid);
                if (it != byUuid.end()) {
                    *outIdx = it->second;
                    return &nodes[it->second];
                }
            }
            return nullptr;
        }

        const NodeRecord *resolveNext(const NodeRecord &n, size_t *outIdx) const
        {
            if (n.nextIdx > 0) {
                const auto it = byId.find(n.nextIdx);
                if (it != byId.end()) {
                    *outIdx = it->second;
                    return &nodes[it->second];
                }
            }
            if (!n.nextUuid.isEmpty()) {
                const auto it = byUuid.find(n.nextUuid);
                if (it != byUuid.end()) {
                    *outIdx = it->second;
                    return &nodes[it->second];
                }
            }
            return nullptr;
        }

        const Row *findVariant(qint64 id) const
        {
            if (id <= 0)
                return nullptr;
            const auto it = variants.find(id);
            return it == variants.end() ? nullptr : it->second;
        }

        void visitChain(size_t startIdx, const QString &folder, int depth, bool singleBrushHint)
        {
            if (depth > kMaxTreeDepth)
                return;
            size_t curIdx = startIdx;
            for (;;) {
                if (!visited.insert(curIdx).second)
                    break;
                const NodeRecord &n = nodes[curIdx];
                size_t childIdx = 0;
                const bool hasChild = (resolveChild(n, &childIdx) != nullptr);
                const Row *var = findVariant(n.variantId);
                const Row *initVar = findVariant(n.initVariantId);

                if (hasChild) {
                    // Folder / group node. In a single-.sut file the root often carries
                    // the brush's own name (or is empty), so avoid turning a single-brush
                    // root into a custom group folder when depth == 0 and singleBrushHint.
                    QString childFolder = folder;
                    const QString cleanName = n.name.trimmed();
                    if (!cleanName.isEmpty() && !(depth == 0 && singleBrushHint))
                        childFolder = cleanName;
                    visitChain(childIdx, childFolder, depth + 1, singleBrushHint);
                } else if (var || initVar) {
                    if (out->brushes.size() >= sut::kMaxBrushes) {
                        ++out->skippedBrushes;
                    } else {
                        const QString brushName
                            = n.name.trimmed().isEmpty() ? fallbackName : n.name.trimmed();
                        SutBrush b;
                        b.folder = folder;
                        b.preset = buildPresetFromVariant(brushName, folder, var, initVar,
                            materials, singleBrushHint, masks, &pixelBudget, &out->warnings);
                        out->brushes.push_back(std::move(b));
                    }
                }

                size_t nextIdx = 0;
                if (!resolveNext(n, &nextIdx))
                    break;
                curIdx = nextIdx;
            }
        }
    };

} // namespace

SutFile readSut(const QByteArray &data, const QString &fallbackName)
{
    SutFile out;
    if (data.isEmpty()) {
        out.error = tr("The brush file is empty.");
        return out;
    }
    if (data.size() > sut::kMaxFileSize) {
        out.error = tr("The brush file is too large.");
        return out;
    }

    QByteArray sqliteBytes;
    if (isSqliteHeader(data)) {
        sqliteBytes = data;
    } else if (data.size() >= 24 && data.startsWith("CSFCHUNK")) {
        std::vector<io::clip::ClipChunkInfo> chunks;
        QString chunkErr;
        if (!io::clip::parseClipContainer(data, &chunks, &chunkErr)) {
            out.error = chunkErr;
            return out;
        }
        for (const io::clip::ClipChunkInfo &c : chunks) {
            if (c.tag == "CHNKSQLi") {
                sqliteBytes = data.mid(int(c.offset), int(c.size));
                break;
            }
        }
        if (!isSqliteHeader(sqliteBytes)) {
            out.error = tr("Not a Clip Studio brush file (no SQLite database found).");
            return out;
        }
    } else {
        out.error = tr("Not a Clip Studio brush file (.sut / .sutg).");
        return out;
    }

    SqlReader sql;
    if (!sql.open(sqliteBytes, &out.error))
        return out;

    const Table nodeRows = sql.readTable(QStringLiteral("Node"), sut::kMaxNodes, 65536, &out.warnings);
    const Table variantRows
        = sql.readTable(QStringLiteral("Variant"), sut::kMaxVariants, 256 * 1024, &out.warnings);
    const Table matRows = sql.readTable(
        QStringLiteral("MaterialFile"), sut::kMaxMaterials, sut::kMaxMaterialBytes, &out.warnings);

    if (nodeRows.empty() && variantRows.empty()) {
        out.error = tr("The file does not contain Clip Studio brush tables (Node / Variant).");
        return out;
    }

    TreeWalker walker;
    walker.fallbackName = fallbackName;
    walker.out = &out;

    for (const Row &v : variantRows) {
        qint64 vid = intField(v, "variantid", 0);
        if (vid <= 0)
            vid = intField(v, "_pw_id", 0);
        if (vid > 0)
            walker.variants.emplace(vid, &v);
    }

    walker.materials.reserve(matRows.size());
    for (const Row &m : matRows) {
        MaterialEntry entry;
        entry.id = intField(m, "_pw_id", 0);
        entry.originalPath = stringField(m, "originalpath");
        entry.catalogPath = stringField(m, "catalogpath");
        if (entry.catalogPath.isEmpty())
            entry.catalogPath = stringField(m, "materialcatalogpath");
        entry.uuid = stringField(m, "materialuuid");
        if (const QVariant *fd = findField(m, "filedata"))
            entry.data = fd->toByteArray();
        walker.materials.push_back(std::move(entry));
    }

    walker.nodes.reserve(nodeRows.size());
    int brushCandidates = 0;
    for (const Row &r : nodeRows) {
        NodeRecord rec;
        rec.id = intField(r, "_pw_id", 0);
        rec.uuid = uuidKey(r, "nodeuuid");
        rec.name = stringField(r, "nodename");
        rec.variantId = intField(r, "nodevariantid", 0);
        rec.initVariantId = intField(r, "nodeinitvariantid", 0);
        rec.firstChildIdx = intField(r, "nodefirstchildindex", 0);
        rec.nextIdx = intField(r, "nodenextindex", 0);
        rec.firstChildUuid = uuidKey(r, "nodefirstchilduuid");
        rec.nextUuid = uuidKey(r, "nodenextuuid");
        if ((rec.variantId > 0 || rec.initVariantId > 0) && rec.firstChildIdx == 0
            && rec.firstChildUuid.isEmpty())
            ++brushCandidates;
        const size_t idx = walker.nodes.size();
        if (rec.id > 0)
            walker.byId.emplace(rec.id, idx);
        if (!rec.uuid.isEmpty())
            walker.byUuid.emplace(rec.uuid, idx);
        walker.nodes.push_back(std::move(rec));
    }

    const bool singleBrushHint = (brushCandidates <= 1);

    // Find roots: nodes that are neither referenced as a child nor as a next sibling.
    std::set<size_t> referenced;
    for (const NodeRecord &n : walker.nodes) {
        size_t idx = 0;
        if (walker.resolveChild(n, &idx))
            referenced.insert(idx);
        if (walker.resolveNext(n, &idx))
            referenced.insert(idx);
    }

    for (size_t i = 0; i < walker.nodes.size(); ++i) {
        if (!referenced.count(i) && !walker.visited.count(i))
            walker.visitChain(i, {}, 0, singleBrushHint);
    }
    // Also visit any nodes left unvisited (for example, disconnected cycles or flat tables).
    for (size_t i = 0; i < walker.nodes.size(); ++i) {
        if (!walker.visited.count(i))
            walker.visitChain(i, {}, 0, singleBrushHint);
    }

    // Fallback: a Variant-only database with no Node rows.
    if (out.brushes.isEmpty() && walker.nodes.empty() && !variantRows.empty()) {
        for (const Row &v : variantRows) {
            if (out.brushes.size() >= sut::kMaxBrushes) {
                ++out.skippedBrushes;
                continue;
            }
            SutBrush b;
            b.preset = buildPresetFromVariant(fallbackName, {}, &v, nullptr, walker.materials,
                variantRows.size() == 1, walker.masks, &walker.pixelBudget, &out.warnings);
            out.brushes.push_back(std::move(b));
        }
    }

    if (out.brushes.isEmpty()) {
        out.error = tr("No brushes could be read from this Clip Studio file.");
    } else if (out.skippedBrushes > 0) {
        out.warnings << tr("Reached the %1-brush limit; %2 brushes were skipped.")
                            .arg(sut::kMaxBrushes)
                            .arg(out.skippedBrushes);
    }
    return out;
}

SutFile readSutFile(const QString &path)
{
    SutFile out;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        out.error = tr("Cannot open %1: %2").arg(QFileInfo(path).fileName(), f.errorString());
        return out;
    }
    const QByteArray data = f.read(sut::kMaxFileSize + 1);
    if (data.size() > sut::kMaxFileSize) {
        out.error = tr("%1 is too large to import.").arg(QFileInfo(path).fileName());
        return out;
    }
    return readSut(data, QFileInfo(path).completeBaseName());
}

QStringList importSutFile(const QString &path, BrushLibrary *library, QStringList *warnings,
    QString *error, int *unsaved)
{
    if (unsaved)
        *unsaved = 0;
    BrushLibrary *lib = library ? library : BrushLibrary::instance();
    const SutFile sut = readSutFile(path);
    if (warnings)
        *warnings = sut.warnings;
    if (sut.brushes.isEmpty()) {
        if (error)
            *error = sut.error;
        return {};
    }

    const QString fallbackGroup = QFileInfo(path).completeBaseName();
    const bool isGroupFile = QFileInfo(path).suffix().compare(QLatin1String("sutg"),
                                 Qt::CaseInsensitive)
            == 0
        || sut.brushes.size() > 1;

    QVector<BrushPreset> presets;
    presets.reserve(sut.brushes.size());
    for (const SutBrush &sb : sut.brushes) {
        BrushPreset preset = sb.preset;
        if (isGroupFile && sb.folder.isEmpty() && !fallbackGroup.isEmpty())
            preset.group = fallbackGroup;
        presets.push_back(std::move(preset));
    }
    int failed = 0;
    const QStringList ids = lib->addPresets(presets, &failed);
    if (failed && warnings)
        *warnings << QCoreApplication::translate(
                         "wp::SutReader", "%n brush(es) could not be saved: %1", "", failed)
                         .arg(lib->lastSaveError());
    if (unsaved)
        *unsaved = failed;
    return ids;
}

} // namespace wp
