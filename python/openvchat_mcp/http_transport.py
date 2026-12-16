"""The MCP server over HTTP, in plain Python (http.server), beside the stdio transport.

Stateless Streamable HTTP: POST /mcp carries one JSON-RPC message (or a batch)
and answers it, GET /health says the server is up, and GET /mcp?session=<id>
opens a server-sent event stream of one presence session's events. Presence
sessions live in tools.MANAGER, keyed by the id vchat_connect returns, so they
survive between requests without any HTTP session of their own.

Safety, because these tools can connect out and write files:

- Binds 127.0.0.1 unless told otherwise, and refuses a non-loopback bind, or a
  --public-host tunnel name, without a bearer token.
- The token comes from --http-token or the OPENVCHAT_HTTP_TOKEN environment
  variable, and is compared with hmac.compare_digest. /health needs no token.
- Host and Origin must name this machine (localhost, 127.0.0.1, ::1) or the
  --public-host tunnel name, which keeps other web pages on the same computer
  from driving the server (DNS rebinding).
- --http-tools picks what HTTP may call: safe (the vchat_* tools and the
  read-only ones; the default), presence, read-only, or all. The file-writing
  tools stay on stdio unless asked for, which matters behind a public tunnel.
- ChatGPT and other hosted agents cannot reach localhost: put a tunnel
  (cloudflared, ngrok) or a reverse proxy in front, let it end the HTTPS, and
  pass its host name as --public-host. The bearer token is the first phase of
  authorisation; a connector that insists on OAuth 2.1 discovery needs more.
"""
import hmac
import json
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlsplit

MAX_BODY = 1024 * 1024
SSE_DEFAULT_INTERVAL_MS = 50          # ~20 events a second, first one at once
SSE_HEARTBEAT_SECONDS = 15.0
LOOPBACK = ("localhost", "127.0.0.1", "::1")


def is_loopback(host):
    host = (host or "").strip().lower().strip("[]")
    return host in LOOPBACK or host.startswith("127.")


def filter_tools(tools, mode):
    """The subset of tools an HTTP listener may offer."""
    if mode == "all":
        return list(tools)
    if mode == "presence":
        return [t for t in tools if t["name"].startswith("vchat_")]
    if mode == "read-only":
        return [t for t in tools if t["annotations"]["readOnlyHint"]]
    if mode == "safe":
        return [t for t in tools if t["name"].startswith("vchat_") or t["annotations"]["readOnlyHint"]]
    raise ValueError(f"unknown --http-tools mode {mode!r}")


