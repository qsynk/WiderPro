#include "panels/actions/AutoActionsPanel.h"

#include "app/ActionManager.h"
#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/Preferences.h"
#include "app/Theme.h"
#include "widgets/KeyUtil.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSplitter>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

namespace {

    QToolButton *makeToolBtn(const QString &text, const QString &tip, QWidget *parent)
    {
        auto *b = new QToolButton(parent);
        b->setText(text);
        b->setToolTip(tip);
        b->setAutoRaise(true);
        return b;
    }

} // namespace

AutoActionsPanel::AutoActionsPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
    , m_store(new AutoActionStore(this))
{
    m_store->load();

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    // --- Set selector row ---
    auto *setRow = new QHBoxLayout;
    setRow->setSpacing(4);
    m_setCombo = new QComboBox(this);
    setRow->addWidget(m_setCombo, 1);

    auto *setMenuBtn = makeToolBtn(QStringLiteral("..."), tr("Action set menu"), this);
    setMenuBtn->setPopupMode(QToolButton::InstantPopup);
    auto *setMenu = new QMenu(setMenuBtn);
    setMenu->addAction(tr("New Set..."), this, [this]() {
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("New Auto Action Set"), tr("Set name:"),
            QLineEdit::Normal, tr("Action Set %1").arg(m_store->sets().size() + 1), &ok);
        if (ok && !name.trimmed().isEmpty()) {
            const int idx = m_store->addSet(name);
            m_setCombo->setCurrentIndex(idx);
        }
    });
    setMenu->addAction(tr("Rename Set..."), this, [this]() {
        const int si = currentSetIndex();
        if (si < 0)
            return;
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("Rename Set"), tr("Set name:"),
            QLineEdit::Normal, m_store->sets()[si].name, &ok);
        if (ok && !name.trimmed().isEmpty())
            m_store->renameSet(si, name);
    });
    setMenu->addAction(tr("Delete Set"), this, [this]() {
        const int si = currentSetIndex();
        if (si >= 0 && m_store->sets().size() > 1)
            m_store->removeSet(si);
    });
    setMenu->addSeparator();
    setMenu->addAction(tr("Import Set..."), this, [this]() {
        const QString path = QFileDialog::getOpenFileName(this, tr("Import Auto Action Set"),
            Preferences::instance()->lastDirectory(),
            tr("Auto Actions (*.json);;All files (*)"));
        if (path.isEmpty())
            return;
        QString err;
        const int idx = m_store->importSet(path, &err);
        if (idx < 0) {
            QMessageBox::warning(this, tr("Import Auto Action Set"),
                err.isEmpty() ? tr("Import failed.") : err);
        } else {
            m_setCombo->setCurrentIndex(idx);
        }
    });
    setMenu->addAction(tr("Export Set..."), this, [this]() {
        const int si = currentSetIndex();
        if (si < 0)
            return;
        QString path = QFileDialog::getSaveFileName(this, tr("Export Auto Action Set"),
            m_store->sets()[si].name + QStringLiteral(".json"),
            tr("Auto Actions (*.json)"));
        if (path.isEmpty())
            return;
        if (!path.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive))
            path += QStringLiteral(".json");
        QString err;
        if (!m_store->exportSet(si, path, &err))
            QMessageBox::warning(this, tr("Export Auto Action Set"),
                err.isEmpty() ? tr("Export failed.") : err);
    });
    setMenuBtn->setMenu(setMenu);
    setRow->addWidget(setMenuBtn);
    root->addLayout(setRow);

    // --- Recording indicator banner ---
    m_recBanner = new QLabel(tr("Recording commands... Run menu commands, then click Stop."), this);
    m_recBanner->setWordWrap(true);
    m_recBanner->setVisible(false);
    root->addWidget(m_recBanner);

    // --- Transport buttons ---
    auto *ctrlRow = new QHBoxLayout;
    ctrlRow->setSpacing(4);
    m_playBtn = new QPushButton(tr("Play"), this);
    m_playBtn->setToolTip(tr("Replay the selected Auto Action as one undo step"));
    m_recBtn = new QPushButton(tr("Record"), this);
    m_recBtn->setCheckable(true);
    m_recBtn->setToolTip(tr("Record menu and tool commands into the selected Auto Action"));
    auto *addActBtn = makeToolBtn(tr("+"), tr("New Auto Action"), this);
    m_dupActionBtn = makeToolBtn(tr("Dup"), tr("Duplicate Auto Action"), this);
    m_delActionBtn = makeToolBtn(tr("-"), tr("Delete Auto Action"), this);
    for (QPushButton *b : { m_playBtn, m_recBtn })
        b->setMinimumWidth(48); // The style's own is too wide for a narrow column
    ctrlRow->addWidget(m_playBtn);
    ctrlRow->addWidget(m_recBtn);
    ctrlRow->addStretch(1);
    ctrlRow->addWidget(addActBtn);
    ctrlRow->addWidget(m_dupActionBtn);
    ctrlRow->addWidget(m_delActionBtn);
    root->addLayout(ctrlRow);

    // --- Splitter: actions list + steps list ---
    auto *split = new QSplitter(Qt::Vertical, this);
    m_actionList = new QListWidget(split);
    m_actionList->setEditTriggers(
        QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    m_actionList->installEventFilter(this);

    auto *stepsBox = new QWidget(split);
    auto *stepsV = new QVBoxLayout(stepsBox);
    stepsV->setContentsMargins(0, 4, 0, 0);
    stepsV->setSpacing(4);

    auto *stepHdr = new QHBoxLayout;
    stepHdr->setSpacing(4);
    stepHdr->addWidget(new QLabel(tr("Steps"), stepsBox), 1);
    m_addStepBtn = makeToolBtn(tr("+ Step"), tr("Add a command step manually"), stepsBox);
    m_upStepBtn = makeToolBtn(QStringLiteral("\u2191"), tr("Move step up"), stepsBox);
    m_downStepBtn = makeToolBtn(QStringLiteral("\u2193"), tr("Move step down"), stepsBox);
    m_delStepBtn = makeToolBtn(tr("-"), tr("Remove selected step"), stepsBox);
    stepHdr->addWidget(m_addStepBtn);
    stepHdr->addWidget(m_upStepBtn);
    stepHdr->addWidget(m_downStepBtn);
    stepHdr->addWidget(m_delStepBtn);
    stepsV->addLayout(stepHdr);

    m_stepList = new QListWidget(stepsBox);
    m_stepList->installEventFilter(this);
    stepsV->addWidget(m_stepList, 1);

    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 2);
    root->addWidget(split, 1);

    // --- Connections ---
    connect(m_setCombo, &QComboBox::currentIndexChanged, this, [this](int) {
        if (m_updating)
            return;
        refreshActions();
        refreshSteps();
        updateControls();
    });

    connect(m_actionList, &QListWidget::currentRowChanged, this, [this](int) {
        if (m_updating)
            return;
        refreshSteps();
        updateControls();
    });

    connect(m_actionList, &QListWidget::itemChanged, this, [this](QListWidgetItem *item) {
        if (m_updating || !item)
            return;
        const int row = m_actionList->row(item);
        m_store->renameAction(currentSetIndex(), row, item->text());
    });

    connect(m_stepList, &QListWidget::itemChanged, this, [this](QListWidgetItem *item) {
        if (m_updating || !item)
            return;
        const int row = m_stepList->row(item);
        m_store->setStepEnabled(
            currentSetIndex(), currentActionIndex(), row, item->checkState() == Qt::Checked);
    });
    connect(m_stepList, &QListWidget::currentRowChanged, this, [this](int) { updateControls(); });

    connect(m_playBtn, &QPushButton::clicked, this, &AutoActionsPanel::playSelected);
    connect(m_recBtn, &QPushButton::clicked, this, &AutoActionsPanel::toggleRecording);

    connect(addActBtn, &QToolButton::clicked, this, [this]() {
        const int si = currentSetIndex();
        if (si < 0)
            return;
        const int idx = m_store->addAction(si, {});
        if (idx >= 0)
            m_actionList->setCurrentRow(idx);
    });
    connect(m_dupActionBtn, &QToolButton::clicked, this, [this]() {
        const int idx = m_store->duplicateAction(currentSetIndex(), currentActionIndex());
        if (idx >= 0)
            m_actionList->setCurrentRow(idx);
    });
    connect(m_delActionBtn, &QToolButton::clicked, this, [this]() {
        m_store->removeAction(currentSetIndex(), currentActionIndex());
    });

    connect(m_addStepBtn, &QToolButton::clicked, this, &AutoActionsPanel::addStepDialog);
    connect(m_upStepBtn, &QToolButton::clicked, this, [this]() {
        const int row = m_stepList->currentRow();
        if (row > 0 && m_store->moveStep(currentSetIndex(), currentActionIndex(), row, row - 1))
            m_stepList->setCurrentRow(row - 1);
    });
    connect(m_downStepBtn, &QToolButton::clicked, this, [this]() {
        const int row = m_stepList->currentRow();
        if (row >= 0
            && m_store->moveStep(currentSetIndex(), currentActionIndex(), row, row + 1))
            m_stepList->setCurrentRow(row + 1);
    });
    connect(m_delStepBtn, &QToolButton::clicked, this, [this]() {
        const int row = m_stepList->currentRow();
        if (row >= 0)
            m_store->removeStep(currentSetIndex(), currentActionIndex(), row);
    });

    connect(m_store, &AutoActionStore::changed, this, [this]() {
        const int prevSet = currentSetIndex();
        const int prevAct = currentActionIndex();
        refreshSets();
        if (prevSet >= 0 && prevSet < m_setCombo->count()) {
            m_updating = true;
            m_setCombo->setCurrentIndex(prevSet);
            m_updating = false;
        }
        refreshActions();
        if (prevAct >= 0 && prevAct < m_actionList->count()) {
            m_updating = true;
            m_actionList->setCurrentRow(prevAct);
            m_updating = false;
        }
        refreshSteps();
        updateControls();
    });
    connect(m_store, &AutoActionStore::recordingChanged, this, [this](bool rec) {
        m_recBtn->setChecked(rec);
        m_recBtn->setText(rec ? tr("Stop") : tr("Record"));
        m_recBanner->setVisible(rec);
        updateControls();
    });

    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this,
        &AutoActionsPanel::applyThemeStyling);

    applyThemeStyling();
    refreshSets();
    refreshActions();
    refreshSteps();
    updateControls();
}

