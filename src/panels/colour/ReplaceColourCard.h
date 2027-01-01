#pragma once

#include "panels/colour/ArtColours.h"

#include <QTimer>
#include <QWidget>

class QLabel;
class QPushButton;

namespace wp {

namespace kit {
    class Card;
    class Choice;
    class PillRow;
    class SliderBar;
}

// From which colour, to which, and where. The count below follows every change.
class ReplaceColourCard : public QWidget {
    Q_OBJECT

public:
    ReplaceColourCard(Document *doc, ColorId from, QWidget *parent = nullptr);

    ColorId from() const;
    ColorId to() const;
    colourops::Scope scope() const;
    void setFrom(ColorId id);
    void setTo(ColorId id);
    void setScope(colourops::Scope scope);
    void setTolerance(int tolerance);

    // Counts to the end at once (the card does it a few drawings at a time).
    const colourops::Hits &countNow();
    QString countText() const;
    // Replaces; returns what changed.
    colourops::Hits apply();

signals:
    void done(const QString &message);

private:
    void fill(ColorId from, ColorId to);
    void restart();
    void countSome();
    void showCount();

    Document *m_doc;
    kit::Choice *m_from = nullptr;
    kit::Choice *m_to = nullptr;
    kit::PillRow *m_scope = nullptr;
    kit::SliderBar *m_tolerance = nullptr;
    QLabel *m_count = nullptr;
    QPushButton *m_apply = nullptr;

    QTimer m_timer;
    QVector<std::pair<Uid, QString>> m_todo;
    int m_next = 0;
    int m_locked = 0;
    colourops::Hits m_hits;
};

// Opens the card beside `anchor` (window coordinates); it is deleted when closed.
kit::Card *openReplaceColourCard(Document *doc, QWidget *window, const QRect &anchor, ColorId from);

} // namespace wp
