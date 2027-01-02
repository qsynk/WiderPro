#include "TestSupport.h"

#include "app/Preferences.h"
#include "core/Symbols.h"
#include "panels/library/BuiltinSymbols.h"
#include "panels/library/LibraryPanel.h"
#include "panels/library/LibraryStore.h"
#include "render/Renderer.h"

#include <QListWidget>
#include <QMimeData>
#include <QTemporaryDir>
#include <QUrl>
#include <QtTest>

using namespace wp;

namespace {

int darkPixels(const QImage &img)
{
    int n = 0;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x)
            n += qGray(img.pixel(x, y)) < 235 && qAlpha(img.pixel(x, y)) > 40;
    return n;
}

library::Entry builtin(const QString &id)
{
    library::Entry e;
    e.kind = library::Entry::Kind::Builtin;
    e.builtin = id;
    e.name = builtinsymbols::title(id);
    return e;
}

} // namespace

class TestLibrary : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void builtInSymbolsDrawAndMove();
    void mouthShapesHaveTheirNames();
    void placingAddsTheSymbolOnce();
    void keptOnTheComputerAndUsedElsewhere();
    void draggedToAnotherProject();
    void panelListsSearchesAndFavourites();
    void aDoubleClickPlacesOne();

private:
    QTemporaryDir m_dir;
};

