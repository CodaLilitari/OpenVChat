"""Tests for the WebSocket-to-IRC gateway (Emscripten browser client transport)."""

from __future__ import annotations

import base64
import importlib.util
import os
import socket
import sys
import tempfile
import time
import unittest
from pathlib import Path

from openvchat_mcp import presence
from vchatfmt import chatproto

REPO_ROOT = Path(__file__).resolve().parents[2]
_GW_SPEC = importlib.util.spec_from_file_location(
    "ws_irc_gateway", REPO_ROOT / "tools" / "ws_irc_gateway.py"
)
assert _GW_SPEC and _GW_SPEC.loader
ws_irc_gateway = importlib.util.module_from_spec(_GW_SPEC)
_GW_SPEC.loader.exec_module(ws_irc_gateway)


def _free_port() -> int:
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    p = s.getsockname()[1]
    s.close()
    return p


class WsIrcGatewayTests(unittest.TestCase):
    def test_ws_client_and_presence_interop_through_miniircd(self):
        import shutil
        import subprocess

        try:
            import miniircd  # noqa: F401

            bootstrap = (
                "import socket, miniircd; "
                "_orig = socket.getfqdn; "
                "socket.getfqdn = lambda n='': 'localhost' if n in ('', '127.0.0.1', '::1') else _orig(n); "
                "miniircd.main()"
            )
            cmd = [sys.executable, "-c", bootstrap]
        except ImportError:
            exe = shutil.which("miniircd")
            if not exe:
                self.skipTest("miniircd is not installed")
            cmd = [exe]

        irc_port = _free_port()
        extra = ["--setuid", "root"] if hasattr(os, "geteuid") and os.geteuid() == 0 else []
        with tempfile.TemporaryDirectory() as state_dir:
            ircd = subprocess.Popen(
                cmd + ["--listen", "127.0.0.1", "--ports", str(irc_port), "--state-dir", state_dir] + extra,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
            )
            self.addCleanup(ircd.wait, timeout=5)
            self.addCleanup(ircd.terminate)
            deadline = time.time() + 15
            while time.time() < deadline:
                try:
                    socket.create_connection(("127.0.0.1", irc_port), timeout=1).close()
                    break
                except OSError:
                    time.sleep(0.05)

            gw = ws_irc_gateway.WsIrcGateway(
                listen_host="127.0.0.1",
                listen_port=0,
                irc_host="127.0.0.1",
                irc_port=irc_port,
            )
            gw.start()
            self.addCleanup(gw.stop)

            # Connect a standard presence.Session on IRC
            sess = presence.Session("127.0.0.1", port=irc_port, nick="NativeBot", avatar="Duggan.png")
            sess.connect(timeout=10)
            self.addCleanup(sess.close)
            sess.join("#V-ChatLobby")

            # Connect a raw RFC 6455 WebSocket client through the gateway (simulating Emscripten client)
            ws = socket.create_connection(("127.0.0.1", gw.bound_port), timeout=5)
            self.addCleanup(ws.close)
            key = base64.b64encode(os.urandom(16)).decode("ascii")
            ws.sendall(
                (
                    f"GET / HTTP/1.1\r\n"
                    f"Host: 127.0.0.1:{gw.bound_port}\r\n"
                    f"Upgrade: websocket\r\n"
                    f"Connection: Upgrade\r\n"
                    f"Sec-WebSocket-Key: {key}\r\n"
                    f"Sec-WebSocket-Version: 13\r\n"
                    f"Sec-WebSocket-Protocol: binary\r\n\r\n"
                ).encode("ascii")
            )
            hdr = b""
            while b"\r\n\r\n" not in hdr:
                hdr += ws.recv(4096)
            self.assertIn(b"101 Switching Protocols", hdr)
            self.assertIn(ws_irc_gateway.ws_accept_key(key).encode("ascii"), hdr)

            def ws_send_line(raw_bytes: bytes) -> None:
                ws.sendall(ws_irc_gateway.ws_encode_client_frame(raw_bytes + b"\r\n", opcode=0x2))

            ws_send_line(b"NICK WebUser")
            ws_send_line(b"USER web 0 * :OpenVChat Web")
            ws_send_line(b"JOIN #V-ChatLobby")

            # Send binary X-VCHAT avatar + place + chat over binary WebSocket frame!
            av_ctcp = chatproto.ctcp(
                chatproto.CTCP_TAG,
                chatproto.encode_avatar(chatproto.AvatarNote(file="Cat.png", address=0, extra=0)),
            )
            pl_ctcp = chatproto.ctcp(
                chatproto.CTCP_TAG,
                chatproto.encode_place(chatproto.Place(x=2.5, y=1.5, z=-1.0, heading=64)),
            )
            ws_send_line(b"PRIVMSG #V-ChatLobby :" + av_ctcp)
            ws_send_line(b"PRIVMSG #V-ChatLobby :" + pl_ctcp)
            ws_send_line(b"PRIVMSG #V-ChatLobby :hello from browser websocket")

            # Verify NativeBot on IRC receives WebUser's binary place, avatar, and chat!
            end = time.time() + 8
            saw_chat = False
            while time.time() < end:
                for ev in sess.events_since(0):
                    if ev.get("kind") == "said" and "hello from browser websocket" in ev.get("text", ""):
                        saw_chat = True
                m = sess.members.get("webuser")
                if saw_chat and m and m.avatar == "Cat.png" and m.place is not None:
                    break
                time.sleep(0.05)

            self.assertTrue(saw_chat, "NativeBot did not receive chat from WebSocket client")
            m = sess.members.get("webuser")
            self.assertIsNotNone(m)
            self.assertEqual(m.avatar, "Cat.png")
            self.assertIsNotNone(m.place)
            self.assertAlmostEqual(m.place.x, 2.5, places=2)

            # Verify reply from NativeBot arrives back over WebSocket as binary frame
            sess.say("welcome browser user")
            ws.settimeout(5.0)
            received = bytearray()
            t_end = time.time() + 5.0
            while time.time() < t_end and b"welcome browser user" not in received:
                frame = ws_irc_gateway.ws_read_frame(ws)
                if frame is None:
                    break
                op, payload = frame
                if op in (0x1, 0x2):
                    received.extend(payload)
            self.assertIn(b"welcome browser user", received)


