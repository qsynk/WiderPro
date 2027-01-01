# Local Streamable HTTP for WiderPro

HTTP is off by default. The [stdio helper](MCP.md) runs independently.
Both transports allow a trusted client to read images and edit the same
open project. A client may share content with external services.

## Connect an agent

1. Open **Window → MCP Settings → HTTP** in WiderPro. Leave **Preferred port**
   on **Automatic** or enter a port number, then click **Start HTTP**.
   If the preferred port is unavailable, the dialog shows the fallback.
   Only the port preference is saved.
2. Select **Streamable HTTP** in a client running on the same computer.
   Click **Copy URL** in WiderPro to get the active address in the form
   `http://127.0.0.1:PORT/mcp`. Click **Copy bearer token** to get the raw
   token for the client's secret store. For an explicit Authorization header,
   use `Bearer ` followed by that token. Alternatively, **Copy configuration**
   includes both the URL and the secret in JSON. Keep secrets out of chats,
   URLs, logs and version control. Clear clipboard history after use.
3. Ask the client to call `wp_get` to verify the open scene. Closing settings
   keeps HTTP active. Click **Stop HTTP** or the HTTP status-bar button to
   disconnect all HTTP sessions. Switching projects or quitting stops both
   transports. Restarting HTTP changes the token, unless **Use the same key at every start** is
on, and may change the port. Opening another project does not end the access.

### Codex

Supply the raw token through the environment variable
`WIDERPRO_MCP_TOKEN` before launching the client. Replace `PORT` below with
the actual number. Update the registration whenever the URL changes.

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
The bearer token is the only credential. WiderPro imposes no request-rate
quota, authenticated session count cap or idle expiry. The session ID
keeps each client's poses and log separate. Reuse it for related calls
and send DELETE when finished to release memory. Unclosed sessions keep
their state until HTTP stops, restarts or the project changes.

Send one edit at a time. Incoming connections are bounded to 16 open
sockets while requests are processed, with 16 KiB of headers and 512 KiB
of body per request. Check the scene revision before retrying an
interrupted edit. An external client or model provider may impose its
own quotas independently of the local server.
