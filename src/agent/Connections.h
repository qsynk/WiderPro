#pragma once

#include "panels/PanelRegistry.h"

#include <QObject>
#include <QPointer>

#include <memory>

class QToolButton;

namespace wp::agent {

class OAuth;
class Tunnel;

// Everything through which other programs reach WiderPro: the address and the
// helper for this computer, and the door to the internet. One for each window.
class Connections : public QObject {
    Q_OBJECT
public:
    static Connections *of(const AppContext &ctx);
    ~Connections() override;

    // What was on when WiderPro was closed. Called once at the start.
    void restore();

    bool isLocal() const;
    void setLocal(bool on);
    void restartLocal(); // After a change of the port or the key
    bool isPublic() const { return m_public; }
    void setPublic(bool on);

    Tunnel *tunnel() const { return m_tunnel; }
    OAuth *signIn() const { return m_auth.get(); }
    QString publicUrl() const; // With /mcp; empty until the tunnel stands
    QString localUrl() const;
    QString localConfiguration(bool program) const; // For a client's settings file

signals:
    void changed();

private:
    explicit Connections(const AppContext &ctx);
    void openDoor();
    void update();

    AppContext m_ctx;
    bool m_public = false;
    std::unique_ptr<OAuth> m_auth;
    Tunnel *m_tunnel;
    QPointer<QToolButton> m_button;
};

// Opens the window with all of it.
void showConnections(const AppContext &ctx);

} // namespace wp::agent
