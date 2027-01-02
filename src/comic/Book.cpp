#include "comic/Book.h"

#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/Preferences.h"
#include "core/Document.h"
#include "core/Pages.h"
#include "io/export/PageExport.h"
#include "io/package/ZipFile.h"
#include "render/Renderer.h"
#include "widgets/OptionsForm.h"
#include "widgets/kit/Kit.h"

#include <QApplication>
#include <QBuffer>
#include <QCollator>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QImageReader>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QSaveFile>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>

namespace wp::comic {

namespace {

    QString words(const char *text) { return QCoreApplication::translate("wp::Comic", text); }

    constexpr qint64 kMostPicture = 128 * 1024 * 1024;
    constexpr int kMostPages = 2000;

    QByteArray encoded(const QImage &image, const BookSettings &s)
    {
        QByteArray out;
        QBuffer buffer(&out);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, s.jpeg ? "jpg" : "png", s.jpeg ? std::clamp(s.quality, 1, 100) : -1);
        return out;
    }

    // The EPUB files around the pictures.
    struct Picture {
        QString name; // "001.png"
        QSize size;
    };

    bool writeEpub(io::ZipWriter &zip, const QVector<Picture> &pictures, const BookSettings &s)
    {
        const QString title = s.title.toHtmlEscaped();
        bool ok = zip.add(QStringLiteral("META-INF/container.xml"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">\n"
            "<rootfiles><rootfile full-path=\"OEBPS/content.opf\" media-type=\"application/oebps-package+xml\"/>"
            "</rootfiles>\n</container>\n");
        QString manifest, spine, links;
        const QString type = s.jpeg ? QStringLiteral("image/jpeg") : QStringLiteral("image/png");
        for (int i = 0; i < pictures.size(); ++i) {
            const Picture &p = pictures[i];
            const QString id = QStringLiteral("p%1").arg(i + 1, 3, 10, QLatin1Char('0'));
            manifest += QStringLiteral("<item id=\"%1\" href=\"%1.xhtml\" media-type=\"application/xhtml+xml\"/>\n"
                                       "<item id=\"i%1\" href=\"images/%2\" media-type=\"%3\"%4/>\n")
                            .arg(id, p.name, type, i == 0 ? QStringLiteral(" properties=\"cover-image\"") : QString());
            spine += QStringLiteral("<itemref idref=\"%1\"/>\n").arg(id);
            links += QStringLiteral("<li><a href=\"%1.xhtml\">%2</a></li>\n").arg(id).arg(i + 1);
            ok = ok
                && zip.add(QStringLiteral("OEBPS/%1.xhtml").arg(id),
                    QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE html>\n"
                                   "<html xmlns=\"http://www.w3.org/1999/xhtml\">\n<head><title>%1</title>\n"
                                   "<meta name=\"viewport\" content=\"width=%2, height=%3\"/>\n"
                                   "<style>html,body{margin:0;padding:0}img{display:block;width:%2px;height:%3px}"
                                   "</style></head>\n<body><img src=\"images/%4\" alt=\"%5\"/></body>\n</html>\n")
                        .arg(title)
                        .arg(p.size.width())
                        .arg(p.size.height())
                        .arg(p.name)
                        .arg(i + 1)
                        .toUtf8());
        }
        const QString opf
            = QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                             "<package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\" unique-identifier=\"id\" "
                             "prefix=\"rendition: http://www.idpf.org/vocab/rendition/#\">\n"
                             "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\">\n"
                             "<dc:identifier id=\"id\">urn:uuid:%1</dc:identifier>\n<dc:title>%2</dc:title>\n"
                             "<dc:language>%3</dc:language>\n<meta property=\"dcterms:modified\">%4</meta>\n"
                             "<meta property=\"rendition:layout\">pre-paginated</meta>\n</metadata>\n"
                             "<manifest>\n<item id=\"nav\" href=\"nav.xhtml\" media-type=\"application/xhtml+xml\" "
                             "properties=\"nav\"/>\n%5</manifest>\n<spine page-progression-direction=\"%6\">\n%7"
                             "</spine>\n</package>\n")
                  .arg(QUuid::createUuid().toString(QUuid::WithoutBraces), title, QLocale().bcp47Name(),
                      QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyy-MM-ddTHH:mm:ssZ")), manifest,
                      s.rightToLeft ? QStringLiteral("rtl") : QStringLiteral("ltr"), spine);
        const QString nav = QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE html>\n"
                                           "<html xmlns=\"http://www.w3.org/1999/xhtml\" "
                                           "xmlns:epub=\"http://www.idpf.org/2007/ops\">\n<head><title>%1</title></head>\n"
                                           "<body><nav epub:type=\"toc\"><ol>\n%2</ol></nav></body>\n</html>\n")
                                .arg(title, links);
        return ok && zip.add(QStringLiteral("OEBPS/content.opf"), opf.toUtf8())
            && zip.add(QStringLiteral("OEBPS/nav.xhtml"), nav.toUtf8());
    }

} // namespace

