"""Tests for the vchat_* MCP tools: an agent in a world, through Server.call.

    python -m unittest discover -s tests

The agent goes through the MCP tool layer in-process; the other avatar is a
presence.Session of its own, so what the tools claim is checked against what
another client in the channel actually receives. The IRC server and the worlds
are the tiny fixture from test_presence.py. Nothing leaves 127.0.0.1.
"""
import os
import socket
import sys
import tempfile
import threading
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

import test_presence  # noqa: E402
from vchatfmt import build, mapview, worldfolder  # noqa: E402
from openvchat_mcp import presence, tools  # noqa: E402
from openvchat_mcp.server import Server  # noqa: E402

TinyIrc = test_presence.TinyIrc
fast_presence = test_presence.fast_presence
wait_for = test_presence.wait_for
member = test_presence.member


def dead_port():
    probe = socket.socket()
    probe.bind(("127.0.0.1", 0))
    port = probe.getsockname()[1]
    probe.close()
    return port


class McpTools:
    """Shared set-up: TinyIrc, the Hall and Lobby worlds, and Server.call as ask()."""

    def setUp(self):
        fast_presence(self)
        tools.MANAGER.close_all()
        self.addCleanup(tools.MANAGER.close_all)
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        build.build_world(test_presence.HALL, os.path.join(self.tmp.name, "Hall"), self.tmp.name)
        build.build_world(test_presence.LOBBY, os.path.join(self.tmp.name, "Lobby"), self.tmp.name)
        self.irc = TinyIrc()
        self.irc.topics["#V-ChatHall"] = "v:{-a Hall }"
        self.thread = threading.Thread(target=self.irc.serve_forever, daemon=True)
        self.thread.start()
        self.addCleanup(self.irc.server_close)
        self.addCleanup(self.irc.shutdown)
        self.mcp = Server("openvchat", "test", tools.TOOLS)

    def call(self, tool_name, **arguments):
        return self.mcp.call(tool_name, arguments)

    def call_ok(self, tool_name, **arguments):
        out = self.call(tool_name, **arguments)
        self.assertFalse(out.get("isError"), f"{tool_name}: {out['content'][0]['text']}")
        return out

    def connect_ok(self, nick="alpha", **extra):
        out = self.call_ok("vchat_connect", server="127.0.0.1", port=self.irc.port, nick=nick,
                           avatar="Duggan.png", worlds_root=self.tmp.name, timeout=5, **extra)
        return out["structuredContent"]["session"]

    def agent_session(self, sid):
        return tools.MANAGER.entry(sid)[1]["session"]

    def peer(self, nick="beta", channel="#V-ChatHall"):
        other = presence.Session("127.0.0.1", port=self.irc.port, nick=nick, avatar="Cat.png",
                                 worlds_root=self.tmp.name)
        other.connect(timeout=5)
        self.addCleanup(other.close)
        if channel:
            other.join(channel)
        return other

    def peer_gather(self, other, kinds, timeout=5.0):
        import time
        seen, deadline = [], time.time() + timeout
        while time.time() < deadline:
            seen += other.wait(max(0.0, deadline - time.time()))
            if all(any(e["kind"] == k for e in seen) for k in kinds):
                return seen
        raise AssertionError(f"peer never saw {kinds}; saw {[e['kind'] for e in seen]}")


class MessageOfTheDay(McpTools, unittest.TestCase):
    def test_a_server_can_tell_agents_its_rules(self):
        self.irc.motd = [b"\x0304,00Welcome\x03 to the caf\xe9", b"", "Без ботов в #lobby 🖤".encode()]
        out = self.call_ok("vchat_connect", server="127.0.0.1", port=self.irc.port, nick="alpha", timeout=5)
        self.assertEqual(out["structuredContent"]["motd"], "Welcome to the café\n\nБез ботов в #lobby 🖤")
        self.assertIn("Без ботов", out["content"][0]["text"])

    def test_without_one(self):
        out = self.call_ok("vchat_connect", server="127.0.0.1", port=self.irc.port, nick="alpha", timeout=5)
        self.assertEqual(out["structuredContent"]["motd"], "")

    def test_an_endless_one(self):
        self.irc.motd = [b"line"] * 1000
        out = self.call_ok("vchat_connect", server="127.0.0.1", port=self.irc.port, nick="alpha", timeout=5)
        self.assertEqual(out["structuredContent"]["motd"].count("line"), presence.MOTD_LINES)