class _Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "OpenVChatMCP/1"

    # -- plumbing ----------------------------------------------------------------

    def log_message(self, fmt, *args):
        print(f"http: {fmt % args}", file=sys.stderr)

    def _allowed_hosts(self):
        return self.server.allowed_hosts

    def _host_ok(self):
        host = (self.headers.get("Host") or "").strip().lower()
        name = host[1:].split("]", 1)[0] if host.startswith("[") else host.split(":", 1)[0]
        return name in self._allowed_hosts()

    def _origin_ok(self):
        origin = self.headers.get("Origin")
        if not origin:
            return True
        name = (urlsplit(origin).hostname or "").lower()
        return name in self._allowed_hosts()

    def _token_ok(self):
        token = self.server.token
        if not token:
            return True
        given = self.headers.get("Authorization") or ""
        return given.startswith("Bearer ") and hmac.compare_digest(given[7:], token)

    def _guard(self, need_token=True):
        """None to go ahead, or the refusal has already been sent."""
        if not self._host_ok() or not self._origin_ok():
            self._plain(403, "forbidden host or origin")
            return False
        if need_token and not self._token_ok():
            body = b"unauthorized"
            self.send_response(401)
            self.send_header("WWW-Authenticate", "Bearer")
            self.send_header("Content-Type", "text/plain")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return False
        return True

    def _plain(self, status, text):
        body = text.encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "text/plain")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _json(self, status, payload):
        body = json.dumps(payload, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    # -- routes ------------------------------------------------------------------


    def do_GET(self):
        parts = urlsplit(self.path)
        if parts.path == "/health":
            if not self._guard(need_token=False):
                return
            manager = self.server.manager
            self._json(200, {"ok": True, "version": self.server.mcp.version,
                             "tool_count": len(self.server.mcp.tools),
                             "sessions": manager.count() if manager else 0})
        elif parts.path == "/mcp":
            if self._guard():
                self._events(parse_qs(parts.query))
        else:
            self._plain(404, "not found")

    def do_POST(self):
        parts = urlsplit(self.path)
        if parts.path != "/mcp":
            self._plain(404, "not found")
            return
        if not self._guard():
            return
        ctype = (self.headers.get("Content-Type") or "").split(";")[0].strip().lower()
        if ctype != "application/json":
            self._plain(415, "Content-Type must be application/json")
            return
        try:
            length = int(self.headers.get("Content-Length") or 0)
        except ValueError:
            length = 0
        if length > MAX_BODY:
            self._plain(413, "request body too large")
            return
        raw = self.rfile.read(length) if length else b""
        try:
            message = json.loads(raw)
        except ValueError:
            self._json(200, {"jsonrpc": "2.0", "id": None,
                             "error": {"code": -32700, "message": "not valid JSON"}})
            return
        protocol = self.headers.get("MCP-Protocol-Version")
        messages = message if isinstance(message, list) else [message]
        replies = [r for r in (self.server.mcp.handle(m, protocol=protocol) for m in messages)
                   if r is not None]
        if not replies:
            self.send_response(202)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        self._json(200, replies if isinstance(message, list) else replies[0])

    def do_DELETE(self):
        self._plain(405, "stateless: there is no HTTP session to delete")

    # -- the event stream --------------------------------------------------------

    def _chunk(self, text):
        body = text.encode("utf-8")
        self.wfile.write(f"{len(body):X}\r\n".encode("ascii") + body + b"\r\n")
        self.wfile.flush()

    def _events(self, query):
        from .server import ToolError      # session ids are resolved the tools' way

        manager = self.server.manager
        if manager is None:
            self._plain(400, "this listener has no presence sessions")
            return
        try:
            interval_ms = int(query.get("interval_ms", [SSE_DEFAULT_INTERVAL_MS])[0])
        except ValueError:
            interval_ms = SSE_DEFAULT_INTERVAL_MS
        interval = max(SSE_DEFAULT_INTERVAL_MS, interval_ms) / 1000.0   # never faster than ~20/s
        count = None
        if "count" in query:
            try:
                count = max(1, int(query["count"][0]))
            except ValueError:
                count = None
        try:
            sid, entry = manager.entry(query.get("session", [None])[0])
        except ToolError as error:
            self._plain(400, str(error))
            return
        session = entry["session"]
        cursor = None
        for source in (query.get("since", [None])[0], self.headers.get("Last-Event-ID")):
            if source is not None:
                try:
                    cursor = int(source)
                    break
                except (TypeError, ValueError):
                    continue
        if cursor is None:
            cursor = session.event_number()          # only what happens next
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Cache-Control", "no-cache")
        self.send_header("Transfer-Encoding", "chunked")
        self.end_headers()
        sent = 0
        emitted_at = time.monotonic()
        try:
            self._chunk(": openvchat events\n\n")    # promptly, before any pacing
            while True:
                pending = session.events_since(cursor)
                if pending:
                    event = pending[0]               # one a tick: the pace is the server's
                    cursor = event["n"]
                    payload = {"jsonrpc": "2.0", "method": "notifications/vchat/event",
                               "params": {"session": sid, "event": event}}
                    self._chunk(f"id: {cursor}\nevent: message\n"
                                f"data: {json.dumps(payload, ensure_ascii=False)}\n\n")
                    sent += 1
                    emitted_at = time.monotonic()
                    if count is not None and sent >= count:
                        break
                elif session.closed:
                    break
                elif time.monotonic() - emitted_at >= SSE_HEARTBEAT_SECONDS:
                    self._chunk(": ping\n\n")
                    emitted_at = time.monotonic()
                time.sleep(interval)
            self.wfile.write(b"0\r\n\r\n")
            self.wfile.flush()
        except (BrokenPipeError, ConnectionResetError, OSError):
            pass                                     # the reader went away
        self.close_connection = True


class _Httpd(ThreadingHTTPServer):
    def handle_error(self, request, client_address):
        error = sys.exc_info()[1]
        print(f"http: {client_address} went away: {error}", file=sys.stderr)


def make_server(host, port, mcp, token=None, public_host=None, manager=None):
    """A ThreadingHTTPServer for mcp (a server.Server), not yet serving."""
    if not is_loopback(host) and not token:
        raise ValueError(f"refusing to bind {host} without a token: pass --http-token "
                         f"or set OPENVCHAT_HTTP_TOKEN")
    if public_host and not token:
        # A tunnel delivers the internet's requests to a loopback listener, so loopback alone
        # proves nothing once a public name is allowed in.
        raise ValueError(f"refusing to accept {public_host} without a token: pass --http-token "
                         f"or set OPENVCHAT_HTTP_TOKEN")
    httpd = _Httpd((host, int(port)), _Handler)
    httpd.daemon_threads = True
    httpd.mcp = mcp
    httpd.token = token or None
    httpd.manager = manager
    allowed = set(LOOPBACK)
    if public_host:
        allowed.add(public_host.strip().lower())
    if host and not is_loopback(host) and host not in ("0.0.0.0", "::"):
        allowed.add(host.strip().lower().strip("[]"))
    httpd.allowed_hosts = allowed
    return httpd


def serve_http(host, port, mcp, token=None, public_host=None, manager=None):
    httpd = make_server(host, port, mcp, token=token, public_host=public_host, manager=manager)
    bound_host, bound_port = httpd.server_address[:2]
    print(f"OpenVChat MCP over HTTP at http://{bound_host}:{bound_port}/mcp "
          f"({len(mcp.tools)} tools, {'bearer token required' if token else 'no token'}). "
          f"Events: GET /mcp?session=<id>. Health: /health.", file=sys.stderr)
    try:
        httpd.serve_forever()
    finally:
        httpd.server_close()
