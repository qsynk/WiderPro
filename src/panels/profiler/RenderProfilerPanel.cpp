#include "panels/profiler/RenderProfilerPanel.h"

#include "app/MainWindow.h"
#include "app/PlaybackController.h"
#include "app/Theme.h"
#include "core/Document.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <cmath>

namespace wp {

namespace {

    QString formatPixels(qint64 px)
    {
        if (px <= 0)
            return {};
        if (px >= 1000000)
            return QStringLiteral("%1M px").arg(double(px) / 1e6, 0, 'f', 1);
        if (px >= 1000)
            return QStringLiteral("%1K px").arg(double(px) / 1e3, 0, 'f', 0);
        return QStringLiteral("%1 px").arg(px);
    }

} // namespace

RenderProfilerPanel::RenderProfilerPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 6, 8, 8);
    root->setSpacing(6);

    auto *bar = new QHBoxLayout;
    bar->setSpacing(6);
    m_profileBtn = new QPushButton(tr("Profile Frame"), this);
    m_profileBtn->setToolTip(tr("Measure render cost for every visible layer and enabled effect"));

    m_scaleCombo = new QComboBox(this);
    m_scaleCombo->addItem(tr("25%"), 0.25);
    m_scaleCombo->addItem(tr("50%"), 0.50);
    m_scaleCombo->addItem(tr("100%"), 1.00);
    m_scaleCombo->setCurrentIndex(1);
    m_scaleCombo->setToolTip(tr("Render resolution scale used during profiling"));

    m_autoCheck = new QCheckBox(tr("Each frame"), this);
    m_autoCheck->setToolTip(tr("Measure again when the frame changes"));
    m_autoCheck->setChecked(false);

    m_copyBtn = new QPushButton(tr("Copy Report"), this);
    m_copyBtn->setEnabled(false);

    m_summary = new QLabel(tr("Click \"Profile Frame\" to inspect render hotspots."), this);
    m_summary->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    bar->addWidget(m_profileBtn);
    bar->addWidget(m_scaleCombo);
    bar->addStretch(1);
    root->addLayout(bar);
    // Two rows and a wrapped line: the panel also fits a narrow column.
    auto *second = new QHBoxLayout;
    second->addWidget(m_autoCheck);
    second->addStretch(1);
    second->addWidget(m_copyBtn);
    root->addLayout(second);
    m_summary->setWordWrap(true);
    root->addWidget(m_summary);

    m_tree = new QTreeWidget(this);
    m_tree->setColumnCount(7);
    m_tree->setHeaderLabels({ tr("Layer / Effect"), tr("Type"), tr("Total (ms)"), tr("Share"),
        tr("Base (ms)"), tr("Effects (ms)"), tr("Details") });
    m_tree->setRootIsDecorated(true);
    m_tree->setAlternatingRowColors(true);
    m_tree->setSortingEnabled(false);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int col = 1; col < 7; ++col)
        m_tree->header()->setSectionResizeMode(col, QHeaderView::ResizeToContents);
    root->addWidget(m_tree, 1);

    connect(m_profileBtn, &QPushButton::clicked, this, &RenderProfilerPanel::runProfile);
    connect(m_copyBtn, &QPushButton::clicked, this, [this]() {
        if (QClipboard *cb = QApplication::clipboard())
            cb->setText(formatProfileReport(m_last));
        if (auto *mw = qobject_cast<MainWindow *>(m_ctx.window))
            mw->showStatus(tr("Copied render profile report to clipboard"));
    });

    connect(m_tree, &QTreeWidget::itemDoubleClicked, this,
        [this](QTreeWidgetItem *item, int) {
            if (!item || !m_ctx.doc)
                return;
            const Uid uid = item->data(0, Qt::UserRole).toULongLong();
            if (uid != 0 && m_ctx.doc->layer(uid))
                m_ctx.doc->setCurrentLayer(uid);
        });

    if (m_ctx.doc) {
        // A profile is several full renders: run it only once the frame settles.
        m_autoTimer = new QTimer(this);
        m_autoTimer->setSingleShot(true);
        m_autoTimer->setInterval(200);
        connect(m_autoTimer, &QTimer::timeout, this, [this]() {
            const bool playing = m_ctx.playback && m_ctx.playback->isPlaying();
            if (!playing && m_autoCheck->isChecked() && isVisible())
                runProfile();
        });
        connect(m_ctx.doc, &Document::currentFrameChanged, this,
            &RenderProfilerPanel::scheduleAutoProfile);
        if (m_ctx.playback)
            connect(m_ctx.playback, &PlaybackController::playingChanged, this,
                &RenderProfilerPanel::scheduleAutoProfile);
        connect(m_ctx.doc, &Document::documentReset, this, [this]() {
            m_tree->clear();
            m_last = {};
            m_copyBtn->setEnabled(false);
            m_summary->setText(tr("Click \"Profile Frame\" to inspect render hotspots."));
        });
    }

    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, [this]() {
        if (!m_last.layers.isEmpty())
            populateTree();
    });
}

