#pragma once

#include "panels/PanelRegistry.h"

#include <QJsonObject>
#include <QString>

namespace wp::agent::http {

// Call on the GUI thread. Status is safe to display without revealing credentials.
struct Status {
    bool running = false;
    quint16 requestedPort = 0;
    quint16 port = 0;
    bool usedFallback = false;
    QString url;
    QString error;
};

// Explicit start only. Starting again revokes the old token and all sessions.
// Use zero for an OS-assigned port. An unavailable preference falls back to zero.
Status start(const AppContext &context, quint16 preferredPort = 0);
void stop(Document *document);
Status status(Document *document);

// Secrets for explicit local copy actions only. Empty when stopped.
// Never persist, log or include these values in model context.
QString bearerToken(Document *document);
QJsonObject clientConfiguration(Document *document);

} // namespace wp::agent::http
