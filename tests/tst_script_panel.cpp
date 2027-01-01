#include "TestSupport.h"
#include "core/Scene.h"
#include "io/ProjectIO.h"
#include "lettering/Lettering.h"
#include "lettering/ScriptPanel.h"
#include "lettering/Styles.h"
#include "tools/inkpaint/TextTool.h"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

using namespace wp;
using namespace wp::lettering;

namespace {

// A balloon on the current page; its id.
QString add(Document &doc, const QString &text, const QPointF &at)
{
    Balloon b = plainLook();
    b.id = newId();
    b.text = text;
    b.size = { 200, 120 };
    const Uid layer = useLetteringLayer(doc, nullptr);
    QString name = doc.layer(layer)->drawingNameAt(doc.currentFrame());
    if (name.isEmpty())
        name = doc.createDrawing(layer, doc.currentFrame());
    Drawing d = *doc.layer(layer)->findDrawing(name);
    put(d.layer(ArtLayer::Line), b, QTransform::fromTranslate(at.x(), at.y()));
    doc.setDrawing(layer, d, "Balloon");
    return b.id;
}

QStringList texts(const Document &doc)
{
    QStringList out;
    const auto all = lines(doc, true);
    for (const Line &line : all)
        out << line.text;
    return out;
}

} // namespace

class TestScriptPanel : public QObject {
    Q_OBJECT
private slots:
    void readingOrderAcrossPages()
    {
        Document doc;
        add(doc, "third", { 0, 300 });
        add(doc, "second", { 250, -200 });
        add(doc, "first", { -250, -190 });
        QVERIFY(doc.addPage(0));
        add(doc, "fourth, \"quoted\",\nand on two lines", {});
        const auto all = lines(doc, true);
        QCOMPARE(all.size(), 4);
        QCOMPARE(texts(doc).mid(0, 3), QStringList({ "first", "second", "third" }));
        QCOMPARE(all[3].page, 1);
        QCOMPARE(lines(doc, false).size(), 1);
    }

    void translatedByTableAndBack()
    {
        Document doc;
        wptest::useVectorArt(doc);
        add(doc, "Hello", { 0, -200 });
        TextTool text;
        text.setContext(&doc, nullptr, nullptr);
        QVERIFY(text.commitText("A sign, \"here\"", { 0, 300 }));
        QVERIFY(doc.addPage(0));
        add(doc, "Goodbye\nfor now", {});
        QVERIFY(doc.goToPage(0));

        QTemporaryDir tmp;
        ScriptPanel panel(AppContext { &doc, nullptr, nullptr, nullptr, nullptr });
        panel.setAllPages(true);
        QCOMPARE(panel.shown().size(), 3);
        const QString csv = tmp.filePath("words.csv");
        QVERIFY(panel.exportTo(csv));
        // Saved and opened again, the ids still fit.
        const QString project = tmp.filePath("words.wpro");
        QVERIFY(io::saveScene(doc.scene(), project));
        auto scene = io::loadScene(project);
        QVERIFY(scene);
        doc.resetScene(std::move(scene));
        QFile file(csv);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QString table = QString::fromUtf8(file.readAll());
        file.close();
        const QString korean = QString::fromUtf8("\xec\x95\x88\xeb\x85\x95");
        table.replace("Hello", korean);
        table.replace("for now", "until later");
        table.replace("A sign", "A notice");
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(table.toUtf8());
        file.close();

        const QStringList before = texts(doc);
        const int steps = doc.undoStack()->count();
        QVERIFY(panel.importFrom(csv));
        const QStringList after { korean, "A notice, \"here\"", "Goodbye\nuntil later" };
        QCOMPARE(texts(doc), after);
        QCOMPARE(doc.undoStack()->count(), steps + 1);
        QCOMPARE(doc.currentPage(), 0);
        doc.undoStack()->undo();
        QCOMPARE(texts(doc), before);
        doc.undoStack()->redo();
        QCOMPARE(texts(doc), after);

        // JSON, and a table that has nothing to do with it.
        const QString json = tmp.filePath("words.json");
        QVERIFY(panel.exportTo(json));
        QString why;
        const auto changes = readChanges([&]() {
            QFile f(json);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        }(), &why);
        QCOMPARE(changes.size(), 3);
        QCOMPARE(changes.first().text, korean);
        QVERIFY(readChanges("a,b\n1,2\n", &why).isEmpty());
        QVERIFY(!why.isEmpty());
    }

    void centredWordsStayCentred()
    {
        // Captions of slides are centred text of the text tool.
        Document doc;
        wptest::useVectorArt(doc);
        TextTool text;
        text.setContext(&doc, nullptr, nullptr);
        text.settings().align = 1;
        QVERIFY(text.commitText("Caption", { 100, 0 }));
        const auto middle = [&doc]() { return lines(doc, true).first().box.center().x(); };
        const double before = middle();
        ScriptPanel panel(AppContext { &doc, nullptr, nullptr, nullptr, nullptr });
        panel.refresh();
        panel.setText(0, "A much longer caption than before");
        QVERIFY(std::abs(middle() - before) < 3);
    }

    void searchReplaceAndEditInTheList()
    {
        Document doc;
        add(doc, "The old mill", { 0, -200 });
        add(doc, "Nobody goes to the old one", { 0, 200 });
        ScriptPanel panel(AppContext { &doc, nullptr, nullptr, nullptr, nullptr });
        panel.refresh();
        panel.setSearch("mill");
        QCOMPARE(panel.shown().size(), 1);
        panel.setSearch("old");
        QCOMPARE(panel.shown().size(), 2);
        const int steps = doc.undoStack()->count();
        panel.replaceAll("new");
        QCOMPARE(texts(doc), QStringList({ "The new mill", "Nobody goes to the new one" }));
        QCOMPARE(doc.undoStack()->count(), steps + 1);
        panel.setSearch({});
        panel.setText(0, "The mill");
        QCOMPARE(texts(doc).first(), QString("The mill"));
        QCOMPARE(doc.undoStack()->count(), steps + 2);
    }
};
QTEST_MAIN(TestScriptPanel)
#include "tst_script_panel.moc"
