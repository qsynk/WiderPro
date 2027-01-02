#include "io/export/NodePasses.h"

#include "io/export/AtomicFile.h"
#include "io/export/TgaWriter.h"
#include "io/export/TiffWriter.h"
#include "io/exr/ExrWriter.h"
#include "render/nodes/NodeRender.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QSet>

namespace wp::io {

namespace {

    // A folder name that any system takes, and that no other pass has.
    QString passFolder(const Node &n, QSet<QString> &taken)
    {
        QString name = n.name.trimmed().left(60);
        for (QChar &c : name)
            if (c < u' ' || QStringLiteral("/\\:*?\"<>|").contains(c))
                c = u'_';
        while (name.endsWith(u'.'))
            name.chop(1);
        if (name.isEmpty())
            name = QStringLiteral("pass");
        if (taken.contains(name.toLower()))
            name += QStringLiteral("_%1").arg(n.id);
        taken.insert(name.toLower());
        return name;
    }

} // namespace

bool writeNodePasses(const Scene &scene, const ExportSettings &s, int frame, const QString &frameFile,
    QString *error)
{
    if (s.format == ExportFormat::PsdSequence)
        return true;
    QSet<QString> taken;
    const QFileInfo main(frameFile);
    for (const Node *n : scene.nodes.namedOutputs()) {
        const QString folder = main.absolutePath() + QLatin1Char('/') + passFolder(*n, taken);
        const QString file = folder + QLatin1Char('/') + main.fileName();
        Renderer::Options options;
        options.output = true;
        QImage img = nodes::framePicture(scene, n->id, frame, s.scale, options);
        QString why;
        const bool ok = QDir().mkpath(folder) && !img.isNull() && writeFileAtomic(file, [&](const QString &tmp) {
            switch (s.format) {
            case ExportFormat::PngSequence:
                return img.save(tmp, "PNG");
            case ExportFormat::TgaSequence:
                return writeTga(img, tmp, s.tgaRle, true, &why);
            case ExportFormat::PngSequence16:
                return img.convertToFormat(QImage::Format_RGBA64).save(tmp, "PNG");
            case ExportFormat::TiffSequence16:
                return writeTiff16(img.convertToFormat(QImage::Format_RGBA64), tmp, true, s.tiffLzw, &why);
            case ExportFormat::ExrSequence: {
                ExrOptions eo;
                eo.compression = s.exrZip ? ExrCompression::Zip : ExrCompression::None;
                return writeExr(img.convertToFormat(QImage::Format_RGBA64_Premultiplied), tmp, eo, &why);
            }
            default:
                return false;
            }
        });
        if (!ok) {
            if (error)
                *error = why.isEmpty() ? QCoreApplication::translate("wp::io", "Could not write %1")
                                             .arg(QDir::toNativeSeparators(file))
                                       : why;
            return false;
        }
    }
    return true;
}

} // namespace wp::io
