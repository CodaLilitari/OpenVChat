#!/usr/bin/env python3
"""Zero-dependency RFC 6455 WebSocket-to-IRC gateway for OpenVChat's Emscripten client.

Bridges binary or text WebSocket frames from a browser client to a configured
upstream IRC server (plain TCP or TLS) so browser users share the exact same
V-Chat 2.0 IRC channels and binary X-VCHAT CTCP messages as desktop clients.

Security defaults:
  - Binds 127.0.0.1 by default.
  - Connects ONLY to the single configured --irc-host / --irc-port upstream
    (never acts as an open proxy).
  - Supports optional --origin allowlist.

Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
"""

from __future__ import annotations

import argparse
import base64
import hashlib
import select
import signal
import socket
import socketserver
import ssl
import struct
import sys
import threading
from typing import Optional, Tuple

WS_MAGIC = b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
MAX_WS_FRAME = 65536


def ws_accept_key(sec_key: str) -> str:
    digest = hashlib.sha1(sec_key.strip().encode("ascii") + WS_MAGIC).digest()
    return base64.b64encode(digest).decode("ascii")


def ws_encode_frame(payload: bytes, opcode: int = 0x2) -> bytes:
    """Encode an unmasked server-to-client RFC 6455 frame (default: binary 0x2)."""
    n = len(payload)
    first = 0x80 | (opcode & 0x0F)
    if n < 126:
        hdr = struct.pack("!BB", first, n)
    elif n < 65536:
        hdr = struct.pack("!BBH", first, 126, n)
    else:
        hdr = struct.pack("!BBQ", first, 127, n)
    return hdr + payload


def ws_encode_client_frame(payload: bytes, opcode: int = 0x2, mask_key: bytes = b"\x12\x34\x56\x78") -> bytes:
    """Encode a masked client-to-server RFC 6455 frame (used by tests/clients)."""
    n = len(payload)
    first = 0x80 | (opcode & 0x0F)
    if n < 126:
        hdr = struct.pack("!BB", first, 0x80 | n)
    elif n < 65536:
        hdr = struct.pack("!BBH", first, 0x80 | 126, n)
    else:
        hdr = struct.pack("!BBQ", first, 0x80 | 127, n)
    masked = bytes(b ^ mask_key[i & 3] for i, b in enumerate(payload))
    return hdr + mask_key + masked


def _recv_exact(sock: socket.socket, n: int) -> Optional[bytes]:
    buf = bytearray()
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            return None
        buf.extend(chunk)
    return bytes(buf)


def ws_read_frame(sock: socket.socket) -> Optional[Tuple[int, bytes]]:
    """Read a single RFC 6455 WebSocket frame. Returns (opcode, payload) or None on EOF."""
    hdr = _recv_exact(sock, 2)
    if not hdr:
        return None
    b0, b1 = hdr[0], hdr[1]
    opcode = b0 & 0x0F
    masked = bool(b1 & 0x80)
    length = b1 & 0x7F
    if length == 126:
        ext = _recv_exact(sock, 2)
        if not ext:
            return None
        length = struct.unpack("!H", ext)[0]
    elif length == 127:
        ext = _recv_exact(sock, 8)
        if not ext:
            return None
        length = struct.unpack("!Q", ext)[0]
    if length > MAX_WS_FRAME:
        return None
    mask = _recv_exact(sock, 4) if masked else None
    if masked and mask is None:
        return None
    payload = _recv_exact(sock, length) if length > 0 else b""
    if payload is None:
        return None
    if masked and mask is not None:
        payload = bytes(b ^ mask[i & 3] for i, b in enumerate(payload))
    return opcode, payload


