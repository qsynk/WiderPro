#include "app/shell/ToolStrip.h"
#include "core/Document.h"
#include "tools/Tool.h"
#include "tools/ToolManager.h"
#include "widgets/kit/Kit.h"

#include <QSignalSpy>
#include <QTest>

using namespace wp;

class TestToolCard : public QObject {
    Q_OBJECT

private slots:
    void unfoldingMoreMakesTheCardTaller()
    {
        Document doc;
        ToolManager tools(&doc, nullptr);
        tools.setCurrentTool(QStringLiteral("line"));
        ToolOptionsView view(&tools);
        kit::Section *more = view.findChild<kit::Section *>();
        QVERIFY(more);
        more->setFolded(true);
        QCoreApplication::processEvents();
        const int folded = view.sizeHint().height();
        QSignalSpy changed(&view, &ToolOptionsView::contentChanged);
        more->setFolded(false);
        QTRY_VERIFY(changed.count() > 0); // The card is told to take its new height
        QVERIFY(view.sizeHint().height() > folded + 2 * kit::rowHeight());
        more->setFolded(true);
    }

    void optionsFitANarrowPanel()
    {
        Document doc;
        ToolManager tools(&doc, nullptr);
        QStringList wide;
        for (const char *id : { "brush", "pencil", "eraser", "paint", "gradient", "line", "curve",
                 "rectangle", "ellipse", "polygon", "polyline", "focuslines", "speedlines" }) {
            tools.setCurrentTool(QString::fromLatin1(id));
            QScopedPointer<QWidget> form(tools.currentTool()->createOptionsWidget(nullptr));
            const int width = form->minimumSizeHint().width();
            if (width > kit::px(230))
                wide << QStringLiteral("%1 %2").arg(QLatin1String(id)).arg(width);
        }
        QVERIFY2(wide.isEmpty(), qPrintable(wide.join(QStringLiteral(", "))));
    }
};

QTEST_MAIN(TestToolCard)
#include "tst_tool_card.moc"
