"""Tests for the HTTP transport: the same MCP server over http.server.

    python -m unittest discover -s tests

Covers the stateless POST /mcp, the token and Host/Origin guards, /health,
presence surviving between requests, and the GET event stream's pacing: a
bare request (no interval_ms, no count) must still be paced by the server
at about 20 events a second, first event promptly. Everything is on
127.0.0.1 with the tiny IRC fixture from test_presence.py.
"""
import http.client
import json
import os
import sys
import tempfile
import threading
import time
import unittest
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

import test_presence  # noqa: E402
from vchatfmt import build  # noqa: E402
from openvchat_mcp import http_transport, presence, tools  # noqa: E402
from openvchat_mcp.server import Server  # noqa: E402

TinyIrc = test_presence.TinyIrc
fast_presence = test_presence.fast_presence
wait_for = test_presence.wait_for
member = test_presence.member


class HttpBase:
    def setUp(self):
        fast_presence(self)
        tools.MANAGER.close_all()
        self.addCleanup(tools.MANAGER.close_all)
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        build.build_world(test_presence.HALL, os.path.join(self.tmp.name, "Hall"), self.tmp.name)
        self.irc = TinyIrc()
        self.irc.topics["#V-ChatHall"] = "v:{-a Hall }"
        self.irc_thread = threading.Thread(target=self.irc.serve_forever, daemon=True)
        self.irc_thread.start()
        self.addCleanup(self.irc.server_close)
        self.addCleanup(self.irc.shutdown)
        self.mcp = Server("openvchat", "test",
                          http_transport.filter_tools(tools.TOOLS, "safe"))
        self.httpd = self.listen(self.mcp)
        self.next_id = 0

    def listen(self, mcp, **kwargs):
        httpd = http_transport.make_server("127.0.0.1", 0, mcp, manager=tools.MANAGER, **kwargs)
        thread = threading.Thread(target=httpd.serve_forever, daemon=True)
        thread.start()
        self.addCleanup(httpd.server_close)
        self.addCleanup(httpd.shutdown)
        return httpd

    def address(self, httpd=None):
        return (httpd or self.httpd).server_address[1]

    def request(self, method, path, body=None, headers=None, httpd=None, raw=False):
        conn = http.client.HTTPConnection("127.0.0.1", self.address(httpd), timeout=10)
        data = body if raw or body is None or isinstance(body, (bytes, str)) \
            else json.dumps(body).encode("utf-8")
        hdrs = dict(headers or {})
        if data is not None and "Content-Type" not in hdrs:
            hdrs["Content-Type"] = "application/json"
        conn.request(method, path, body=data, headers=hdrs)
        reply = conn.getresponse()
        payload = reply.read()
        conn.close()
        return reply.status, payload

    def rpc(self, method, params=None, **kw):
        self.next_id += 1
        message = {"jsonrpc": "2.0", "id": self.next_id, "method": method}
        if params is not None:
            message["params"] = params
        status, payload = self.request("POST", "/mcp", message, **kw)
        self.assertEqual(status, 200, payload)
        return json.loads(payload)

    def tool(self, tool_name, **arguments):
        reply = self.rpc("tools/call", {"name": tool_name, "arguments": arguments})
        return reply["result"]

    def tool_ok(self, tool_name, **arguments):
        out = self.tool(tool_name, **arguments)
        self.assertFalse(out.get("isError"), f"{tool_name}: {out['content'][0]['text']}")
        return out

    def agent_in_hall(self):
        beta = presence.Session("127.0.0.1", port=self.irc.port, nick="beta", avatar="Cat.png",
                                worlds_root=self.tmp.name)
        beta.connect(timeout=5)
        self.addCleanup(beta.close)
        beta.join("#V-ChatHall")
        out = self.tool_ok("vchat_connect", server="127.0.0.1", port=self.irc.port, nick="alpha",
                           avatar="Duggan.png", worlds_root=self.tmp.name, timeout=5)
        sid = out["structuredContent"]["session"]
        self.tool_ok("vchat_join", session=sid, channel="#V-ChatHall")
        me = tools.MANAGER.entry(sid)[1]["session"]
        wait_for(lambda: member(me, "beta") and member(me, "beta").place, what="agent sees beta")
        return sid, me, beta