void RenderProfilerPanel::scheduleAutoProfile()
{
    if (m_autoTimer && m_autoCheck->isChecked() && isVisible())
        m_autoTimer->start();
}

double RenderProfilerPanel::selectedScale() const
{
    return m_scaleCombo ? m_scaleCombo->currentData().toDouble() : 0.5;
}

void RenderProfilerPanel::runProfile()
{
    if (!m_ctx.doc)
        return;
    m_last = profileFrame(m_ctx.doc->scene(), m_ctx.doc->currentFrame(), selectedScale());
    populateTree();
    m_copyBtn->setEnabled(true);

    const QString bandText = m_last.canRenderInBands ? tr("Parallel") : tr("Serial");
    m_summary->setText(tr("Frame %1 (%2x%3)  |  Full: %4 ms  |  Layers: %5 ms  |  Path: %6")
                           .arg(m_last.frame + 1)
                           .arg(m_last.width)
                           .arg(m_last.height)
                           .arg(m_last.fullFrameMs, 0, 'f', 2)
                           .arg(m_last.sumLayerMs, 0, 'f', 2)
                           .arg(bandText));
}

void RenderProfilerPanel::populateTree()
{
    m_tree->clear();
    const ThemeColors &tc = Theme::colors();
    const double totalDenom = m_last.sumLayerMs > 1e-6 ? m_last.sumLayerMs : 1.0;

    for (const LayerProfile &lp : m_last.layers) {
        QStringList details;
        if (lp.strokes > 0)
            details << tr("%1 strokes").arg(lp.strokes);
        if (lp.fills > 0)
            details << tr("%1 fills").arg(lp.fills);
        if (lp.bitmapPixels > 0)
            details << formatPixels(lp.bitmapPixels);
        if (lp.blocksParallelBands)
            details << tr("Serial path");

        auto *row = new QTreeWidgetItem(m_tree);
        row->setText(0, lp.name);
        row->setData(0, Qt::UserRole, qulonglong(lp.layerUid));
        row->setText(1, layerTypeName(lp.type));
        row->setText(2, QString::number(lp.totalMs, 'f', 2));
        row->setText(3, QStringLiteral("%1%").arg(lp.sharePercent, 0, 'f', 1));
        row->setText(4, QString::number(lp.baseMs, 'f', 2));
        row->setText(5, QString::number(lp.effectsMs, 'f', 2));
        row->setText(6, details.join(QStringLiteral(", ")));

        if (lp.sharePercent >= 40.0) {
            row->setForeground(2, tc.warning);
            row->setForeground(3, tc.warning);
        }

        for (const EffectProfile &ep : lp.effects) {
            auto *child = new QTreeWidgetItem(row);
            child->setText(0, ep.name);
            child->setData(0, Qt::UserRole, qulonglong(lp.layerUid));
            child->setText(1, ep.sceneDriven ? tr("Effect (scene)") : tr("Effect"));
            child->setText(2, QString::number(ep.ms, 'f', 2));
            child->setText(3, QStringLiteral("%1%").arg((ep.ms / totalDenom) * 100.0, 0, 'f', 1));
            child->setText(4, QStringLiteral("-"));
            child->setText(5, QString::number(ep.ms, 'f', 2));
            child->setForeground(0, tc.textDim);
        }
        if (!lp.effects.isEmpty())
            row->setExpanded(true);
    }
}

WP_REGISTER_PANEL({ "renderprofiler", QT_TRANSLATE_NOOP("wp::Panels", "Render Profiler"),
    Qt::BottomDockWidgetArea, false, 50, "bottom",
    [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new RenderProfilerPanel(ctx, parent);
    } })

} // namespace wp
