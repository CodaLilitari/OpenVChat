"""Tests for Lane C: attaching MCP vchat_* tools to a running SDL3 client bridge."""
import http.server
import json
import os
import sys
import threading
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

from vchatfmt import png8  # noqa: E402
from openvchat_mcp import tools  # noqa: E402
from openvchat_mcp.server import Server  # noqa: E402


class _FakeClientBridge(http.server.ThreadingHTTPServer):
    allow_reuse_address = True

    def __init__(self, token="secret"):
        self.token = token
        self.state = {
            "ok": True,
            "nick": "Vespera",
            "server": "127.0.0.1:6667",
            "connected": True,
            "channel": "#V-ChatLobby",
            "world": "Lobby",
            "renderer": "modern (SDL3 GPU: vulkan)",
            "me": {"at": [0.0, 1.5, 0.0], "bearing": 0.0, "facing": "north", "avatar": "Default.png"},
            "people": [{"nick": "Andrei", "uses_vchat": True, "at": [2.0, 1.5, 3.0],
                        "facing": "south", "distance": 3.6, "direction": "north-east", "avatar": "Duggan.png"}],
            "portals": [{"object": "portal01", "leads_to": "#V-ChatGallery", "walk_in": True, "enabled": True}],
            "events": [{"n": 1, "kind": "said", "time": "12:00:00", "who": "Andrei", "text": "welcome!"}],
        }
        self.commands = []
        img = png8.IndexedImage(4, 4, bytearray(16), [(20, 40, 80)])
        self.png = png8.write(img)
        super().__init__(("127.0.0.1", 0), _BridgeHandler)


class _BridgeHandler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def _auth(self):
        if self.server.token:
            return self.headers.get("Authorization") == f"Bearer {self.server.token}"
        return True

    def do_GET(self):
        if not self._auth():
            self.send_response(401)
            self.end_headers()
            return
        if self.path.startswith("/state") or self.path.startswith("/health"):
            body = json.dumps(self.server.state).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        elif self.path.startswith("/frame.png"):
            body = self.server.png
            self.send_response(200)
            self.send_header("Content-Type", "image/png")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        else:
            self.send_response(404)
            self.end_headers()

    def do_POST(self):
        if not self._auth():
            self.send_response(401)
            self.end_headers()
            return
        length = int(self.headers.get("Content-Length", "0"))
        cmd = json.loads(self.rfile.read(length).decode("utf-8"))
        self.server.commands.append(cmd)
        if cmd.get("op") == "walk":
            self.server.state["me"]["at"] = [cmd["x"], 1.5, cmd["z"]]
        body = json.dumps(self.server.state).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


class ClientBridgeTests(unittest.TestCase):
    def setUp(self):
        tools.MANAGER.close_all()
        self.addCleanup(tools.MANAGER.close_all)
        self.srv = _FakeClientBridge(token="secret")
        self.thread = threading.Thread(target=self.srv.serve_forever, daemon=True)
        self.thread.start()
        self.addCleanup(self.srv.server_close)
        self.addCleanup(self.srv.shutdown)
        self.mcp = Server("openvchat", "test", tools.TOOLS)
        self.url = f"http://127.0.0.1:{self.srv.server_address[1]}"

    def test_attach_look_with_rendered_view_and_drive(self):
        # Wrong token fails cleanly
        bad = self.mcp.call("vchat_attach_client", {"client_url": self.url, "token": "wrong"})
        self.assertTrue(bad.get("isError"))

        # Non-loopback without token is refused
        remote = self.mcp.call("vchat_attach_client", {"client_url": "http://example.org:9000"})
        self.assertTrue(remote.get("isError"))

        # Valid attach succeeds
        attached = self.mcp.call("vchat_attach_client", {"client_url": self.url, "token": "secret"})
        self.assertFalse(attached.get("isError"), attached["content"][0]["text"])
        sid = attached["structuredContent"]["session"]

        # vchat_look returns the client's rendered 3D view as an image content block
        looked = self.mcp.call("vchat_look", {"session": sid, "map": False})
        self.assertFalse(looked.get("isError"), looked["content"][0]["text"])
        self.assertTrue(looked["structuredContent"].get("rendered_view"))
        images = [c for c in looked["content"] if c["type"] == "image"]
        self.assertEqual(len(images), 1)
        self.assertEqual(images[0]["mimeType"], "image/png")

        # Drive client through vchat_say, vchat_gesture, vchat_walk
        self.assertFalse(self.mcp.call("vchat_say", {"session": sid, "text": "hello!"}).get("isError"))
        self.assertFalse(self.mcp.call("vchat_gesture", {"session": sid, "gesture": "wave"}).get("isError"))
        walked = self.mcp.call("vchat_walk", {"session": sid, "x": 3.5, "z": 4.0})
        self.assertFalse(walked.get("isError"))
        self.assertEqual(walked["structuredContent"]["me"]["at"], [3.5, 1.5, 4.0])
        self.assertEqual([c["op"] for c in self.srv.commands], ["say", "gesture", "walk"])


if __name__ == "__main__":
    unittest.main()