class HttpRpc(HttpBase, unittest.TestCase):
    def test_health_and_handshake(self):
        status, payload = self.request("GET", "/health")
        self.assertEqual(status, 200)
        health = json.loads(payload)
        self.assertTrue(health["ok"])
        self.assertEqual(health["sessions"], 0)
        init = self.rpc("initialize", {"protocolVersion": "2025-03-26", "capabilities": {},
                                        "clientInfo": {"name": "test", "version": "1"}})["result"]
        self.assertEqual(init["protocolVersion"], "2025-03-26")
        names = [t["name"] for t in self.rpc("tools/list")["result"]["tools"]]
        self.assertIn("vchat_connect", names)          # safe: presence …
        self.assertIn("describe_world", names)         # … and read-only …
        self.assertNotIn("build_world", names)         # … but no file writers
        self.assertNotIn("make_avatar", names)
        self.assertEqual(self.rpc("ping")["result"], {})

    def test_notification_bad_json_and_content_type(self):
        status, _ = self.request("POST", "/mcp",
                                 {"jsonrpc": "2.0", "method": "notifications/initialized"}, raw=False)
        self.assertEqual(status, 202)
        status, payload = self.request("POST", "/mcp", b"{not json", raw=True)
        self.assertEqual(status, 200)
        self.assertEqual(json.loads(payload)["error"]["code"], -32700)
        status, _ = self.request("POST", "/mcp", b"{}", raw=True,
                                 headers={"Content-Type": "text/plain"})
        self.assertEqual(status, 415)
        status, _ = self.request("GET", "/nope")
        self.assertEqual(status, 404)
        status, _ = self.request("DELETE", "/mcp", raw=True)
        self.assertEqual(status, 405)

    def test_foreign_host_is_refused(self):
        conn = http.client.HTTPConnection("127.0.0.1", self.address(), timeout=10)
        conn.putrequest("GET", "/health", skip_host=True)
        conn.putheader("Host", "evil.example")
        conn.endheaders()
        reply = conn.getresponse()
        reply.read()
        conn.close()
        self.assertEqual(reply.status, 403)
        status, _ = self.request("GET", "/health", headers={"Origin": "http://evil.example"})
        self.assertEqual(status, 403)

    def test_token_guards_everything_but_health(self):
        guarded = self.listen(Server("openvchat", "test", tools.TOOLS), token="s3cret")
        status, _ = self.request("POST", "/mcp", {"jsonrpc": "2.0", "id": 1, "method": "ping"},
                                 httpd=guarded)
        self.assertEqual(status, 401)
        status, payload = self.request("POST", "/mcp", {"jsonrpc": "2.0", "id": 2, "method": "ping"},
                                       headers={"Authorization": "Bearer s3cret"}, httpd=guarded)
        self.assertEqual(status, 200)
        self.assertEqual(json.loads(payload)["result"], {})
        status, _ = self.request("GET", "/health", httpd=guarded)
        self.assertEqual(status, 200)

    def test_non_loopback_bind_needs_a_token(self):
        with self.assertRaises(ValueError):
            http_transport.make_server("0.0.0.0", 0, self.mcp)
        with self.assertRaises(ValueError):           # a tunnel makes loopback reachable from anywhere
            http_transport.make_server("127.0.0.1", 0, self.mcp, public_host="example.trycloudflare.com")
        self.assertEqual([t["name"] for t in http_transport.filter_tools(tools.TOOLS, "presence")],
                         [t["name"] for t in tools.TOOLS if t["name"].startswith("vchat_")])


