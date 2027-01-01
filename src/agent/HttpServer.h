#pragma once

#include "panels/PanelRegistry.h"

#include <QJsonObject>
#include <QString>

namespace wp::agent {
class OAuth;
}

namespace wp::agent::http {

// Who may use a server.
enum class Access {
    Open, // Every program on this computer. Web pages are still kept out.
    Key, // Programs on this computer that know the key
    Public, // Comes from the internet through a tunnel: sign-in or key needed
};

// The port that clients can rely on; the next free one is taken when it is busy.
constexpr quint16 kDefaultPort = 45117;

// Call on the GUI thread. Status is safe to display without revealing credentials.
struct Status {
    bool running = false;
    quint16 requestedPort = 0;
    quint16 port = 0;
    bool usedFallback = false;
    QString url;
    QString error;
    int clients = 0;
};

// Starting again ends all sessions. Use zero for an OS-assigned port. An
// unavailable preference falls back to another one. Both listen only on this
// computer; the public one is what a tunnel connects to.
Status start(const AppContext &context, quint16 preferredPort = 0, Access access = Access::Key);
void stop(Document *document);
Status status(Document *document);

// `auth` has to live until closePublic; its base is the public address.
Status openPublic(const AppContext &context, OAuth *auth, quint16 preferredPort = 0);
void closePublic(Document *document);
Status publicStatus(Document *document);

// Secrets for explicit local copy actions only. Empty when stopped or not needed.
// Never log or include these values in model context.
QString bearerToken(Document *document);
QString publicKey(); // For programs that cannot sign in; kept until renewed
void renewPublicKey();
QJsonObject clientConfiguration(Document *document);

} // namespace wp::agent::http