QString writeBook(const Scene &scene, const BookSettings &s, int *pictures,
    const std::function<bool(int, int)> &progress)
{
    const auto pages = io::snapshotPages(scene);
    if (pages.isEmpty())
        return words("There is nothing to export.");
    QSaveFile file(s.path);
    if (!file.open(QIODevice::WriteOnly))
        return file.errorString();
    io::ZipWriter zip(&file);
    // The first entry of an EPUB names its kind.
    if (s.epub && !zip.add(QStringLiteral("mimetype"), "application/epub+zip"))
        return zip.error();

    // A webtoon is read as one strip, everything else page by page.
    std::unique_ptr<io::StripPicture> strip;
    QVector<int> cuts;
    int total = int(pages.size());
    if (scene.kind == ProjectKind::Webtoon) {
        strip = std::make_unique<io::StripPicture>(pages, s.scale);
        cuts = io::stripCuts(*strip, std::max(200, s.sliceHeight), true, 320);
        total = int(cuts.size());
    }
    QVector<Picture> written;
    const QString folder = s.epub ? QStringLiteral("OEBPS/images/") : QString();
    const QString suffix = s.jpeg ? QStringLiteral("jpg") : QStringLiteral("png");
    for (int i = 0; i < total; ++i) {
        if (progress && !progress(i, total))
            return words("Stopped.");
        QImage image;
        if (strip) {
            const int bottom = i + 1 < cuts.size() ? cuts[i + 1] : strip->height();
            image = strip->band(cuts[i], bottom - cuts[i]);
        } else {
            image = Renderer::renderFrame(*pages[i], 0, s.scale);
        }
        if (image.isNull())
            return words("A page could not be drawn.");
        const QString name = QStringLiteral("%1.%2").arg(i + 1, 3, 10, QLatin1Char('0')).arg(suffix);
        if (!zip.add(folder + name, encoded(image, s)))
            return zip.error();
        written << Picture { name, image.size() };
    }
    if (s.epub) {
        if (!writeEpub(zip, written, s))
            return zip.error();
    } else {
        const QString info = QStringLiteral("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<ComicInfo>\n"
                                            "  <Title>%1</Title>\n  <PageCount>%2</PageCount>\n  <Manga>%3</Manga>\n"
                                            "</ComicInfo>\n")
                                 .arg(s.title.toHtmlEscaped())
                                 .arg(written.size())
                                 .arg(s.rightToLeft ? QStringLiteral("YesAndRightToLeft") : QStringLiteral("No"));
        if (!zip.add(QStringLiteral("ComicInfo.xml"), info.toUtf8()))
            return zip.error();
    }
    if (!zip.finish())
        return zip.error();
    if (!file.commit())
        return file.errorString();
    if (pictures)
        *pictures = int(written.size());
    return {};
}