class HttpPresence(HttpBase, unittest.TestCase):
    def test_session_survives_between_requests(self):
        sid, me, beta = self.agent_in_hall()
        looked = self.tool_ok("vchat_look", session=sid, map=False)["structuredContent"]
        self.assertIn("beta", [p["nick"] for p in looked["people"]])
        status, payload = self.request("GET", "/health")
        self.assertEqual(json.loads(payload)["sessions"], 1)
        self.tool_ok("vchat_leave", session=sid)
        status, payload = self.request("GET", "/health")
        self.assertEqual(json.loads(payload)["sessions"], 0)

    def test_wait_and_look_do_not_block_each_other(self):
        sid, me, beta = self.agent_in_hall()
        self.tool_ok("vchat_look", session=sid, map=False)      # drain
        results = {}

        def waiting():
            results["wait"] = self.tool("vchat_wait", session=sid, seconds=5)

        thread = threading.Thread(target=waiting)
        thread.start()
        time.sleep(0.2)
        beta.say("concurrent hello")
        looked = self.tool("vchat_look", session=sid, map=False)
        thread.join(timeout=10)
        self.assertFalse(thread.is_alive())
        heard = [e.get("text") for out in (results.get("wait"), looked) if out and not out.get("isError")
                 for e in out["structuredContent"].get("events", [])]
        self.assertIn("concurrent hello", heard)                # one of them got it; neither wedged

    def open_stream(self, query, headers=None):
        url = f"http://127.0.0.1:{self.address()}/mcp?{query}"
        request = urllib.request.Request(url, headers=headers or {})
        return urllib.request.urlopen(request, timeout=10)

    def test_bare_event_stream_is_server_paced(self):
        sid, me, beta = self.agent_in_hall()
        arrivals = []
        response = self.open_stream(f"session={sid}")          # neither interval_ms nor count
        self.addCleanup(response.close)

        def read_events():
            try:
                while len(arrivals) < 3:
                    line = response.readline()
                    if not line:
                        return
                    if line.startswith(b"data:"):
                        arrivals.append((time.monotonic(), json.loads(line[5:])))
            except OSError:
                return

        reader = threading.Thread(target=read_events, daemon=True)
        reader.start()
        started = time.monotonic()
        for word in ("one", "two", "three"):                   # three events, near enough at once
            beta.say(word)
        reader.join(timeout=10)
        self.assertEqual(len(arrivals), 3, arrivals)
        texts = [a[1]["params"]["event"]["text"] for a in arrivals]
        self.assertEqual(texts, ["one", "two", "three"])
        for arrival in arrivals:
            self.assertEqual(arrival[1]["method"], "notifications/vchat/event")
            self.assertEqual(arrival[1]["params"]["session"], sid)
        self.assertLess(arrivals[0][0] - started, 1.0, "the first event was not prompt")
        gaps = [arrivals[i + 1][0] - arrivals[i][0] for i in range(2)]
        for gap in gaps:
            self.assertGreaterEqual(gap, 0.04, f"events were not paced (~50 ms apart): gaps {gaps}")

    def test_counted_stream_ends_and_since_replays(self):
        sid, me, beta = self.agent_in_hall()
        cursor = me.event_number()
        beta.say("replay one")
        beta.say("replay two")
        wait_for(lambda: len(me.events_since(cursor)) >= 2, what="both says landed")
        with self.open_stream(f"session={sid}&since={cursor}&count=2") as response:
            body = response.read()                              # EOF: count ended the stream
        self.assertEqual(body.count(b"notifications/vchat/event"), 2)
        self.assertIn(b"replay one", body)
        self.assertIn(b"replay two", body)
        status, payload = self.request("GET", "/mcp?session=nope")
        self.assertEqual(status, 400)
        self.assertIn(b"no session nope", payload)


if __name__ == "__main__":
    unittest.main()