int AutoActionsPanel::currentSetIndex() const
{
    return m_setCombo ? m_setCombo->currentIndex() : -1;
}

int AutoActionsPanel::currentActionIndex() const
{
    return m_actionList ? m_actionList->currentRow() : -1;
}

void AutoActionsPanel::playSelected()
{
    const int si = currentSetIndex();
    const int ai = currentActionIndex();
    if (si < 0 || ai < 0)
        return;
    QStringList errors;
    const int ran = m_store->play(si, ai, m_ctx, &errors);
    if (!errors.isEmpty()) {
        QMessageBox box(QMessageBox::Information, tr("Auto Actions"),
            tr("Ran %n step(s) with notes.", "", ran), QMessageBox::Ok, this);
        box.setDetailedText(errors.join(QLatin1Char('\n')));
        box.exec();
    } else if (auto *mw = qobject_cast<MainWindow *>(m_ctx.window)) {
        mw->showStatus(tr("Ran Auto Action (%n step(s))", "", ran));
    }
}

void AutoActionsPanel::toggleRecording()
{
    if (m_store->isRecording()) {
        m_store->stopRecording();
        return;
    }
    int si = currentSetIndex();
    if (si < 0)
        si = 0;
    int ai = currentActionIndex();
    if (ai < 0) {
        ai = m_store->addAction(si, {});
        m_actionList->setCurrentRow(ai);
    }
    m_store->startRecording(si, ai);
}