void TestLibrary::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName(QStringLiteral("widerpro-test"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_library"));
    QSettings().clear();
    Preferences::instance()->setLibraryFolder(m_dir.path());
}

void TestLibrary::builtInSymbolsDrawAndMove()
{
    QCOMPARE(builtinsymbols::ids().size(), 7);
    for (const QString &id : builtinsymbols::ids()) {
        const auto sym = builtinsymbols::make(id);
        QVERIFY2(sym.get(), qPrintable(id));
        QVERIFY(sym->frameCount > 1);
        QVERIFY(!builtinsymbols::title(id).isEmpty());
        QVector<QImage> seen;
        for (int f = 0; f < sym->frameCount; ++f) {
            const QImage img = symbols::picture(*sym, *sym, f, QSize(240, 180), Qt::white);
            QVERIFY2(darkPixels(img) > 20 || id == QLatin1String("dust") || id == QLatin1String("sparkle"),
                qPrintable(id + QString::number(f)));
            if (!seen.contains(img))
                seen << img;
        }
        QVERIFY2(seen.size() > 1, qPrintable(id));
    }
}

void TestLibrary::mouthShapesHaveTheirNames()
{
    const auto sym = builtinsymbols::make(QStringLiteral("mouths"));
    QCOMPARE(sym->frameCount, 6);
    const Layer *l = sym->root->children.front().get();
    const QStringList names { "closed", "small", "open", "wide", "round", "teeth" };
    for (int i = 0; i < 6; ++i)
        QCOMPARE(l->cellNotes.value(i), names[i]);
}

void TestLibrary::placingAddsTheSymbolOnce()
{
    Document doc;
    QString error;
    Layer *first = library::put(doc, builtin(QStringLiteral("blink")), nullptr, &error);
    QVERIFY2(first, qPrintable(error));
    const QPointF at(200, 100);
    Layer *second = library::put(doc, builtin(QStringLiteral("blink")), &at);
    QVERIFY(second);
    QCOMPARE(symbols::all(doc.scene()).size(), 1);
    QCOMPARE(symbols::uses(doc.scene(), first->instance.symbol), 2);
    const QImage img = Renderer::renderFrame(doc.scene(), 0, 0.5);
    QVERIFY(darkPixels(img.copy(480 - 60, 270 - 30, 120, 60)) > 20); // In the middle
    QVERIFY(darkPixels(img.copy(580 - 60, 320 - 30, 120, 60)) > 20); // Where it was dropped
    // One undo step takes the instance away, and the symbol when it came with it.
    doc.undoStack()->undo();
    doc.undoStack()->undo();
    QVERIFY(symbols::all(doc.scene()).isEmpty());
}

void TestLibrary::keptOnTheComputerAndUsedElsewhere()
{
    Document doc;
    Layer *made = library::put(doc, builtin(QStringLiteral("sparkle")));
    QString error;
    const QString file = library::keep(doc.scene(), made->instance.symbol, m_dir.path(), &error);
    QVERIFY2(!file.isEmpty(), qPrintable(error));
    const auto entries = library::computerEntries(m_dir.path(), m_dir.path());
    const auto found = std::find_if(entries.begin(), entries.end(),
        [](const library::Entry &e) { return e.kind == library::Entry::Kind::SymbolFile; });
    QVERIFY(found != entries.end());
    Document other;
    QVERIFY(library::put(other, *found));
    QCOMPARE(symbols::all(other.scene()).first()->timelineName, builtinsymbols::title(QStringLiteral("sparkle")));
    QFile::remove(file);
}

void TestLibrary::draggedToAnotherProject()
{
    Document doc;
    Layer *made = library::put(doc, builtin(QStringLiteral("rain")));
    library::Entry e = library::projectEntries(doc.scene(), QString()).first();
    const std::unique_ptr<QMimeData> mime(library::dragData(doc.scene(), e));
    QVERIFY(library::takesDrag(mime.get()));
    Document other;
    Layer *there = library::drop(other, mime.get(), QPointF(0, 0));
    QVERIFY(there);
    QCOMPARE(symbols::all(other.scene()).size(), 1);
    // In its own project a drop only places another one.
    QVERIFY(library::drop(doc, mime.get(), QPointF(40, 0)));
    QCOMPARE(symbols::all(doc.scene()).size(), 1);
    QCOMPARE(symbols::uses(doc.scene(), made->instance.symbol), 2);
}

void TestLibrary::panelListsSearchesAndFavourites()
{
    Document doc;
    Layer *blink = library::put(doc, builtin(QStringLiteral("blink")));
    Layer *rain = library::put(doc, builtin(QStringLiteral("rain")));
    LibraryPanel panel(&doc);
    const QString eyes = builtinsymbols::title(QStringLiteral("blink"));
    const QString drops = builtinsymbols::title(QStringLiteral("rain"));
    QCOMPARE(panel.names(), QStringList({ eyes, drops }));
    symbols::setFolder(doc, rain->instance.symbol, QStringLiteral("Weather"));
    panel.refresh();
    QCOMPARE(panel.names(), QStringList({ QStringLiteral("Weather"), eyes }));
    panel.openFolder(QStringLiteral("Weather"));
    QCOMPARE(panel.names(), QStringList({ drops }));
    panel.openFolder(QString());
    library::setFavourite(library::projectEntries(doc.scene(), QStringLiteral("Weather")).first().key(), true);
    QVERIFY(library::isFavourite(QStringLiteral("symbol:%1").arg(rain->instance.symbol, 0, 16)));
    symbols::rename(doc, blink->instance.symbol, QStringLiteral("Eyes"));
    panel.refresh();
    QCOMPARE(panel.names(), QStringList({ QStringLiteral("Weather"), QStringLiteral("Eyes") }));
    panel.showTab(QStringLiteral("computer"));
    QVERIFY(panel.names().contains(QStringLiteral("Built in")));
    panel.openFolder(library::builtinFolder());
    QCOMPARE(panel.names().size(), 7);
}

void TestLibrary::aDoubleClickPlacesOne()
{
    Document doc;
    Layer *first = library::put(doc, builtin(QStringLiteral("blink")));
    const Uid id = first->instance.symbol;
    LibraryPanel panel(&doc);
    panel.resize(300, 500);
    panel.show();
    QApplication::processEvents();
    auto *list = panel.findChild<QListWidget *>();
    QVERIFY(list && list->count() == 1);
    const QPoint at = list->visualItemRect(list->item(0)).center();
    QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, at);
    QTest::mouseDClick(list->viewport(), Qt::LeftButton, {}, at);
    QCOMPARE(symbols::uses(doc.scene(), id), 2);
    QTest::keyClick(list, Qt::Key_Return);
    QCOMPARE(symbols::uses(doc.scene(), id), 3);
}

QTEST_MAIN(TestLibrary)
#include "tst_library.moc"
