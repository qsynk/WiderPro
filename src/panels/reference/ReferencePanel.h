#pragma once

// Reference: a list of pictures to leaf through, shown large with zoom, pan,
// mirror and a colour dropper.

#include "panels/PanelRegistry.h"

#include <QImage>
#include <QPointer>
#include <QTimer>
#include <QVector>
#include <QWidget>

class QListWidget;
class QToolButton;

namespace wp {

class Document;
class ImageView;

class ReferencePanel : public QWidget {
    Q_OBJECT

public:
    ReferencePanel(const AppContext &ctx, QWidget *parent = nullptr);

    int count() const { return int(m_items.size()); }
    int current() const { return m_current; }
    QString path(int index) const { return index >= 0 && index < count() ? m_items[index].path : QString(); }
    void showPicture(int index);
    void step(int by); // Around the end
    // Adds picture files, and the pictures of folders; the first new one is
    // shown. Returns how many came.
    int addFiles(const QStringList &files);
    void closeCurrent();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct Item {
        QString path; // Empty: pasted
        QImage pasted;
        bool pictured = false; // Its small picture is made
    };
    void addImage(const QImage &image, const QString &path);
    void addItem(const Item &item);
    void chooseFiles();
    void chooseFolder();
    void drawOne(); // One small picture at a time
    void save();
    void updateButtons();
    QToolButton *button(const QString &iconName, const QString &tip);

    QPointer<Document> m_doc;
    QToolButton *m_load, *m_folder, *m_prev, *m_next, *m_fit, *m_100, *m_mirror, *m_pick, *m_close;
    ImageView *m_view;
    QListWidget *m_strip;
    QVector<Item> m_items;
    int m_current = -1;
    int m_pasteCount = 0;
    QTimer m_draw;
};

} // namespace wp
