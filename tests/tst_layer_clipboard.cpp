#include "TestSupport.h"

#include "app/tabs/LayerClipboard.h"
#include "core/Symbols.h"
#include "panels/library/BuiltinSymbols.h"
#include "panels/library/LibraryStore.h"
#include "render/Renderer.h"

#include <QtTest>

using namespace wp;

namespace {

library::Entry blink()
{
    library::Entry e;
    e.kind = library::Entry::Kind::Builtin;
    e.builtin = QStringLiteral("blink");
    return e;
}

} // namespace

class TestLayerClipboard : public QObject {
    Q_OBJECT

private slots:
    void aLayerAndItsSymbolGoToAnotherProject();
    void aSymbolIsNotPastedIntoItself();
    void rubbishIsRefused();
};

void TestLayerClipboard::aLayerAndItsSymbolGoToAnotherProject()
{
    Document from;
    Layer *eyes = library::put(from, blink());
    QVERIFY(eyes);
    const QImage seen = Renderer::renderFrame(from.scene(), 0, 0.25);
    const QByteArray bytes = layerclipboard::copy(from, { eyes->uid });
    QVERIFY(!bytes.isEmpty());

    Document to;
    const int layers = int(to.scene().layersInOrder().size());
    QString why;
    const QVector<Uid> made = layerclipboard::paste(to, bytes, &why);
    QVERIFY2(made.size() == 1, qPrintable(why));
    QCOMPARE(symbols::all(to.scene()).size(), 1);
    QCOMPARE(Renderer::renderFrame(to.scene(), 0, 0.25), seen);
    // Again: another layer, the same symbol.
    QCOMPARE(layerclipboard::paste(to, bytes).size(), 1);
    QCOMPARE(symbols::all(to.scene()).size(), 1);
    to.undoStack()->undo();
    to.undoStack()->undo();
    QCOMPARE(to.scene().layersInOrder().size(), layers);
    QVERIFY(symbols::all(to.scene()).isEmpty());
}

void TestLayerClipboard::aSymbolIsNotPastedIntoItself()
{
    Document doc;
    Layer *eyes = library::put(doc, blink());
    const QByteArray bytes = layerclipboard::copy(doc, { eyes->uid });
    const QString name = symbols::all(doc.scene()).first()->timelineName;
    QVERIFY(doc.switchTimeline(name));
    QString why;
    QVERIFY(layerclipboard::paste(doc, bytes, &why).isEmpty());
    QVERIFY(!why.isEmpty());
}

void TestLayerClipboard::rubbishIsRefused()
{
    Document doc;
    QString why;
    QVERIFY(layerclipboard::paste(doc, "not layers", &why).isEmpty());
    QVERIFY(!why.isEmpty());
    QVERIFY(layerclipboard::copy(doc, {}).isEmpty());
    QCOMPARE(doc.undoStack()->count(), 0);
}

QTEST_MAIN(TestLayerClipboard)
#include "tst_layer_clipboard.moc"