class PresenceToolsJourney(McpTools, unittest.TestCase):
    def test_full_journey(self):
        beta = self.peer()
        sid = self.connect_ok()
        me = self.agent_session(sid)
        joined = self.call_ok("vchat_join", channel="#V-ChatHall")["structuredContent"]
        self.assertEqual(joined["world"], "Hall")
        self.assertEqual(joined["me"]["at"], [0.0, 1.6, -5.0])
        wait_for(lambda: member(me, "beta") and member(me, "beta").place, what="agent sees beta")
        wait_for(lambda: member(beta, "alpha") and member(beta, "alpha").place, what="beta sees agent")

        looked = self.call_ok("vchat_look")
        data = looked["structuredContent"]
        people = {p["nick"]: p for p in data["people"]}
        self.assertEqual(people["beta"]["avatar"], "Cat.png")
        self.assertIn("at", people["beta"])
        self.assertEqual(looked["content"][-1]["type"], "image")
        markers = {m.get("nick"): m for m in data["markers"]}
        self.assertIn("number", markers["beta"])
        self.assertIn("distance", markers["beta"])
        self.assertTrue(markers["alpha"]["me"])

        beta.new_events()
        self.call_ok("vchat_say", text="hello room")
        self.call_ok("vchat_whisper", nick="beta", text="just you")
        gestured = self.call_ok("vchat_gesture", gesture="wave")["structuredContent"]
        self.assertEqual(gestured["action"], "waves")
        seen = self.peer_gather(beta, ("said", "whisper", "gesture"))
        texts = {(e["kind"], e.get("text") or e.get("gesture")) for e in seen}
        self.assertIn(("said", "hello room"), texts)
        self.assertIn(("whisper", "just you"), texts)
        self.assertIn(("gesture", "waves"), texts)

        goto = self.call_ok("vchat_go_to", name="altar")["structuredContent"]
        self.assertEqual(goto["me"]["at"], [0.0, 1.6, 2.5])
        self.assertEqual(goto["facing"], "north")
        walked = self.call_ok("vchat_walk", x=0, z=6)["structuredContent"]
        self.assertEqual(walked["stopped_by"], "a wall")
        self.assertAlmostEqual(walked["me"]["at"][2], 3.2, places=1)
        wait_for(lambda: abs(member(beta, "alpha").place.z - 3.2) < 0.11, what="beta sees the walk")

        self.call_ok("vchat_look", map=False)          # drain the event cursor
        beta.say("hi alpha")
        heard = self.call_ok("vchat_wait", seconds=5)["structuredContent"]["events"]
        self.assertIn(("said", "hi alpha"), [(e["kind"], e.get("text")) for e in heard])
        quiet = self.call_ok("vchat_wait", seconds=0.2)["structuredContent"]
        self.assertEqual(quiet["events"], [])

        portalled = self.call_ok("vchat_portal", name="portal01")["structuredContent"]
        self.assertEqual(portalled["channel"], "#V-ChatLobby")
        self.assertEqual(portalled["world"], "Lobby")

        left = self.call_ok("vchat_leave")["structuredContent"]
        self.assertTrue(left["disconnected"])
        gone = self.call("vchat_say", session=sid, text="anyone?")
        self.assertTrue(gone["isError"])
        wait_for(lambda: member(beta, "alpha") is None, what="beta sees the agent go")


