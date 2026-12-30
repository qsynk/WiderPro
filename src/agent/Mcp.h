#pragma once

#include "panels/PanelRegistry.h"

#include <QJsonObject>
#include <QMap>
#include <QStringList>

namespace wp::agent {

class McpSession {
public:
    explicit McpSession(AppContext context)
        : m_ctx(context)
    {
    }
    // One newline-delimited JSON-RPC message. Notifications have no reply.
    QByteArray receive(const QByteArray &request);

    // One tool call without the protocol around it.
    QJsonObject call(const QString &name, const QJsonObject &args);

private:
    AppContext m_ctx;
    bool m_initialized = false;
    QStringList m_recent;
    int m_step = 0;
    QMap<QString, QString> m_library;
};

bool listen(const AppContext &ctx, const QString &endpoint);

} // namespace wp::agent
