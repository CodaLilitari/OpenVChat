"""A Model Context Protocol server over standard input and output, in plain Python.

Messages are JSON-RPC 2.0, one per line. Only what tools need is here: the
handshake, ping, tools/list and tools/call. Logging goes to standard error, since
standard output carries the protocol.
"""
import json
import sys
import traceback

PROTOCOL_VERSIONS = ("2025-06-18", "2025-03-26", "2024-11-05")


class ToolError(Exception):
    """A tool could not do what was asked; the message goes back to the agent as the tool's result."""


class Server:
    def __init__(self, name, version, tools, instructions=""):
        self.name, self.version = name, version
        self.tools = {t["name"]: t for t in tools}
        self.instructions = instructions
        self.protocol = PROTOCOL_VERSIONS[0]

    # ---- one message ---------------------------------------------------------------------------------

    def handle(self, message, protocol=None):
        """The reply to one parsed message, or None for a notification.

        protocol is the version this one request speaks (the HTTP transport
        passes its MCP-Protocol-Version header); without it, the version the
        last initialize negotiated. Keeping it per request means one Server
        can answer concurrent HTTP requests without the versions mixing."""
        if not isinstance(message, dict) or message.get("jsonrpc") != "2.0":
            return _error(message.get("id") if isinstance(message, dict) else None, -32600, "not a JSON-RPC 2.0 message")
        method, ident = message.get("method"), message.get("id")
        if method is None:
            return None                      # a response to something we never send
        params = message.get("params") or {}
        if ident is None:
            return None                      # notifications: initialized, cancelled, ...
        try:
            if method == "initialize":
                asked = params.get("protocolVersion")
                self.protocol = asked if asked in PROTOCOL_VERSIONS else PROTOCOL_VERSIONS[0]
                return _result(ident, {
                    "protocolVersion": self.protocol,
                    "capabilities": {"tools": {"listChanged": False}},
                    "serverInfo": {"name": self.name, "version": self.version},
                    "instructions": self.instructions,
                })
            if method == "ping":
                return _result(ident, {})
            if method == "tools/list":
                speaking = protocol if protocol in PROTOCOL_VERSIONS else self.protocol
                listed = []
                for t in self.tools.values():
                    item = {k: t[k] for k in ("name", "title", "description", "inputSchema", "annotations") if k in t}
                    if speaking == "2024-11-05":
                        item.pop("title", None)
                    listed.append(item)
                return _result(ident, {"tools": listed})
            if method == "tools/call":
                return _result(ident, self.call(params.get("name"), params.get("arguments") or {}))
            return _error(ident, -32601, f"unknown method {method}")
        except Exception as error:          # a bug of ours: say so, keep serving
            traceback.print_exc(file=sys.stderr)
            return _error(ident, -32603, f"internal error: {error}")

    def call(self, name, arguments):
        tool = self.tools.get(name)
        if tool is None:
            return {"content": [{"type": "text", "text": f"There is no tool named {name}."}], "isError": True}
        missing = [k for k in tool["inputSchema"].get("required", []) if k not in arguments]
        if missing:
            return {"content": [{"type": "text", "text": f"{name} needs: {', '.join(missing)}."}], "isError": True}
        try:
            out = tool["run"](**arguments)
        except ToolError as error:
            return {"content": [{"type": "text", "text": str(error)}], "isError": True}
        except TypeError as error:
            return {"content": [{"type": "text", "text": f"{name}: {error}"}], "isError": True}
        except Exception as error:
            traceback.print_exc(file=sys.stderr)
            return {"content": [{"type": "text", "text": f"{name} failed: {error}"}], "isError": True}
        return out

    # ---- the stream ----------------------------------------------------------------------------------

    def serve(self, stdin=None, stdout=None):
        stdin = stdin or sys.stdin.buffer
        stdout = stdout or sys.stdout.buffer
        for raw in stdin:
            raw = raw.strip()
            if not raw:
                continue
            try:
                message = json.loads(raw)
            except ValueError:
                _send(stdout, _error(None, -32700, "not valid JSON"))
                continue
            if isinstance(message, list):           # a batch, which 2025-03-26 allowed
                replies = [r for r in (self.handle(m) for m in message) if r is not None]
                if replies:
                    _send(stdout, replies)
                continue
            reply = self.handle(message)
            if reply is not None:
                _send(stdout, reply)


def _result(ident, result):
    return {"jsonrpc": "2.0", "id": ident, "result": result}


def _error(ident, code, text):
    return {"jsonrpc": "2.0", "id": ident, "error": {"code": code, "message": text}}


def _send(stdout, message):
    stdout.write(json.dumps(message, ensure_ascii=False, separators=(",", ":")).encode("utf-8") + b"\n")
    stdout.flush()