void AutoActionsPanel::addStepDialog()
{
    const int si = currentSetIndex();
    const int ai = currentActionIndex();
    if (si < 0 || ai < 0)
        return;

    QDialog dlg(this);
    dlg.setWindowTitle(tr("Add Command Step"));
    dlg.resize(360, 420);
    auto *v = new QVBoxLayout(&dlg);
    auto *search = new QLineEdit(&dlg);
    search->setPlaceholderText(tr("Filter commands..."));
    search->setClearButtonEnabled(true);
    v->addWidget(search);

    auto *list = new QListWidget(&dlg);
    struct Choice {
        QString id;
        QString label;
        QString category;
    };
    QVector<Choice> choices;
    for (const CommandInfo &cmd : CommandRegistry::commands()) {
        if (!AutoActionStore::isRecordableCommand(cmd.id))
            continue;
        choices.push_back({ cmd.id, AutoActionStore::commandDisplayName(cmd.id), cmd.menu });
    }
    for (const ActionManager::Info &info : ActionManager::instance()->all()) {
        if (!AutoActionStore::isRecordableCommand(info.id))
            continue;
        const bool exists = std::any_of(choices.cbegin(), choices.cend(),
            [&](const Choice &c) { return c.id == info.id; });
        if (!exists)
            choices.push_back({ info.id, AutoActionStore::commandDisplayName(info.id), info.category });
    }
    for (const Choice &c : choices) {
        auto *it = new QListWidgetItem(
            QStringLiteral("%1  (%2)").arg(c.label, c.category), list);
        it->setData(Qt::UserRole, c.id);
        it->setData(Qt::UserRole + 1, c.label);
    }
    v->addWidget(list, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    v->addWidget(buttons);

    connect(search, &QLineEdit::textChanged, &dlg, [list](const QString &q) {
        const QString needle = q.trimmed();
        for (int i = 0; i < list->count(); ++i) {
            QListWidgetItem *it = list->item(i);
            const bool match = needle.isEmpty()
                || it->text().contains(needle, Qt::CaseInsensitive)
                || it->data(Qt::UserRole).toString().contains(needle, Qt::CaseInsensitive);
            it->setHidden(!match);
        }
    });
    connect(list, &QListWidget::itemDoubleClicked, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    if (dlg.exec() != QDialog::Accepted)
        return;
    if (QListWidgetItem *cur = list->currentItem()) {
        AutoActionStep step;
        step.commandId = cur->data(Qt::UserRole).toString();
        step.label = cur->data(Qt::UserRole + 1).toString();
        step.enabled = true;
        m_store->appendStep(si, ai, step);
    }
}

bool AutoActionsPanel::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::ShortcutOverride) {
        auto *ke = static_cast<QKeyEvent *>(event);
        if ((watched == m_actionList || watched == m_stepList) && isPlainKey(ke)) {
            if (ke->key() == Qt::Key_Delete || ke->key() == Qt::Key_Backspace
                || ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
                event->accept();
                return true;
            }
        }
    }
    if (event->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(event);
        if (isPlainKey(ke) && (ke->key() == Qt::Key_Delete || ke->key() == Qt::Key_Backspace)) {
            if (watched == m_stepList && m_stepList->currentRow() >= 0) {
                m_store->removeStep(currentSetIndex(), currentActionIndex(),
                    m_stepList->currentRow());
                return true;
            }
            if (watched == m_actionList && m_actionList->currentRow() >= 0) {
                m_store->removeAction(currentSetIndex(), m_actionList->currentRow());
                return true;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void AutoActionsPanel::applyThemeStyling()
{
    const ThemeColors &tc = Theme::colors();
    m_recBanner->setStyleSheet(QStringLiteral(
        "padding:4px 6px;border-radius:4px;background:%1;color:%2;font-weight:bold;")
                                   .arg(tc.warning.name(), tc.accentText.name()));
}

void AutoActionsPanel::refreshSets()
{
    m_updating = true;
    m_setCombo->clear();
    for (const AutoActionSet &s : m_store->sets())
        m_setCombo->addItem(s.name, s.id);
    m_updating = false;
}

void AutoActionsPanel::refreshActions()
{
    m_updating = true;
    m_actionList->clear();
    const int si = currentSetIndex();
    if (si >= 0 && si < m_store->sets().size()) {
        for (const AutoAction &a : m_store->sets()[si].actions) {
            auto *it = new QListWidgetItem(a.name, m_actionList);
            it->setFlags(it->flags() | Qt::ItemIsEditable);
            it->setData(Qt::UserRole, a.id);
        }
    }
    m_updating = false;
}

void AutoActionsPanel::refreshSteps()
{
    m_updating = true;
    m_stepList->clear();
    const int si = currentSetIndex();
    const int ai = currentActionIndex();
    if (si >= 0 && si < m_store->sets().size() && ai >= 0
        && ai < m_store->sets()[si].actions.size()) {
        const auto &steps = m_store->sets()[si].actions[ai].steps;
        for (int i = 0; i < steps.size(); ++i) {
            const AutoActionStep &st = steps[i];
            const QString label = st.label.isEmpty()
                ? AutoActionStore::commandDisplayName(st.commandId)
                : st.label;
            auto *it = new QListWidgetItem(
                QStringLiteral("%1. %2").arg(i + 1).arg(label), m_stepList);
            it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
            it->setCheckState(st.enabled ? Qt::Checked : Qt::Unchecked);
            it->setToolTip(st.commandId);
        }
    }
    m_updating = false;
}

void AutoActionsPanel::updateControls()
{
    const int si = currentSetIndex();
    const int ai = currentActionIndex();
    const bool hasAction = (si >= 0 && si < m_store->sets().size() && ai >= 0
        && ai < m_store->sets()[si].actions.size());
    const bool hasSteps = hasAction && !m_store->sets()[si].actions[ai].steps.isEmpty();
    const int stepRow = m_stepList->currentRow();
    const int stepCount = m_stepList->count();

    m_playBtn->setEnabled(hasSteps && !m_store->isRecording());
    m_dupActionBtn->setEnabled(hasAction);
    m_delActionBtn->setEnabled(hasAction);
    m_addStepBtn->setEnabled(hasAction);
    m_upStepBtn->setEnabled(hasAction && stepRow > 0);
    m_downStepBtn->setEnabled(hasAction && stepRow >= 0 && stepRow + 1 < stepCount);
    m_delStepBtn->setEnabled(hasAction && stepRow >= 0);
}

WP_REGISTER_PANEL({ "autoactions", QT_TRANSLATE_NOOP("wp::Panels", "Auto Actions"),
    Qt::RightDockWidgetArea, false, 75, "right-bottom",
    [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new AutoActionsPanel(ctx, parent);
    } })

} // namespace wp
