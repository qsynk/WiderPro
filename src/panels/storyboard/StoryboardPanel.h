#pragma once

#include "core/Storyboard.h"
#include "panels/PanelRegistry.h"

#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#include <QWidget>

#include <memory>

class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;

namespace wp {

class Document;
class OptionsForm;
class SliderSpin;
class SoundPlayer;

namespace kit {
    class IconButton;
    class PanelBar;
}

// The shots as cards: picture, name, length, action and what is said. The card
// of the open shot is edited below; the animatic plays all of them.
class StoryboardPanel : public QWidget {
    Q_OBJECT

public:
    StoryboardPanel(const AppContext &ctx, QWidget *parent = nullptr);

    void refresh();
    void playAnimatic(bool on);
    bool isPlaying() const { return m_play.isActive(); }
    QStringList names() const; // Of the cards

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void showShot();
    void tick();
    void exportAs(storyboard::Layout layout);
    void exportVideo();
    void say(const QString &text);

    AppContext m_ctx;
    QPointer<Document> m_doc;
    kit::PanelBar *m_bar;
    kit::IconButton *m_playButton;
    QLabel *m_screen; // The animatic
    QListWidget *m_list;
    QLineEdit *m_name;
    SliderSpin *m_seconds;
    QPlainTextEdit *m_action;
    QPlainTextEdit *m_dialogue;
    QPlainTextEdit *m_notes;
    QTimer m_later;
    QTimer m_play;
    std::unique_ptr<storyboard::Animatic> m_animatic;
    int m_frame = 0;
    SoundPlayer *m_sound = nullptr;
    QElapsedTimer m_since;
    bool m_updating = false;
};

} // namespace wp
