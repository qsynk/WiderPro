// Studio spec checker dialog ("Scene > Studio Spec Check...") and the check-before-export gate.

#include "app/CommandRegistry.h"
#include "app/Preferences.h"
#include "core/Document.h"
#include "io/spec/SpecCheck.h"
#include "io/spec/SpecCheckDialog.h"
#include "tools/inkpaint/FillOps.h"

#include <QFutureWatcher>
#include <QtConcurrent>
#include <memory>

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMainWindow>
#include <QPushButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace wp {

namespace {

const QString kPrefEnabled = QStringLiteral("spec/checkBeforeExport");
const QString kPrefPreset = QStringLiteral("spec/preset");

class SpecCheckDialog : public QDialog {
    Q_OBJECT

public:
    SpecCheckDialog(Document *doc, bool gate, QWidget *parent)
        : QDialog(parent)
        , m_doc(doc)
        , m_gate(gate)
    {
        setWindowTitle(tr("Studio Spec Check"));
        resize(760, 460);
        Preferences *prefs = Preferences::instance();
        m_presets = io::loadSpecPresets();

        auto *root = new QVBoxLayout(this);
        auto *top = new QHBoxLayout;
        top->addWidget(new QLabel(tr("Spec"), this));
        m_combo = new QComboBox(this);
        int current = 0;
        const QString saved = prefs->value(kPrefPreset).toString();
        for (int i = 0; i < m_presets.size(); ++i) {
            m_combo->addItem(m_presets[i].name);
            m_combo->setItemData(i, m_presets[i].description, Qt::ToolTipRole);
            if (m_presets[i].name == saved)
                current = i;
        }
        m_combo->setCurrentIndex(current);
        top->addWidget(m_combo, 1);
        auto *check = new QPushButton(tr("Check"), this);
        auto *folder = new QPushButton(tr("Presets Folder..."), this);
        folder->setToolTip(tr("The presets are JSON files: edit them or add your own."));
        top->addWidget(check);
        top->addWidget(folder);
        root->addLayout(top);

        m_summary = new QLabel(this);
        m_summary->setProperty("dim", true);
        root->addWidget(m_summary);

        m_tree = new QTreeWidget(this);
        m_tree->setColumnCount(3);
        m_tree->setHeaderLabels({ tr("Severity"), tr("Problem"), QString() });
        m_tree->setRootIsDecorated(false);
        m_tree->setUniformRowHeights(true);
        m_tree->header()->setSectionResizeMode(1, QHeaderView::Stretch);
        root->addWidget(m_tree, 1);

        m_enable = new QCheckBox(tr("Run this check before exporting and before review packages"), this);
        m_enable->setChecked(prefs->value(kPrefEnabled, false).toBool());
        root->addWidget(m_enable);

        auto *buttons = new QDialogButtonBox(this);
        if (gate) {
            buttons->addButton(tr("Continue Anyway"), QDialogButtonBox::AcceptRole);
            buttons->addButton(QDialogButtonBox::Cancel);
        } else {
            buttons->addButton(QDialogButtonBox::Close);
        }
        root->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(check, &QPushButton::clicked, this, [this]() { run(); });
        connect(m_combo, &QComboBox::currentIndexChanged, this, [this]() { run(); });
        connect(folder, &QPushButton::clicked, this, []() {
            QDir().mkpath(io::specPresetDirectory());
            QDesktopServices::openUrl(QUrl::fromLocalFile(io::specPresetDirectory()));
        });
        connect(m_enable, &QCheckBox::toggled, this,
            [](bool on) { Preferences::instance()->setValue(kPrefEnabled, on); });
        run();
    }

    int violationCount() const { return m_count; }

private:
    void run()
    {
        m_tree->clear();
        m_count = 0;
        const int i = m_combo->currentIndex();
        if (i < 0 || i >= m_presets.size()) {
            m_summary->setText(tr("No spec presets found."));
            return;
        }
        Preferences::instance()->setValue(kPrefPreset, m_presets[i].name);
        // The check runs on a worker from a snapshot; a newer run or an edit drops older results.
        const int generation = ++m_generation;
        m_summary->setText(tr("Checking..."));
        const std::shared_ptr<Scene> snap = fillops::snapshotScene(m_doc->scene());
        const io::SpecPreset preset = m_presets[i];
        auto *watcher = new QFutureWatcher<QVector<io::SpecViolation>>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, generation]() {
            const QVector<io::SpecViolation> v = watcher->result();
            watcher->deleteLater();
            if (generation == m_generation)
                showResult(v);
        });
        watcher->setFuture(QtConcurrent::run([snap, preset]() { return io::checkSpec(*snap, preset); }));
    }

    void showResult(const QVector<io::SpecViolation> &v)
    {
        m_tree->clear();
        m_count = int(v.size());
        if (m_gate && v.isEmpty()) {
            accept();
            return;
        }
        int errors = 0;
        for (const io::SpecViolation &x : v) {
            if (x.severity == io::SpecSeverity::Error)
                ++errors;
            auto *item = new QTreeWidgetItem(
                { x.severity == io::SpecSeverity::Error ? tr("Error") : tr("Warning"), x.message,
                    QString() });
            item->setToolTip(1, x.message);
            m_tree->addTopLevelItem(item);
            auto *go = new QPushButton(tr("Go to"), m_tree);
            go->setEnabled(x.layer != 0 || x.frame >= 0);
            connect(go, &QPushButton::clicked, this, [this, x]() { goTo(x); });
            m_tree->setItemWidget(item, 2, go);
        }
        m_tree->resizeColumnToContents(0);
        m_tree->resizeColumnToContents(2);
        m_summary->setText(v.isEmpty() ? tr("The cut meets this spec.")
                                       : tr("%1 problems (%2 errors, %3 warnings)")
                                             .arg(v.size())
                                             .arg(errors)
                                             .arg(v.size() - errors));
    }

    void goTo(const io::SpecViolation &v)
    {
        if (v.layer && m_doc->layer(v.layer))
            m_doc->setCurrentLayer(v.layer);
        if (v.frame >= 0)
            m_doc->setCurrentFrame(std::clamp(v.frame, 0, std::max(0, m_doc->scene().frameCount - 1)));
    }

    Document *m_doc;
    bool m_gate = false;
    int m_generation = 0;
    QVector<io::SpecPreset> m_presets;
    QComboBox *m_combo = nullptr;
    QLabel *m_summary = nullptr;
    QTreeWidget *m_tree = nullptr;
    QCheckBox *m_enable = nullptr;
    int m_count = 0;
};

} // namespace

bool specGateAllows(Document *doc, QWidget *parent)
{
    if (!doc || !Preferences::instance()->value(kPrefEnabled, false).toBool())
        return true;
    if (io::loadSpecPresets().isEmpty())
        return true;
    // Gate mode: the dialog checks off the UI thread and closes itself when the cut is clean.
    SpecCheckDialog dlg(doc, true, parent);
    return dlg.exec() == QDialog::Accepted;
}

WP_REGISTER_COMMAND({ "scene.specCheck",
    QT_TRANSLATE_NOOP("wp::Commands", "Studio Spec &Check..."), "Scene", 900, {},
    [](const AppContext &ctx) {
        if (!ctx.doc)
            return;
        SpecCheckDialog dlg(ctx.doc, false, ctx.window);
        dlg.exec();
    },
    {}, {}, "actions/check" })

} // namespace wp

#include "SpecCheckCommands.moc"