class PresenceToolsErrors(McpTools, unittest.TestCase):
    def test_tools_list_names_and_hints(self):
        listed = self.mcp.handle({"jsonrpc": "2.0", "id": 1, "method": "tools/list"})["result"]["tools"]
        names = [t["name"] for t in listed]
        for name in ("vchat_connect", "vchat_join", "vchat_look", "vchat_say", "vchat_whisper",
                     "vchat_gesture", "vchat_walk", "vchat_go_to", "vchat_portal", "vchat_wait",
                     "vchat_leave"):
            self.assertIn(name, names)
        by_name = {t["name"]: t for t in listed}
        self.assertTrue(by_name["vchat_look"]["annotations"]["readOnlyHint"])
        self.assertTrue(by_name["vchat_say"]["annotations"]["openWorldHint"])
        self.assertFalse(by_name["vchat_say"]["annotations"]["idempotentHint"])
        self.assertFalse(by_name["describe_world"]["annotations"]["openWorldHint"])

    def test_no_session_and_unknown_session(self):
        out = self.call("vchat_look")
        self.assertTrue(out["isError"])
        self.assertIn("vchat_connect first", out["content"][0]["text"])
        out = self.call("vchat_say", session="nope", text="hi")
        self.assertTrue(out["isError"])
        self.assertIn("no session nope", out["content"][0]["text"])

    def test_museum_server_is_refused(self):
        out = self.call("vchat_connect", server="msvchatsvr.webredirect.org", nick="alpha", timeout=1)
        self.assertTrue(out["isError"])
        self.assertIn("Museum", out["content"][0]["text"])
        self.assertEqual(tools.MANAGER.count(), 0)

    def test_unreachable_server_is_an_error_not_a_crash(self):
        out = self.call("vchat_connect", server="127.0.0.1", port=dead_port(), nick="alpha", timeout=2)
        self.assertTrue(out["isError"])
        self.assertIn("Could not connect", out["content"][0]["text"])
        self.assertEqual(tools.MANAGER.count(), 0)

    def test_needing_a_channel_and_a_real_gesture(self):
        self.connect_ok()
        out = self.call("vchat_say", text="hi")
        self.assertTrue(out["isError"])
        self.assertIn("not in a channel", out["content"][0]["text"])
        self.call_ok("vchat_join", channel="#room")
        out = self.call("vchat_gesture", gesture="dance")
        self.assertTrue(out["isError"])
        self.assertIn("no gesture", out["content"][0]["text"])
        out = self.call("vchat_walk", x="east-ish", z=0)
        self.assertTrue(out["isError"])
        self.assertIn("must be a number", out["content"][0]["text"])

    def test_two_sessions_must_be_named(self):
        first = self.connect_ok(nick="alpha")
        second = self.connect_ok(nick="beta2")
        out = self.call("vchat_look")
        self.assertTrue(out["isError"])
        self.assertIn(first, out["content"][0]["text"])
        named = self.call_ok("vchat_look", session=second)["structuredContent"]
        self.assertEqual(named["nick"], "beta2")

    def test_disconnected_session_asks_for_a_reconnect(self):
        sid = self.connect_ok()
        self.agent_session(sid).close()
        out = self.call("vchat_say", text="hi")
        self.assertTrue(out["isError"])
        self.assertIn("disconnected", out["content"][0]["text"])
        tidied = self.call_ok("vchat_leave", session=sid)["structuredContent"]
        self.assertTrue(tidied["disconnected"])

    def test_look_without_a_world_has_no_map(self):
        out = self.call_ok("vchat_connect", server="127.0.0.1", port=self.irc.port,
                           nick="alpha", timeout=5)
        sid = out["structuredContent"]["session"]
        self.call_ok("vchat_join", session=sid, channel="#room")
        looked = self.call_ok("vchat_look", session=sid)
        self.assertIsNone(looked["structuredContent"]["map"])
        self.assertIn("worlds_root", looked["structuredContent"]["map_note"])
        self.assertNotIn("image", [c["type"] for c in looked["content"]])


class MapOverlay(unittest.TestCase):
    def test_people_are_drawn_on_the_map(self):
        with tempfile.TemporaryDirectory() as tmp:
            build.build_world(test_presence.HALL, os.path.join(tmp, "Hall"), tmp)
            world = worldfolder.open_world(os.path.join(tmp, "Hall"))
            picture, key = mapview.draw(world, 256, people=[
                {"at": [2.0, 1.6, 0.0], "nick": "beta"},
                {"at": [0.0, 1.6, -5.0], "nick": "alpha", "me": True, "bearing": 0.0},
            ])
            plain, plain_key = mapview.draw(world, 256)
            self.assertEqual(plain_key["people"], [])
            bx, by = mapview.to_pixels(key, 2.0, 0.0)
            self.assertEqual(picture.pixel(int(bx), int(by))[:3], mapview.PEOPLE[0])
            ax, ay = mapview.to_pixels(key, 0.0, -5.0)
            self.assertEqual(picture.pixel(int(ax), int(ay))[:3], (255, 255, 255))
            by_nick = {p["nick"]: p for p in key["people"]}
            self.assertEqual(by_nick["beta"]["number"], len(key["numbers"]) + 1)
            self.assertTrue(by_nick["alpha"]["me"])


if __name__ == "__main__":
    unittest.main()
