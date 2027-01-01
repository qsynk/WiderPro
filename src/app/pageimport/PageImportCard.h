#pragma once

#include "core/PageImport.h"

#include <QDialog>
#include <QSize>
#include <QThreadPool>

#include <memory>

class QListWidget;
class QPushButton;

namespace wp {

struct AppContext;
class Scene;

// Chooses the pages that go into an animation, and how they lie there.
class PageImportCard : public QDialog {
    Q_OBJECT

public:
    // `fresh`: a new animation is made, whose size is chosen here too.
    PageImportCard(std::shared_ptr<const Scene> from, double fps, bool fresh, QWidget *parent = nullptr);
    ~PageImportCard() override;

    pageimport::Options options() const;
    QSize size() const; // Of the new animation
    QListWidget *list() const { return m_list; }

private:
    void showPictures();
    void update();

    std::shared_ptr<const Scene> m_from;
    double m_fps;
    pageimport::Options m_options;
    double m_seconds = 2;
    int m_size = 0;
    QListWidget *m_list;
    QPushButton *m_bring = nullptr;
    QWidget *m_travel = nullptr, *m_fit = nullptr;
    QThreadPool m_painter;
};

// File > Import > Pages from a Project: asks for the file when there is none.
void bringPagesFromFile(const AppContext &ctx, const QString &file = {});
// Scene > Animate This Project: a new animation from the open pages.
void animateThisProject(const AppContext &ctx);

} // namespace wp
