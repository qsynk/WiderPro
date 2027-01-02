#include "app/CommandRegistry.h"
#include "app/PlaybackController.h"
#include "core/Document.h"
#include "tools/Tool.h"
#include "tools/ToolManager.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace wp {
namespace {
    void manageTimelines(const AppContext &ctx)
    {
        if (!ctx.doc)
            return;
        if (ctx.playback)
            ctx.playback->stop();
        if (ctx.tools && ctx.tools->currentTool())
            ctx.tools->currentTool()->cancel();
        Document &doc = *ctx.doc;
        QDialog dlg(ctx.window);
        dlg.setWindowTitle(QObject::tr("Timelines"));
        auto *layout = new QVBoxLayout(&dlg);
        auto *help = new QLabel(
            QObject::tr("Each timeline has its own artwork, camera and timing. "
                        "Saving includes every timeline. Export uses the active one."));
        help->setWordWrap(true);
        layout->addWidget(help);
        auto *list = new QListWidget;
        list->setMinimumSize(410, 180);
        layout->addWidget(list);
        auto *actions = new QHBoxLayout;
        layout->addLayout(actions);
        auto button = [&](const QString &name) {
            auto *b = new QPushButton(name);
            b->setAutoDefault(false);
            actions->addWidget(b);
            return b;
        };
        auto *create = button(QObject::tr("New…"));
        auto *duplicate = button(QObject::tr("Duplicate Active…"));
        auto *rename = button(QObject::tr("Rename Active…"));
        auto *remove = button(QObject::tr("Delete…"));
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
        auto *activate
            = buttons->addButton(QObject::tr("Switch Timeline"), QDialogButtonBox::ActionRole);
        layout->addWidget(buttons);
        auto refresh = [&] {
            list->clear();
            auto add = [&](const Scene &s, bool active) {
                auto *i = new QListWidgetItem(QObject::tr("%1    ·    %2 frames at %3 fps")
                                                  .arg(s.timelineName)
                                                  .arg(s.frameCount)
                                                  .arg(s.fps),
                    list);
                i->setData(Qt::UserRole, s.timelineName);
                if (active) {
                    i->setText(QObject::tr("%1    (active)").arg(i->text()));
                    auto font = i->font();
                    font.setBold(true);
                    i->setFont(font);
                }
            };
            add(doc.scene(), true);
            for (const auto &[key, s] : doc.scene().otherTimelines)
                if (!s->symbol)
                    add(*s, false);
            list->setCurrentRow(0);
        };
        QObject::connect(list, &QListWidget::currentRowChanged, &dlg, [&](int row) {
            activate->setEnabled(row > 0);
            remove->setEnabled(row > 0);
        });
        auto selected = [&] { return list->currentItem()->data(Qt::UserRole).toString(); };
        auto switchTo = [&] {
            if (list->currentRow() > 0 && doc.switchTimeline(selected()))
                dlg.accept();
        };
        QObject::connect(activate, &QPushButton::clicked, &dlg, switchTo);
        QObject::connect(list, &QListWidget::itemDoubleClicked, &dlg, switchTo);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        for (auto *b : { create, duplicate, rename }) {
            QObject::connect(b, &QPushButton::clicked, &dlg, [&, b] {
                const auto original = doc.scene().timelineName;
                bool ok = false;
                const auto name
                    = QInputDialog::getText(&dlg, b->text(), QObject::tr("Timeline name"),
                        QLineEdit::Normal, b == rename ? original : QString(), &ok)
                          .trimmed();
                if (!ok || (b == rename && name == original))
                    return;
                if (b == rename ? doc.renameTimeline(name) : doc.addTimeline(name, b == duplicate))
                    refresh();
                else
                    QMessageBox::information(&dlg, dlg.windowTitle(),
                        QObject::tr("Choose a unique name of 1 to 128 characters."));
            });
        }
        QObject::connect(remove, &QPushButton::clicked, &dlg, [&] {
            if (list->currentRow() <= 0)
                return;
            const auto name = selected();
            if (QMessageBox::question(&dlg, dlg.windowTitle(),
                    QObject::tr("Delete timeline “%1” and its artwork?").arg(name),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
                == QMessageBox::Yes) {
                doc.removeTimeline(name);
                refresh();
            }
        });
        refresh();
        dlg.exec();
    }
} // namespace

WP_REGISTER_COMMAND({ "timeline.manage", QT_TRANSLATE_NOOP("wp::Commands", "Manage Timelines…"),
    "Timeline", 105, { }, manageTimelines })
} // namespace wp