class WsIrcGatewayGuardTests(unittest.TestCase):
    """Who may use the gateway, and what it does with odd frames. No IRC server needed."""

    def setUp(self):
        self.upstream = socket.create_server(("127.0.0.1", 0))
        self.addCleanup(self.upstream.close)
        self.upstream.settimeout(5)

    def _gateway(self, **options):
        gw = ws_irc_gateway.WsIrcGateway(
            listen_port=0, irc_host="127.0.0.1", irc_port=self.upstream.getsockname()[1], **options)
        gw.start()
        self.addCleanup(gw.stop)
        return gw

    def _open(self, gw, origin=None):
        ws = socket.create_connection(("127.0.0.1", gw.bound_port), timeout=5)
        self.addCleanup(ws.close)
        ws.sendall((f"GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                    + (f"Origin: {origin}\r\n" if origin else "")
                    + "Sec-WebSocket-Key: AAAAAAAAAAAAAAAAAAAAAA==\r\nSec-WebSocket-Version: 13\r\n\r\n").encode())
        answer = b""
        while b"\r\n\r\n" not in answer:
            chunk = ws.recv(4096)
            if not chunk:
                break
            answer += chunk
        return ws, int(answer.split()[1])

    def test_only_pages_on_this_computer_unless_told_otherwise(self):
        gw = self._gateway()
        for origin, status in ((None, 101), ("http://localhost:8000", 101), ("http://127.0.0.1:8000", 101),
                               ("https://elsewhere.example", 403), ("null", 403),
                               ("https://localhost.elsewhere.example", 403)):
            self.assertEqual(self._open(gw, origin)[1], status, origin)
        named = self._gateway(allowed_origins=["https://chat.example"])
        self.assertEqual(self._open(named, "https://chat.example")[1], 101)
        self.assertEqual(self._open(named, "https://elsewhere.example")[1], 403)
        self.assertEqual(self._open(self._gateway(allowed_origins=["*"]), "https://elsewhere.example")[1], 101)

    def test_split_messages_arrive_whole_and_unmasked_ones_end_the_connection(self):
        ws, status = self._open(self._gateway())
        self.assertEqual(status, 101)
        irc, _ = self.upstream.accept()
        self.addCleanup(irc.close)
        irc.settimeout(5)
        frame = ws_irc_gateway.ws_encode_client_frame
        first = bytearray(frame(b"NICK ", opcode=0x1))
        first[0] &= 0x7F                                             # more to come
        ws.sendall(bytes(first) + frame(b"Pip\r\n", opcode=0x0))
        got = b""
        while not got.endswith(b"\n"):
            got += irc.recv(100)
        self.assertEqual(got, b"NICK Pip\r\n")
        ws.sendall(ws_irc_gateway.ws_encode_frame(b"QUIT\r\n"))      # a server's frame, unmasked
        self.assertEqual(irc.recv(100), b"")


if __name__ == "__main__":
    unittest.main()
