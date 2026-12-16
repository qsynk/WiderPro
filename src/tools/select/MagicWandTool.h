#pragma once

#include "tools/SelectionOps.h"
#include "tools/Tool.h"

#include <QTimer>

namespace wp {

// Magic wand (auto select): a click selects the connected region of similar
// colour in the layers it refers to and writes it to the document's raster
// selection (Document::selection). Shift adds, Alt subtracts, Shift+Alt
// intersects. Separate from the Select tool, which lifts art items.
class MagicWandTool : public Tool {
    Q_OBJECT

public:
    MagicWandTool();

    QString id() const override { return QStringLiteral("magicwand"); }
    QString name() const override { return tr("Magic Wand"); }
    Category category() const override { return Category::Selection; }
    int order() const override { return 20; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Alt+W")); }
    QString description() const override
    {
        return tr("Click to select a region of similar colour. Shift adds, Alt subtracts, "
                  "Shift+Alt intersects.");
    }
    QCursor cursor() const override { return Qt::PointingHandCursor; }

    void press(const ToolEvent &e) override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    QWidget *createOptionsBar(QWidget *parent) override;
    bool handleEditAction(EditAction action) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    // Shared by every wand instance, the options bar and Tool Properties.
    static selops::WandOptions &options();

    // Setters used by both option views; they notify (coalesced) so the
    // other view re-reads.
    void setRefer(selops::Refer r);
    void setTolerance(int v);
    void setCloseGap(int v);
    void setAreaScale(int v);
    void setAntialias(bool on);

private:
    void changed();
    QTimer m_notify;
};

} // namespace wp