class WsIrcGateway:
    """Threaded RFC 6455 WebSocket -> IRC TCP/TLS gateway."""

    def __init__(
        self,
        listen_host: str = "127.0.0.1",
        listen_port: int = 8081,
        irc_host: str = "127.0.0.1",
        irc_port: int = 6667,
        irc_tls: bool = False,
        allowed_origin: str = "",
    ):
        self.listen_host = listen_host
        self.listen_port = listen_port
        self.irc_host = irc_host
        self.irc_port = irc_port
        self.irc_tls = irc_tls
        self.allowed_origin = allowed_origin
        self._srv: Optional[socketserver.ThreadingTCPServer] = None
        self._thread: Optional[threading.Thread] = None

    @property
    def bound_port(self) -> int:
        assert self._srv is not None
        return self._srv.server_address[1]

    def start(self) -> None:
        gw = self

        class _Server(socketserver.ThreadingTCPServer):
            allow_reuse_address = True
            daemon_threads = True

        class _Handler(socketserver.BaseRequestHandler):
            def handle(self) -> None:
                client: socket.socket = self.request
                client.settimeout(10.0)
                req = bytearray()
                while b"\r\n\r\n" not in req and len(req) < 16384:
                    chunk = client.recv(4096)
                    if not chunk:
                        return
                    req.extend(chunk)
                if b"\r\n\r\n" not in req:
                    return
                header_text = req.split(b"\r\n\r\n", 1)[0].decode("latin1", errors="replace")
                headers = {}
                for line in header_text.splitlines()[1:]:
                    if ":" in line:
                        k, v = line.split(":", 1)
                        headers[k.strip().lower()] = v.strip()

                if gw.allowed_origin and headers.get("origin", "") != gw.allowed_origin:
                    client.sendall(b"HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\n\r\n")
                    return

                sec_key = headers.get("sec-websocket-key")
                if not sec_key:
                    client.sendall(b"HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\n\r\n")
                    return

                proto_hdr = ""
                if "sec-websocket-protocol" in headers:
                    first_proto = headers["sec-websocket-protocol"].split(",")[0].strip()
                    if first_proto:
                        proto_hdr = f"Sec-WebSocket-Protocol: {first_proto}\r\n"

                upstream_raw: Optional[socket.socket] = None
                try:
                    upstream_raw = socket.create_connection(
                        (gw.irc_host, gw.irc_port), timeout=10.0
                    )
                    if gw.irc_tls:
                        ctx = ssl.create_default_context()
                        upstream = ctx.wrap_socket(upstream_raw, server_hostname=gw.irc_host)
                    else:
                        upstream = upstream_raw
                except OSError:
                    if upstream_raw:
                        upstream_raw.close()
                    client.sendall(b"HTTP/1.1 502 Bad Gateway\r\nContent-Length: 0\r\n\r\n")
                    return

                accept = ws_accept_key(sec_key)
                resp = (
                    "HTTP/1.1 101 Switching Protocols\r\n"
                    "Upgrade: websocket\r\n"
                    "Connection: Upgrade\r\n"
                    f"Sec-WebSocket-Accept: {accept}\r\n"
                    f"{proto_hdr}\r\n"
                ).encode("ascii")
                client.sendall(resp)
                client.settimeout(None)
                upstream.settimeout(None)

                stop_evt = threading.Event()

                def pump_irc_to_ws() -> None:
                    try:
                        while not stop_evt.is_set():
                            data = upstream.recv(4096)
                            if not data:
                                break
                            client.sendall(ws_encode_frame(data, opcode=0x2))
                    except OSError:
                        pass
                    finally:
                        stop_evt.set()
                        try:
                            client.shutdown(socket.SHUT_RDWR)
                        except OSError:
                            pass

                t = threading.Thread(target=pump_irc_to_ws, daemon=True)
                t.start()

                try:
                    while not stop_evt.is_set():
                        frame = ws_read_frame(client)
                        if frame is None:
                            break
                        opcode, payload = frame
                        if opcode == 0x8:  # Close
                            try:
                                client.sendall(ws_encode_frame(b"", opcode=0x8))
                            except OSError:
                                pass
                            break
                        if opcode == 0x9:  # Ping -> Pong
                            client.sendall(ws_encode_frame(payload, opcode=0xA))
                        elif opcode in (0x1, 0x2) and payload:
                            upstream.sendall(payload)
                except OSError:
                    pass
                finally:
                    stop_evt.set()
                    try:
                        upstream.shutdown(socket.SHUT_RDWR)
                    except OSError:
                        pass
                    try:
                        upstream.close()
                    except OSError:
                        pass
                    t.join(timeout=2.0)

        self._srv = _Server((self.listen_host, self.listen_port), _Handler)
        self._thread = threading.Thread(
            target=self._srv.serve_forever, name="ws-irc-gateway", daemon=True
        )
        self._thread.start()

    def stop(self) -> None:
        if self._srv is not None:
            self._srv.shutdown()
            self._srv.server_close()
            self._srv = None


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(
        prog="ws_irc_gateway",
        description="WebSocket-to-IRC gateway for OpenVChat Emscripten browser builds",
    )
    ap.add_argument("--host", default="127.0.0.1", help="WebSocket bind host (default: 127.0.0.1)")
    ap.add_argument("--port", type=int, default=8081, help="WebSocket bind port (default: 8081)")
    ap.add_argument("--irc-host", default="127.0.0.1", help="Upstream IRC host")
    ap.add_argument("--irc-port", type=int, default=6667, help="Upstream IRC port")
    ap.add_argument("--irc-tls", action="store_true", help="Connect to upstream IRC over TLS")
    ap.add_argument("--origin", default="", help="Optional Origin allowlist")
    args = ap.parse_args(argv)

    gw = WsIrcGateway(
        listen_host=args.host,
        listen_port=args.port,
        irc_host=args.irc_host,
        irc_port=args.irc_port,
        irc_tls=args.irc_tls,
        allowed_origin=args.origin,
    )
    gw.start()
    print(
        f"OpenVChat WS-IRC gateway listening on ws://{args.host}:{gw.bound_port} "
        f"-> {'ircs' if args.irc_tls else 'irc'}://{args.irc_host}:{args.irc_port}",
        flush=True,
    )
    stop_evt = threading.Event()
    signal.signal(signal.SIGINT, lambda *_: stop_evt.set())
    signal.signal(signal.SIGTERM, lambda *_: stop_evt.set())
    try:
        while not stop_evt.is_set():
            stop_evt.wait(0.5)
    finally:
        gw.stop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
