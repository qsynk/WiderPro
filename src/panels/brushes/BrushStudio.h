#pragma once

// The brush studio: sections on the left, their settings in the middle, and a
// sheet to try the brush on, on the right. It stays beside the canvas; Cancel
// puts the brush back as it was, Done keeps it.

#include "core/BrushPreset.h"

#include <QDialog>
#include <QTimer>

#include <functional>
#include <vector>

class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QStackedWidget;

namespace wp {

class Document;
class OptionsForm;
class ShapeEditor;
class SliderSpin;
class TestPad;

class BrushStudio : public QDialog {
    Q_OBJECT

public:
    enum Section { Shape, Grain, Stroke, Pen, Colour, Mixing, More, SectionCount };

    explicit BrushStudio(QWidget *parent = nullptr);
    ~BrushStudio() override;

    // Opens `id`; edits of the brush shown before are kept. `isNew`: Cancel
    // removes it again.
    void setPresetId(const QString &id, bool isNew = false);
    QString presetId() const { return m_preset.id; }
    const BrushPreset &preset() const { return m_preset; } // The edited copy
    void setDocument(Document *doc); // For "From canvas"
    void showSection(Section section);

    // Writes pending edits to the library now.
    void flush();
    void keep(); // Done
    void putBack(); // Cancel

    // The sample stroke currently shown.
    QImage previewImage() const { return m_previewImage; }
    int previewRenderCount() const { return m_previewRenders; }
    TestPad *pad() const { return m_pad; }
    ShapeEditor *shapeEditor() const { return m_editor; }

    // Any picture; becomes a grey shape.
    void setTipImage(const QImage &image); // The shape that is chosen
    void addTipImage(const QImage &image);
    void removeTipImage(int index);
    void setTextureImage(const QImage &image);
    void editShape(); // The chosen one, on the sheet
    void editGrain();

    // Saves the edited settings as a new brush of the user's; returns its id.
    QString saveAsNew(const QString &name);
    bool resetToDefault();

    // The picture that explains a section, made with the brush itself.
    static QImage sectionPicture(const BrushPreset &preset, Section section, const QSize &size,
        const QColor &ink, qreal dpr);

protected:
    void showEvent(QShowEvent *event) override;
    void reject() override; // Escape and the close button

private:
    using Getter = std::function<double(const BrushPreset &)>;
    using Setter = std::function<void(BrushPreset &, double)>;
    using DynRef = std::function<BrushDynamic &(BrushPreset &)>;

    void build();
    OptionsForm *addPage(const QString &title);
    SliderSpin *addNumber(OptionsForm *form, const QString &name, const QString &label, double min,
        double max, int decimals, const QString &suffix, Getter get, Setter set, double curve = 1.0);
    void addCheckRow(OptionsForm *form, const QString &name, const QString &label,
        std::function<bool(const BrushPreset &)> get, std::function<void(BrushPreset &, bool)> set);
    void addChoiceRow(OptionsForm *form, const QString &name, const QString &label,
        const QStringList &items, std::function<int(const BrushPreset &)> get,
        std::function<void(BrushPreset &, int)> set);
    void addDynamic(OptionsForm *form, const QString &name, const QString &label, DynRef ref);
    void load(const BrushPreset &preset);
    void loadWidgets();
    void edited();
    void updatePictures();
    void updateShapes();
    void updateGrains();
    void updateButtons();
    void chooseSecondColour();
    QImage pictureFromFile(const QString &title);
    void showEditor(bool grain);
    void useEditorPicture();

    BrushPreset m_preset, m_original;
    Document *m_doc = nullptr;
    bool m_isNew = false, m_wasModified = false;
    bool m_loading = false;
    bool m_pending = false;
    bool m_selfUpdate = false;
    bool m_editingGrain = false;
    int m_shapeIndex = 0;
    QTimer m_debounce;
    QImage m_previewImage;
    int m_previewRenders = 0;
    std::vector<std::function<void()>> m_loaders;

    QStackedWidget *m_views = nullptr; // The studio, or the shape sheet
    ShapeEditor *m_editor = nullptr;
    QListWidget *m_sections = nullptr;
    QStackedWidget *m_pages = nullptr;
    QLabel *m_title = nullptr, *m_sample = nullptr;
    std::vector<QLabel *> m_pictures; // One on top of each page
    TestPad *m_pad = nullptr;
    QWidget *m_shapes = nullptr;
    QHBoxLayout *m_shapeRow = nullptr;
    QWidget *m_pictureTools = nullptr;
    QListWidget *m_grains = nullptr;
    QLineEdit *m_name = nullptr;
    QPushButton *m_colour = nullptr;
    QPushButton *m_saveNew = nullptr, *m_reset = nullptr;
};

// Opens (or raises) the one studio for `presetId`.
BrushStudio *openBrushStudio(
    QWidget *window, const QString &presetId, Document *doc = nullptr, bool isNew = false);

} // namespace wp
