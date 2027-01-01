#pragma once

#include "core/Document.h"
#include "panels/PanelRegistry.h"

#include <QPointer>
#include <QWidget>

class QLabel;

namespace wp {

class KeyedSpin;

// Camera pan / zoom / roll at the current frame, with keyframe toggles.
class CameraPanel : public QWidget {
    Q_OBJECT

public:
    enum Field { PanX, PanY, Zoom, Roll, FieldCount };

    CameraPanel(const AppContext &ctx, QWidget *parent = nullptr);

    // Sets a field at the current frame. Pan in stage units, zoom as the size
    // of the frame (1 = the whole picture, 0.5 = twice as close), roll in degrees. Creates keys in animate mode.
    void setField(Field field, double value);
    void toggleKey(Field field);
    void resetCamera();
    double fieldValue(Field field) const;

private:
    void refresh();
    void refreshInfo();

    QPointer<Document> m_doc;
    KeyedSpin *m_spins[FieldCount] {};
    QLabel *m_info = nullptr;
    bool m_updating = false;
};

} // namespace wp
