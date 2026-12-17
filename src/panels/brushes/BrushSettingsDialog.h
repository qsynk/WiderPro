#pragma once

#include "core/BrushPreset.h"

#include <QDialog>
#include <QTimer>
#include <functional>
#include <vector>

class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QStackedWidget;

namespace wp {

class OptionsForm;
class ResponseCurveEditor;
class SliderSpin;

// Brush Settings editor (like Clip Studio's Sub Tool Detail): categories on
// the left, a live stroke preview on top. Edits go to BrushLibrary::updatePreset
// after a short debounce.
class BrushSettingsDialog : public QDialog {
    Q_OBJECT

public:
    explicit BrushSettingsDialog(QWidget *parent = nullptr);
    ~BrushSettingsDialog() override;

    void setPresetId(const QString &id);
    QString presetId() const { return m_preset.id; }
    const BrushPreset &preset() const { return m_preset; } // The edited copy
    // Writes pending edits to the library now.
    void flush();
    // The preview image currently shown.
    QImage previewImage() const { return m_previewImage; }
    int previewRenderCount() const { return m_previewRenders; }

    void setTipImage(const QImage &image); // Any image; becomes a grayscale tip
    void setTextureImage(const QImage &image);
    // Saves the edited settings as a new user preset; returns its id.
    QString saveAsNew(const QString &name);
    bool resetToDefault();

protected:
    void showEvent(QShowEvent *event) override;

private:
    struct DynamicWidgets {
        QWidget *host = nullptr;
        QComboBox *input = nullptr;
        ResponseCurveEditor *curve = nullptr;
        SliderSpin *minimum = nullptr;
    };
    using Getter = std::function<double(const BrushPreset &)>;
    using Setter = std::function<void(BrushPreset &, double)>;
    using DynRef = std::function<BrushDynamic &(BrushPreset &)>;

    OptionsForm *addPage(const QString &title);
    SliderSpin *addNumber(OptionsForm *form, const QString &name, const QString &label, double min,
        double max, int decimals, const QString &suffix, Getter get, Setter set);
    void addCheckRow(OptionsForm *form, const QString &name, const QString &label,
        std::function<bool(const BrushPreset &)> get, std::function<void(BrushPreset &, bool)> set);
    void addComboRow(OptionsForm *form, const QString &name, const QString &label,
        const QStringList &items, std::function<int(const BrushPreset &)> get,
        std::function<void(BrushPreset &, int)> set);
    void addDynamic(OptionsForm *form, const QString &name, const QString &label, DynRef ref);
    void addTexturePage();
    void build();
    void loadWidgets();
    void edited();
    void updatePreview();
    void updateButtons();
    void importTip();
    void importTexture();
    void rebuildTextureCombo();

    BrushPreset m_preset;
    bool m_loading = false;
    bool m_pending = false;
    bool m_selfUpdate = false;
    QTimer m_debounce;
    QImage m_previewImage;
    int m_previewRenders = 0;
    bool m_previewStale = false;
    std::vector<std::function<void()>> m_loaders;

    QLabel *m_previewLabel = nullptr;
    QLabel *m_title = nullptr;
    QListWidget *m_categories = nullptr;
    QStackedWidget *m_pages = nullptr;
    QPushButton *m_saveNew = nullptr, *m_reset = nullptr;
    QComboBox *m_textureCombo = nullptr;
    QLabel *m_tipThumb = nullptr;
    QWidget *m_tipImageRow = nullptr;
};

// Opens (or raises) the single, non-modal editor for `presetId`.
BrushSettingsDialog *openBrushSettings(QWidget *parent, const QString &presetId);

} // namespace wp
