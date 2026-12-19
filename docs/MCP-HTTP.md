# Local Streamable HTTP for WiderPro

HTTP is off by default. The settings UI is a separate integration by Agent 1.
The existing [stdio setup](MCP.md) remains available independently.

## Connect an agent

1. Start HTTP for the open project through the desktop integration. Choose Auto
   (port 0) or a preferred port. Copy the **actual** URL returned after startup.
   A busy or unavailable port falls back to a free OS-assigned port.
2. Configure a Streamable HTTP MCP client on the same computer. Use the exact
   URL, including 127.0.0.1 and /mcp. Store the fresh bearer token privately
   in the client's secret store. Never put it in prompts, URLs, logs or git.
3. For Codex, supply the raw token through the environment variable
   WIDERPRO_MCP_TOKEN before launching the client. Replace PORT below with
   the actual number. Run this command once to register the server.

```sh
codex mcp add widerpro --url http://127.0.0.1:PORT/mcp --bearer-token-env-var WIDERPRO_MCP_TOKEN
```

For clients using JSON, the desktop copy action can supply this configuration.
Replace both placeholders if configuring manually.

```json
{"mcpServers":{"widerpro":{"type":"http","url":"http://127.0.0.1:PORT/mcp","headers":{"Authorization":"Bearer TOKEN"}}}}
```

Refresh credentials and check the URL on every restart. Resetting the document
stops access. Use only trusted local clients. They can read and edit the art.
Keep the same session to reuse poses. Start with wp_get context, request
wp_help animation as needed, batch paths with wp_do and inspect small crops
with wp_see. See [WPL and token-saving examples](MCP.md).

## Desktop API

Include agent/HttpServer.h. Call wp::agent::http functions on the GUI thread.
Pass the full AppContext for desktop tools. start(ctx, preferredPort) returns
Status with running, requestedPort, port, usedFallback, url and error. Restart
revokes prior sessions and credentials. Display status(ctx.doc) and call
stop(ctx.doc) to disable access. bearerToken(ctx.doc) returns the raw token.
clientConfiguration(ctx.doc) returns a QJsonObject including the secret.
Only expose secrets through explicit local copy actions. Both are empty when
stopped. Save the port preference only.

## Wire behavior

POST one JSON-RPC message per HTTP/1.1 request with Content-Length,
Content-Type application/json and Accept application/json, text/event-stream.
Send Authorization Bearer on every request. Host must match 127.0.0.1:PORT.
Omit Origin or send the exact http://127.0.0.1:PORT origin. Initialize without
a session ID, then echo Mcp-Session-Id and MCP-Protocol-Version 2025-11-25
on subsequent requests including notifications/initialized. Responses use
compact JSON or empty 202 for notifications. DELETE closes a session.
GET returns 405. No SSE, chunked uploads or persistent connections.
Requests allow 16 KiB of headers and 512 KiB of body. Up to eight sessions
share the document with separate pose libraries and logs. Sessions expire
after 30 idle minutes. Reinitialize on expired session 404. Check the scene
revision before retrying an interrupted edit.