QString readBook(Document &doc, const QString &path, int *pages, const std::function<bool(int, int)> &progress)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return file.errorString();
    io::ZipReader zip;
    QString error;
    if (!zip.openBounded(&file, &error))
        return error;
    QStringList names;
    for (const QString &name : zip.names()) {
        const QString suffix = QFileInfo(name).suffix().toLower();
        if ((suffix == "png" || suffix == "jpg" || suffix == "jpeg" || suffix == "webp" || suffix == "bmp")
            && !name.startsWith(QLatin1String("__MACOSX")) && !QFileInfo(name).fileName().startsWith(QLatin1Char('.')))
            names << name;
    }
    if (names.isEmpty())
        return words("There are no pictures in this file.");
    if (names.size() > kMostPages)
        return words("This file has too many pages.");
    QCollator order;
    order.setNumericMode(true);
    order.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(names.begin(), names.end(), order);

    const auto empty = [&doc]() {
        for (const Layer *l : doc.scene().layersInOrder())
            if (!l->isContainer())
                for (const auto &[name, d] : l->drawings)
                    if (!d.isEmpty())
                        return false;
        return true;
    };
    const bool webtoon = doc.scene().kind == ProjectKind::Webtoon;
    const int width = doc.scene().width;
    const int before = doc.undoStack()->index();
    int done = 0;
    doc.beginMacro(words("Import Comic Book"));
    for (int i = 0; i < names.size() && error.isEmpty(); ++i) {
        if (progress && !progress(i, int(names.size()))) {
            error = words("Stopped.");
            break;
        }
        QByteArray data;
        if (!zip.readBounded(names[i], &data, kMostPicture, &error))
            break;
        QBuffer buffer(&data);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer);
        const QSize size = reader.size();
        if (!size.isValid() || size.width() > 16384 || size.height() > 16384
            || qint64(size.width()) * size.height() > 100'000'000) {
            error = words("%1 is not a picture that can be read.").arg(names[i].left(80));
            break;
        }
        QImage image = reader.read();
        if (image.isNull()) {
            error = words("%1 is not a picture that can be read.").arg(names[i].left(80));
            break;
        }
        // The parts of a strip are all as wide as the strip.
        if (webtoon && image.width() != width)
            image = image.scaledToWidth(width, Qt::SmoothTransformation);
        image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        if (done > 0 || !empty())
            if (!doc.addPage(doc.currentPage())) {
                error = words("No page could be added.");
                break;
            }
        const Scene &scene = doc.scene();
        doc.setSceneSettings(image.width(), image.height(), scene.fps, scene.frameCount, scene.backgroundColor);
        auto layer = std::make_unique<Layer>(
            LayerType::Drawing, doc.scene().uniqueLayerName(words("Page Picture")));
        layer->uid = newUid();
        Drawing d;
        d.name = QStringLiteral("1");
        BitmapCanvas &bitmap = d.layer(ArtLayer::Line).bitmap;
        bitmap.setImage(image);
        bitmap.origin = { -image.width() / 2.0, -image.height() / 2.0 };
        layer->drawings[d.name] = d;
        layer->resizeExposure(doc.scene().frameCount);
        for (QString &cell : layer->exposure)
            cell = d.name;
        layer->followLength = true;
        const Uid uid = layer->uid;
        doc.insertLayer(std::move(layer), doc.rootLayer()->uid, 0, words("Import Comic Book"));
        doc.setCurrentLayer(uid);
        ++done;
    }
    doc.endMacro();
    if (pages)
        *pages = done;
    // A file that could not be read leaves nothing behind.
    if (!error.isEmpty() && doc.undoStack()->index() > before)
        doc.undoStack()->undo();
    return error;
}

namespace {

    const char *const kWhere = "export/bookFolder";

    std::function<bool(int, int)> shownOn(QProgressDialog &progress)
    {
        return [&progress](int done, int total) {
            progress.setMaximum(total);
            progress.setValue(done);
            QApplication::processEvents();
            return !progress.wasCanceled();
        };
    }

