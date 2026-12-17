#include "app/CommandRegistry.h"
#include "app/Theme.h"
#include "app/dialogs/DataPolicyDialog.h"

#include <QTextBrowser>
#include <QtTest>

using namespace wp;

class TstDataPolicy : public QObject {
    Q_OBJECT

private slots:
    void htmlAndPlainSummaryCoverNoAiAndLocalStorage()
    {
        const QString html = DataPolicyDialog::buildHtml();
        QVERIFY(html.contains(QStringLiteral("No Generative AI")));
        QVERIFY(html.contains(QStringLiteral("Zero Telemetry")));
        QVERIFY(html.contains(QStringLiteral("Local Data")));

        const QString plain = DataPolicyDialog::plainSummary();
        QVERIFY(plain.contains(QStringLiteral("No generative AI")));
        QVERIFY(plain.contains(QStringLiteral("Zero telemetry")));
        QVERIFY(plain.contains(QStringLiteral("Local storage only")));
    }

    void dialogRendersAndReactsToThemeChange()
    {
        Theme::apply(QStringLiteral("dark"));
        DataPolicyDialog dlg;
        QVERIFY(dlg.browser() != nullptr);
        const QString darkHtml = dlg.browser()->toHtml();
        QVERIFY(!darkHtml.isEmpty());

        Theme::apply(QStringLiteral("light"));
        const QString lightHtml = dlg.browser()->toHtml();
        QVERIFY(lightHtml != darkHtml);

        Theme::apply(QStringLiteral("dark"));
    }

    void commandRegistered()
    {
        bool found = false;
        for (const CommandInfo &cmd : CommandRegistry::commands()) {
            if (cmd.id == QLatin1String("help.dataPolicy")) {
                found = true;
                QCOMPARE(cmd.menu, QStringLiteral("Help"));
                QCOMPARE(cmd.order, 130);
                QVERIFY(bool(cmd.run));
            }
        }
        QVERIFY(found);
    }
};

QTEST_MAIN(TstDataPolicy)
#include "tst_data_policy.moc"
