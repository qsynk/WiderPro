#include "app/dialogs/DataPolicyDialog.h"

#include "app/CommandRegistry.h"
#include "app/Preferences.h"
#include "app/Theme.h"
#include "core/BrushLibrary.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QHBoxLayout>
#include <QMainWindow>
#include <QPushButton>
#include <QStandardPaths>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

namespace wp {

namespace {

    QString section(const QString &title, const QString &body)
    {
        return QStringLiteral("<h2>%1</h2>%2").arg(title.toHtmlEscaped(), body);
    }

    QString appDataPath()
    {
        return QDir::toNativeSeparators(
            QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
    }

    QString settingsPath()
    {
        return QDir::toNativeSeparators(Preferences::instance()->settings().fileName());
    }

    QString brushPath()
    {
        return QDir::toNativeSeparators(BrushLibrary::instance()->userFolder());
    }

} // namespace

QString DataPolicyDialog::buildHtml()
{
    const ThemeColors &c = Theme::colors();
    QString html = QStringLiteral(
        "<html><head><style>"
        "body{color:%1;font-size:13px;}"
        "h1{color:%1;font-size:21px;margin-bottom:2px;}"
        "h2{color:%2;font-size:15px;margin-top:18px;margin-bottom:4px;}"
        "p,li{color:%1;line-height:145%;}"
        "li{margin-bottom:4px;}"
        "code{background:%4;color:%1;padding:1px 4px;border-radius:3px;}"
        ".dim{color:%3;}"
        "</style></head><body>")
                       .arg(c.text.name(), c.accent.name(), c.textDim.name(), c.panelAlt.name());

    html += QStringLiteral("<h1>%1</h1><p class='dim'>%2</p>")
                .arg(tr("Local Data & No-Generative-AI Policy"),
                    tr("WiderPro is a strictly local, artist-owned 2D animation studio. Your "
                       "artwork stays local unless you share it or authorize a client."));

    html += section(tr("No Generative AI"),
        QStringLiteral("<ul><li>%1</li><li>%2</li><li>%3</li></ul>")
            .arg(tr("<b>Zero generative AI models:</b> WiderPro does not include, download, run, "
                    "or connect to any generative AI or machine-learning image synthesis service."),
                tr("<b>Optional recording:</b> Window → Training Data stores local recordings only with consent. WiderPro does not train models or upload recordings. An authorized MCP client can read your scene and images and may send them to external services."),
                tr("<b>Deterministic local tools only:</b> Every drawing aid, cleanup filter, "
                   "colour tool, and compositing effect runs deterministically on your CPU.")));

    html += section(tr("Offline-First & Zero Telemetry"),
        QStringLiteral("<ul><li>%1</li><li>%2</li><li>%3</li></ul>")
            .arg(tr("<b>No background network calls:</b> WiderPro does not phone home, check "
                    "remote license servers, or send crash/usage analytics."),
                tr("<b>No account or cloud lock-in:</b> You can run WiderPro completely offline "
                   "forever with full functionality."),
                tr("<b>Open local formats:</b> Projects and studio files are saved locally in "
                   "readable, portable files under your full ownership.")));

    html += section(tr("Where WiderPro Stores Local Data"),
        QStringLiteral("<p>%1</p><ul><li><b>%2:</b> <code>%3</code></li>"
                       "<li><b>%4:</b> <code>%5</code></li>"
                       "<li><b>%6:</b> <code>%7</code></li></ul>"
                       "<p class='dim'>%8</p>")
            .arg(tr("All settings, custom brushes, autosaves, and user data live strictly on "
                    "your local drive:"),
                tr("Preferences file"), settingsPath().toHtmlEscaped(),
                tr("App data folder"), appDataPath().toHtmlEscaped(),
                tr("User brushes folder"), brushPath().toHtmlEscaped(),
                tr("Deleting these folders removes all local WiderPro configuration cleanly.")));

    html += QStringLiteral("</body></html>");
    return html;
}

QString DataPolicyDialog::plainSummary()
{
    return tr("WiderPro Local Data & No-Generative-AI Policy\n"
              "- No generative AI: no bundled or remote generative AI models; your artwork is "
              "not used for training by WiderPro. Optional recordings stay local. Authorized MCP clients can read and share scene data.\n"
              "- Zero telemetry: no analytics, tracking, accounts, or background network "
              "connections.\n"
              "- Local storage only:\n"
              "  Preferences: %1\n"
              "  App Data: %2\n"
              "  User Brushes: %3\n")
        .arg(settingsPath(), appDataPath(), brushPath());
}

DataPolicyDialog::DataPolicyDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Local Data & AI Policy"));
    resize(600, 520);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(8);

    m_browser = new QTextBrowser(this);
    m_browser->setOpenExternalLinks(false);
    m_browser->setFrameShape(QFrame::NoFrame);
    m_browser->setHtml(buildHtml());
    root->addWidget(m_browser, 1);

    auto *footer = new QHBoxLayout;
    auto *openDirBtn = new QPushButton(tr("Open App Data Folder"), this);
    auto *copyBtn = new QPushButton(tr("Copy Summary"), this);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);

    footer->addWidget(openDirBtn);
    footer->addWidget(copyBtn);
    footer->addStretch(1);
    footer->addWidget(buttons);
    root->addLayout(footer);

    connect(openDirBtn, &QPushButton::clicked, this, []() {
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        QDir().mkpath(dir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    });
    connect(copyBtn, &QPushButton::clicked, this, []() {
        if (QClipboard *cb = QApplication::clipboard())
            cb->setText(plainSummary());
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::accept);
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this,
        [this]() { m_browser->setHtml(buildHtml()); });
}

WP_REGISTER_COMMAND({ "help.dataPolicy",
    QT_TRANSLATE_NOOP("wp::Commands", "Local Data && AI Policy..."), "Help", 130, {},
    [](const AppContext &c) {
        DataPolicyDialog dlg(c.window);
        dlg.exec();
    } })

} // namespace wp