    void exportBook(const AppContext &c)
    {
        QDialog card(c.window);
        card.setWindowTitle(words("Export Comic Book"));
        auto *root = new QVBoxLayout(&card);
        auto *form = new OptionsForm(&card);
        BookSettings s;
        form->addButtonRow(words("Format"), { QStringLiteral("CBZ"), QStringLiteral("EPUB") }, 0,
            [&s](int i) { s.epub = i == 1; });
        form->addButtonRow(words("Read from"), { words("Left"), words("Right") }, 0,
            [&s](int i) { s.rightToLeft = i == 1; });
        form->addButtonRow(words("Pictures"), { QStringLiteral("PNG"), QStringLiteral("JPEG") }, 0,
            [&s](int i) { s.jpeg = i == 1; });
        form->addSlider(words("Size"), 25, 200, 100, 0, [&s](double v) { s.scale = v / 100; },
            QStringLiteral(" %"));
        if (c.doc->scene().kind == ProjectKind::Webtoon)
            form->addSlider(words("Cut the strip every"), 400, 4000, s.sliceHeight, 0,
                [&s](double v) { s.sliceHeight = int(v); }, words(" px"));
        root->addWidget(form);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &card);
        buttons->button(QDialogButtonBox::Ok)->setText(words("Export"));
        QObject::connect(buttons, &QDialogButtonBox::accepted, &card, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &card, &QDialog::reject);
        root->addWidget(buttons);
        card.setMinimumWidth(kit::px(320));
        if (card.exec() != QDialog::Accepted)
            return;
        const QString file = c.doc->filePath();
        s.title = file.isEmpty() ? words("Untitled") : QFileInfo(file).completeBaseName();
        const QString suffix = s.epub ? QStringLiteral("epub") : QStringLiteral("cbz");
        const QString folder = Preferences::instance()
                                   ->value(QLatin1String(kWhere), file.isEmpty() ? QDir::homePath() : QFileInfo(file).path())
                                   .toString();
        s.path = QFileDialog::getSaveFileName(c.window, words("Export Comic Book"),
            QDir(folder).filePath(s.title + QLatin1Char('.') + suffix), QStringLiteral("*.") + suffix);
        if (s.path.isEmpty())
            return;
        if (QFileInfo(s.path).suffix().isEmpty())
            s.path += QLatin1Char('.') + suffix;
        Preferences::instance()->setValue(QLatin1String(kWhere), QFileInfo(s.path).path());
        QProgressDialog progress(words("Exporting..."), words("Cancel"), 0, 0, c.window);
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(400);
        int written = 0;
        const QString error = writeBook(c.doc->scene(), s, &written, shownOn(progress));
        const bool stopped = progress.wasCanceled();
        progress.reset();
        if (!error.isEmpty() && !stopped)
            QMessageBox::warning(c.window, words("Export Comic Book"), error);
        else if (error.isEmpty())
            if (auto *main = qobject_cast<MainWindow *>(c.window))
                main->showStatus(words("Exported %1 pictures.").arg(written), 4000);
    }

    void importBook(const AppContext &c)
    {
        const QString path = QFileDialog::getOpenFileName(
            c.window, words("Import Comic Book"), QString(), words("Comic books (*.cbz *.zip)"));
        if (path.isEmpty())
            return;
        QProgressDialog progress(words("Importing..."), words("Cancel"), 0, 0, c.window);
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(400);
        const QString error = readBook(*c.doc, path, nullptr, shownOn(progress));
        const bool stopped = progress.wasCanceled();
        progress.reset();
        if (!error.isEmpty() && !stopped)
            QMessageBox::warning(c.window, words("Import Comic Book"), error);
    }

    // Animations have their own ways out.
    bool hasPages(const AppContext &c) { return c.doc && c.doc->scene().kind != ProjectKind::Animation; }

} // namespace

WP_REGISTER_COMMAND({ "file.exportBook", QT_TRANSLATE_NOOP("wp::Commands", "Export Comic &Book (CBZ, EPUB)..."), "File",
    524, {}, exportBook, hasPages })
WP_REGISTER_COMMAND({ "file.importBook", QT_TRANSLATE_NOOP("wp::Commands", "Comic Book (CBZ)..."), "File/Import", 332,
    {}, importBook, hasPages })

} // namespace wp::comic
