# Streamable HTTP

See [MCP](MCP.md#connect) for how to turn it on. For developers of clients:

- `POST /mcp` with one JSON-RPC message, `Content-Type: application/json`, and
  `Accept: application/json` (answers are never streams). `initialize` returns an
  `Mcp-Session-Id` header, which every later request sends. `DELETE /mcp` ends the
  session. `GET` is refused with 405: nothing is sent without being asked for.
- Protocol versions 2025-11-25, 2025-06-18 and 2025-03-26.
- Requests can be sent at the same time; they are done one after the other. 503 with
  `Retry-After` only when more than 32 wait.
- Limits: 16 KiB of headers, 512 KiB of body, 16 connections, 64 sessions (the one
  that was used least recently ends first).
- Local: `Host` has to be `127.0.0.1:PORT` or `localhost:PORT`; an `Origin` of any page
  is refused.
- Public: `401` names the sign-in with `WWW-Authenticate: Bearer resource_metadata=...`
  (RFC 9728). Endpoints: `/.well-known/oauth-protected-resource/mcp`,
  `/.well-known/oauth-authorization-server`, `/register` (RFC 7591), `/authorize`,
  `/token`. Public clients with PKCE S256; access tokens last 12 hours, refresh
  tokens 60 days and are replaced at each use.

In the program, `agent::http::start(context, port, access)` and
`agent::http::openPublic(context, signIn)` start the two servers; `agent::Connections`
holds them for a window.
