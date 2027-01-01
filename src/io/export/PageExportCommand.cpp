// "Export Strip...": the card with the choices, and the export running beside
// the drawing with its progress at the top.

#include "io/export/PageExportCommand.h"
#include "io/export/PageExport.h"

#include "app/Preferences.h"
#include "app/StatusTask.h"
#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "core/Pages.h"
#include "panels/PanelRegistry.h"
#include "widgets/OptionsForm.h"
#include "widgets/kit/Kit.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QThread>
#include <QVBoxLayout>

namespace wp {

namespace {

    const char *const kWhere = "export/stripFolder";

    // Sizes readers' sites commonly ask for: the height of one picture.
    const int kHeights[] = { 1280, 1600, 2048, 2400 };

    void run(const AppContext &ctx, const io::StripSettings &settings, QVector<std::shared_ptr<Scene>> pages)
    {
        auto cancel = std::make_shared<std::atomic<bool>>(false);
        auto *main = ctx.window;
        auto *task = new StatusTask(main, QObject::tr("Exporting strip"), [cancel] { *cancel = true; });
        auto result = std::make_shared<io::StripResult>();
        const QPointer<StatusTask> shown(task);
        QThread *thread = QThread::create([=]() {
            *result = io::exportStrip(pages, settings, *cancel, [shown](int done, int total) {
                if (shown)
                    QMetaObject::invokeMethod(shown.data(), [shown, done, total] {
                        if (shown)
                            shown->setProgress(done, total);
                    });
            });
        });
        thread->setParent(main);
        QObject::connect(thread, &QThread::finished, main, [=]() {
            if (shown) {
                shown->finish(result->ok ? QObject::tr("Exported %n file(s)", nullptr, int(result->files.size()))
                        : result->cancelled ? QObject::tr("Export cancelled")
                                            : QObject::tr("Export failed"));
            }
            if (!result->ok && !result->cancelled)
                QMessageBox::warning(main, QObject::tr("Export Strip"), result->error);
            thread->deleteLater();
        });
        // Do not leave the program while a file is half written.
        QObject::connect(main, &QObject::destroyed, thread, [cancel] { *cancel = true; }, Qt::DirectConnection);
        thread->start(QThread::LowPriority);
    }

} // namespace

// The card; also used by tests. Fills `settings` when accepted.
class StripExportCard : public QDialog {
    Q_DECLARE_TR_FUNCTIONS(wp::StripExportCard)

public:
    StripExportCard(const QString &folder, const QString &name, QWidget *parent)
        : QDialog(parent)
    {
        setWindowTitle(tr("Export Strip"));
        auto *root = new QVBoxLayout(this);
        auto *form = new OptionsForm(this);
        form->addButtonRow(tr("Format"), { tr("PNG"), tr("JPEG"), tr("PDF") }, 0, [this](int i) {
            m_settings.format = io::StripSettings::Format(i);
            update();
        });
        QStringList heights;
        for (int h : kHeights)
            heights << tr("%1 px high").arg(h);
        heights << tr("Own height") << tr("One long picture");
        form->addCombo(tr("Pictures"), heights, 0, [this](int i) {
            m_choice = i;
            update();
        });
        m_own = form->addSlider(tr("Height"), 200, 8000, 1280, 0, [this](double v) { m_ownHeight = qRound(v); },
            tr(" px"));
        m_quality = form->addSlider(tr("Quality"), 40, 100, m_settings.quality, 0,
            [this](double v) { m_settings.quality = qRound(v); }, tr(" %"));
        form->addCombo(tr("Size"), { tr("50 %"), tr("100 %"), tr("150 %"), tr("200 %") }, 1, [this](int i) {
            const double scales[] = { 0.5, 1.0, 1.5, 2.0 };
            m_settings.scale = scales[std::clamp(i, 0, 3)];
        });
        m_quiet = form->addCheck(tr("Do not cut through drawings"), true, [this](bool on) {
            m_settings.quietCuts = on;
            update();
        });
        m_tolerance = form->addSlider(tr("May be shorter by"), 20, 640, m_settings.tolerance, 0,
            [this](double v) { m_settings.tolerance = qRound(v); }, tr(" px"));
        root->addWidget(form);

        auto *row = new QHBoxLayout;
        m_path = new QLineEdit(QDir(folder).filePath(name), this);
        auto *browse = new kit::IconButton(QStringLiteral("actions/folder"), tr("Choose where"), this);
        connect(browse, &QToolButton::clicked, this, [this] {
            const QString chosen = QFileDialog::getSaveFileName(this, tr("Export Strip"), m_path->text());
            if (!chosen.isEmpty())
                m_path->setText(chosen);
        });
        row->addWidget(m_path, 1);
        row->addWidget(browse);
        root->addLayout(row);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        buttons->button(QDialogButtonBox::Ok)->setText(tr("Export"));
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        root->addWidget(buttons);
        setMinimumWidth(kit::px(360));
        update();
    }

    io::StripSettings settings() const
    {
        io::StripSettings s = m_settings;
        s.sliceHeight = m_choice < 4 ? kHeights[m_choice] : m_choice == 4 ? m_ownHeight : 0;
        const QString suffix = s.format == io::StripSettings::Format::Jpeg ? QStringLiteral("jpg")
            : s.format == io::StripSettings::Format::Pdf                  ? QStringLiteral("pdf")
                                                                           : QStringLiteral("png");
        const QFileInfo info(m_path->text());
        s.path = info.dir().filePath(info.completeBaseName() + QLatin1Char('.') + suffix);
        return s;
    }

private:
    void update()
    {
        // Only what has an effect can be used.
        setUsable(m_own, m_choice == 4);
        setUsable(m_quality, m_settings.format == io::StripSettings::Format::Jpeg);
        setUsable(m_quiet, m_choice != 5);
        setUsable(m_tolerance, m_choice != 5 && m_settings.quietCuts);
    }
    static void setUsable(QWidget *w, bool on) { w->setEnabled(on); }

    io::StripSettings m_settings;
    int m_choice = 0;
    int m_ownHeight = 1280;
    QWidget *m_own, *m_quality, *m_quiet, *m_tolerance;
    QLineEdit *m_path;
};

namespace {

    void exportStripCommand(const AppContext &ctx, const QVector<int> &which)
    {
        if (!ctx.doc || !ctx.window)
            return;
        const Scene &scene = ctx.doc->scene();
        const QString file = ctx.doc->filePath();
        const QString folder = Preferences::instance()
                                   ->value(QLatin1String(kWhere), file.isEmpty() ? QDir::homePath() : QFileInfo(file).path())
                                   .toString();
        const QString name = (file.isEmpty() ? QStringLiteral("strip") : QFileInfo(file).completeBaseName())
            + QStringLiteral(".png");
        StripExportCard card(folder, name, ctx.window);
        if (card.exec() != QDialog::Accepted)
            return;
        const io::StripSettings settings = card.settings();
        Preferences::instance()->setValue(QLatin1String(kWhere), QFileInfo(settings.path).path());
        run(ctx, settings, io::snapshotPages(scene, which));
    }

} // namespace

void exportStripOf(const AppContext &ctx, const QVector<int> &which) { exportStripCommand(ctx, which); }

WP_REGISTER_COMMAND({ "file.exportStrip", QT_TRANSLATE_NOOP("wp::Commands", "Export &Strip..."), "File", 522, {},
    [](const AppContext &ctx) { exportStripCommand(ctx, {}); },
    [](const AppContext &ctx) { return ctx.doc && ctx.doc->scene().kind == ProjectKind::Webtoon; }, {},
    "actions/export" })

} // namespace wp
