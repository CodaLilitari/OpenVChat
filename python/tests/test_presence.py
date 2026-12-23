"""Tests for openvchat_mcp.presence: two Sessions in one channel of a tiny in-process IRC server.

    python -m unittest discover -s tests

The fixture speaks just enough IRC for presence.py: registration (001, 433 on a
clash), JOIN with 332/353/366, PRIVMSG/NOTICE relay with the body carried as raw
bytes (X-VCHAT places are binary), PART and QUIT. Nothing leaves 127.0.0.1.
"""
import os
import socketserver
import sys
import tempfile
import threading
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

from vchatfmt import build, chatproto, hotlinks, letters  # noqa: E402
from openvchat_mcp import presence  # noqa: E402


def wait_for(predicate, timeout=5.0, what="condition"):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if predicate():
            return
        time.sleep(0.02)
    raise AssertionError(f"timed out waiting for {what}")


class TinyIrc(socketserver.ThreadingTCPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self):
        super().__init__(("127.0.0.1", 0), _Handler)
        self.port = self.server_address[1]
        self.lock = threading.Lock()
        self.clients = {}          # handler -> {"nick": str, "channels": set, "lock": Lock}
        self.inbox = {}            # nick -> [raw line bytes the client sent]
        self.topics = {}           # channel -> topic text
        self.refused = set()       # channels that answer JOIN with 473
        self.motd = []             # what it tells everyone who connects, as bytes

    def members_of(self, channel):
        with self.lock:
            return [(h, c["nick"]) for h, c in self.clients.items() if channel in c["channels"]]

    def send_to(self, handler, line):
        with self.lock:
            client = self.clients.get(handler)
            lock = client["lock"] if client else None
        if lock is None:
            return
        with lock:
            try:
                handler.request.sendall(line + b"\r\n")
            except OSError:
                pass

    def by_nick(self, nick):
        with self.lock:
            for handler, client in self.clients.items():
                if client["nick"].lower() == nick.lower():
                    return handler
        return None

    def ping(self, token=b"tok42"):
        for handler in list(self.clients):
            self.send_to(handler, b"PING :" + token)

    def inject(self, to_nick, line):
        handler = self.by_nick(to_nick)
        if handler:
            self.send_to(handler, line)

    def rename(self, old, new):
        """A server-side nick change, told to everyone sharing a channel (and to its owner)."""
        handler = self.by_nick(old)
        if handler is None:
            return
        with self.lock:
            channels = set(self.clients[handler]["channels"])
            self.clients[handler]["nick"] = new
        self.inbox[new] = self.inbox.pop(old, [])
        seen = {handler}
        for channel in channels:
            for other, _ in self.members_of(channel):
                seen.add(other)
        for other in seen:
            self.send_to(other, f":{old}!u@localhost NICK :{new}".encode())


class _Handler(socketserver.BaseRequestHandler):
    def handle(self):
        server = self.server
        with server.lock:
            server.clients[self] = {"nick": "", "channels": set(), "lock": threading.Lock()}
        buf = b""
        try:
            while True:
                chunk = self.request.recv(4096)
                if not chunk:
                    break
                buf += chunk
                while b"\n" in buf:
                    line, buf = buf.split(b"\n", 1)
                    line = line.rstrip(b"\r")
                    if line:
                        self._line(line)
        except OSError:
            pass
        finally:
            self._gone(b"QUIT :gone")

    def _nick(self):
        return self.server.clients[self]["nick"]

    def _gone(self, line):
        server = self.server
        with server.lock:
            client = server.clients.pop(self, None)
        if not client or not client["nick"]:
            return
        prefix = f":{client['nick']}!u@localhost ".encode()
        for channel in client["channels"]:
            for handler, _ in server.members_of(channel):
                server.send_to(handler, prefix + line)

    def _welcome(self):
        """Once there are both a name and a USER line."""
        client = self.server.clients[self]
        if client["nick"] and client.pop("user", False):
            self.server.send_to(self, f":tiny 001 {client['nick']} :Welcome to TinyIrc".encode())
            me = client["nick"].encode()
            for line in self.server.motd:
                self.server.send_to(self, b":tiny 372 " + me + b" :" + line)
            self.server.send_to(self, b":tiny 376 " + me + b" :End" if self.server.motd
                                else b":tiny 422 " + me + b" :There is none")

    def _line(self, line):
        server = self.server
        head, sep, body = line.partition(b" :")
        parts = head.split()
        if not parts:
            return
        command = parts[0].decode("ascii", "replace").upper()
        nick = self._nick()
        if nick:
            server.inbox.setdefault(nick, []).append(line)
        if command == "NICK" and len(parts) > 1:
            wanted = parts[1].decode("latin-1")
            if server.by_nick(wanted) is not None:
                server.send_to(self, f":tiny 433 * {wanted} :Nickname is already in use".encode())
            else:
                with server.lock:
                    server.clients[self]["nick"] = wanted
                self._welcome()
        elif command == "USER":
            with server.lock:
                server.clients[self]["user"] = True
            self._welcome()
        elif command == "JOIN" and len(parts) > 1:
            channel = parts[1].decode("latin-1")
            if channel in server.refused:
                server.send_to(self, f":tiny 473 {nick} {channel} :Cannot join channel (+i)".encode())
                return
            with server.lock:
                server.clients[self]["channels"].add(channel)
            server.send_to(self, f":{nick}!u@localhost JOIN {channel}".encode("latin-1"))
            if channel in server.topics:
                server.send_to(self, f":tiny 332 {nick} {channel} :{server.topics[channel]}".encode("cp1252"))
            names = " ".join(name for _, name in server.members_of(channel))
            server.send_to(self, f":tiny 353 {nick} = {channel} :{names}".encode("latin-1"))
            server.send_to(self, f":tiny 366 {nick} {channel} :End of NAMES".encode("latin-1"))
            for handler, _ in server.members_of(channel):
                if handler is not self:
                    server.send_to(handler, f":{nick}!u@localhost JOIN {channel}".encode("latin-1"))
        elif command in ("PRIVMSG", "NOTICE") and len(parts) > 1:
            target = parts[1].decode("latin-1")
            out = f":{nick}!u@localhost {command} {target} :".encode("latin-1") + (body if sep else b"")
            if target.startswith(("#", "&")):
                for handler, _ in server.members_of(target):
                    if handler is not self:            # presence records its own speech locally
                        server.send_to(handler, out)
            else:
                handler = server.by_nick(target)
                if handler is not None:
                    server.send_to(handler, out)
        elif command == "PART" and len(parts) > 1:
            channel = parts[1].decode("latin-1")
            with server.lock:
                server.clients[self]["channels"].discard(channel)
            for handler, _ in server.members_of(channel):
                server.send_to(handler, f":{nick}!u@localhost PART {channel}".encode("latin-1"))
        elif command == "PING":
            server.send_to(self, b":tiny PONG :" + (parts[1] if len(parts) > 1 else b""))
        elif command == "QUIT":
            self._gone(b"QUIT :" + (body if sep else b""))
            self.request.close()


def fast_presence(test):
    """Walks and line pacing at test speed; restores the module constants afterwards."""
    saved = (presence.SEND_GAP, presence.STEP_SECONDS, presence.WALK_SPEED)
    presence.SEND_GAP, presence.STEP_SECONDS, presence.WALK_SPEED = 0.01, 0.01, 300.0
    test.addCleanup(setattr, presence, "SEND_GAP", saved[0])
    test.addCleanup(setattr, presence, "STEP_SECONDS", saved[1])
    test.addCleanup(setattr, presence, "WALK_SPEED", saved[2])


def member(session, nick):
    with session.lock:
        return session.members.get(nick.lower())


def kinds(session):
    return [e["kind"] for e in session.new_events()]


class PresenceUnits(unittest.TestCase):
    """Socket-free checks on the line handling."""

    def test_parse_table(self):
        nick, command, params = presence.Session._parse(b":tiny 001 alpha :Welcome")
        self.assertEqual((command, params), ("001", [b"alpha", b"Welcome"]))
        nick, command, params = presence.Session._parse(b":beta!u@h PRIVMSG #room :hi there")
        self.assertEqual((nick, command, params), ("beta", "PRIVMSG", [b"#room", b"hi there"]))
        _, command, params = presence.Session._parse(b"PING :tok42")
        self.assertEqual((command, params), ("PING", [b"tok42"]))

    def test_place_from_unknown_member_lands(self):
        s = presence.Session("127.0.0.1", nick="alpha")
        body = chatproto.ctcp("X-VCHAT", chatproto.encode_place(chatproto.Place(3.0, 1.6, -2.0, 64)))
        s._handle(b":beta!u@h PRIVMSG #room :" + body)
        m = member(s, "beta")
        self.assertIsNotNone(m, "a place from someone not yet in NAMES was dropped")
        self.assertEqual((m.place.x, m.place.z), (3.0, -2.0))

    def test_names_before_own_join_survive(self):
        s = presence.Session("127.0.0.1", nick="alpha")
        s._handle(b":tiny 353 alpha = #room :alpha beta")
        s._handle(b":alpha!u@h JOIN #room")
        self.assertIsNotNone(member(s, "beta"), "our own JOIN wiped the NAMES list")

    def test_malformed_lines_do_not_raise(self):
        s = presence.Session("127.0.0.1", nick="alpha")
        s._handle(b":beta!u@h JOIN")
        s._handle(b":beta!u@h PART")

    def test_gesture_words_are_exact(self):
        s = presence.Session("127.0.0.1", nick="alpha")
        s._handle(b":tiny 353 alpha = #room :alpha beta")
        s._handle(b":beta!u@h PRIVMSG #room :\x01ACTION Waves\x01")
        self.assertEqual(kinds(s), ["action"])
        s._handle(b":beta!u@h PRIVMSG #room :\x01ACTION waves\x01")
        self.assertEqual(kinds(s), ["gesture"])

    def test_resolve_world_hyphenated_channel(self):
        with tempfile.TemporaryDirectory() as root:
            data = os.path.join(root, "RedDen", "Data")
            os.makedirs(data)
            open(os.path.join(data, "world.wdb"), "wb").close()
            s = presence.Session("127.0.0.1", nick="a", worlds_root=root)
            found = s.resolve_world("#V-Chat-RedDen")
            self.assertIsNotNone(found)
            self.assertEqual(os.path.basename(found), "RedDen")
            self.assertIsNotNone(s.resolve_world("#V-ChatRedDen"))

    def test_status_before_connect(self):
        s = presence.Session("127.0.0.1", nick="a")
        self.assertFalse(s.status()["connected"])

    def test_topic_world_name(self):
        self.assertEqual(presence.topic_world("Welcome! v:{-a Lobby }"), "Lobby")
        # The binary's own strings (vchat20.exe 0x0046f9c8/0x0046f9cc): the block
        # closes with "}" and may carry a " -c" token after the world name.
        self.assertEqual(presence.topic_world("v:{-a Lobby}"), "Lobby")
        self.assertEqual(presence.topic_world("v:{-a Lobby -c 1}"), "Lobby")
        # Real V-Chat 2.0 servers put a world.adf URL in `-a` (verified live against vchat20.exe).
        self.assertEqual(
            presence.topic_world("Welcome to Lobby v:{-a http://msvchat.github.io/vchat/worlds/lobby/world.adf}"),
            "lobby",
        )
        self.assertEqual(
            presence.topic_world("v:{-a http://127.0.0.1:18899/Lobby/world.adf -c}"),
            "Lobby",
        )
        self.assertIsNone(presence.topic_world("just chat"))

    def test_stock_vchat20_live_wire_capture(self):
        # Exact X-VCHAT packets captured live from 1998 Microsoft vchat20.exe (2.0.0.220) on Windows 11.
        av_ctcp = b"\x01X-VCHAT \\a\\aU%\\a\xe0\xa8\xc0CLUCK.PNG\x100\x100\x100\x01"
        tag, data = chatproto.split_ctcp(av_ctcp)
        self.assertEqual(tag, "X-VCHAT")
        av = chatproto.decode(data)
        self.assertEqual((av.file, av.extra, av.private), ("CLUCK.PNG", 0, False))

        pl_ctcp = b"\x01X-VCHAT \x100\\aU Xn\x1c\xc1X9\xf4\xbf\x10n\x88m\xc0$\x01"
        tag2, data2 = chatproto.split_ctcp(pl_ctcp)
        self.assertEqual(tag2, "X-VCHAT")
        pl = chatproto.decode(data2)
        self.assertAlmostEqual(pl.x, -9.776939, places=3)
        self.assertAlmostEqual(pl.y, -1.907999, places=3)
        self.assertAlmostEqual(pl.z, -3.711428, places=3)
        self.assertEqual(pl.heading, 36)

    def test_private_avatar_round_trip(self):
        note = chatproto.AvatarNote("Mine.vwp", extra=0x1234, private=True)
        data = chatproto.encode_avatar(note, nick="alpha", channel="#room", key=b"\x07\xf1")
        self.assertEqual(data[0], chatproto.PRIVATE_AVATAR)
        back = chatproto.decode(data, nick="alpha", channel="#room")
        self.assertEqual((back.file, back.extra), ("Mine.vwp", 0x1234))
        wrong = chatproto.decode(data, nick="beta", channel="#room")
        self.assertNotEqual(getattr(wrong, "file", None), "Mine.vwp")
        self.assertTrue(chatproto.decode(data).private)      # no nick: still the placeholder


class _TwoSessions(unittest.TestCase):
    """Two real Sessions in one room of TinyIrc, each knowing where the other is."""

    def setUp(self):
        fast_presence(self)
        self.server = TinyIrc()
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)
        self.alpha = self._session("alpha", "Duggan.png")
        self.beta = self._session("beta", "Cat.png")
        self.alpha.join("#room")
        self.beta.join("#room")
        wait_for(lambda: member(self.alpha, "beta") and member(self.alpha, "beta").place,
                 what="alpha sees beta's place")
        wait_for(lambda: member(self.beta, "alpha") and member(self.beta, "alpha").place,
                 what="beta sees alpha's place")

    def _session(self, nick, avatar):
        s = presence.Session("127.0.0.1", port=self.server.port, nick=nick, avatar=avatar)
        s.connect(timeout=5)
        self.addCleanup(s.close)
        return s


class PresenceLive(_TwoSessions):
    """Two real Sessions talking through TinyIrc (HANDOFF step 1)."""

    def test_mutual_places_and_avatars(self):
        wait_for(lambda: member(self.alpha, "beta") and member(self.alpha, "beta").avatar,
                 what="alpha sees beta's avatar")
        wait_for(lambda: member(self.beta, "alpha") and member(self.beta, "alpha").avatar,
                 what="beta sees alpha's avatar")
        a, b = member(self.alpha, "beta"), member(self.beta, "alpha")
        self.assertEqual(a.avatar, "Cat.png")
        self.assertEqual(b.avatar, "Duggan.png")
        self.assertTrue(a.vchat and b.vchat)

    def test_gesture_chat_and_whisper(self):
        self.alpha.new_events(); self.beta.new_events()
        self.alpha.gesture("wave")
        self.alpha.say("hello room")
        self.alpha.whisper("beta", "just you")
        seen = []                                     # wait() returns at the first event; gather all three
        deadline = time.time() + 5
        while time.time() < deadline and len([e for e in seen if e["kind"] in ("gesture", "said", "whisper")]) < 3:
            seen += self.beta.wait(max(0.0, deadline - time.time()))
        self.assertEqual([e["kind"] for e in seen if e["kind"] in ("gesture", "said", "whisper")],
                         ["gesture", "said", "whisper"])
        gesture = [e for e in seen if e["kind"] == "gesture"][0]
        self.assertEqual(gesture["gesture"], "waves")
        self.assertEqual(member(self.beta, "alpha").last_gesture, "waves")

    def test_face_and_walk_update_the_place(self):
        self.alpha.face(90)                                   # east
        wait_for(lambda: member(self.beta, "alpha").place.heading == 0, what="beta sees alpha face east")
        out = self.alpha.walk_to(5.0, 5.0)
        self.assertEqual(out["me"]["at"], [5.0, 0.0, 5.0])
        wait_for(lambda: (member(self.beta, "alpha").place.x, member(self.beta, "alpha").place.z) == (5.0, 5.0),
                 what="beta sees alpha walk")

    def test_ping_is_answered(self):
        self.server.ping(b"tok42")
        wait_for(lambda: any(b"PONG :tok42" in line for line in self.server.inbox.get("alpha", [])),
                 what="PONG in the server inbox")

    def test_bad_checksum_place_is_ignored(self):
        wait_for(lambda: member(self.beta, "alpha") and member(self.beta, "alpha").place,
                 what="beta sees alpha's place")
        data = bytearray(chatproto.encode_place(chatproto.Place(9.0, 9.0, 9.0, 0)))
        data[3] ^= 1
        self.alpha.send(b"PRIVMSG #room :" + chatproto.ctcp("X-VCHAT", bytes(data)))
        time.sleep(0.3)
        # Alpha may resend its real place meanwhile (a new, equal Place), so compare values, not identity.
        p = member(self.beta, "alpha").place
        self.assertNotEqual((p.x, p.y, p.z, p.heading), (9.0, 9.0, 9.0, 0))

    def test_nick_change_and_part(self):
        self.server.rename("beta", "gamma")
        wait_for(lambda: member(self.alpha, "gamma") is not None, what="rename reaches alpha")
        self.assertEqual(member(self.alpha, "gamma").avatar, "Cat.png")
        self.beta.leave()
        wait_for(lambda: member(self.alpha, "gamma") is None, what="part removes gamma")

    def test_refused_join_raises(self):
        self.server.refused.add("#locked")
        with self.assertRaises(presence.PresenceError):
            self.alpha.join("#locked", timeout=1.0)


HALL = {
    "about": "A test hall.",
    "background": "#101018",
    "entry": {"at": [0, -5], "facing": 0},
    "things": [
        {"kind": "room", "name": "hall", "size": [16, 5, 14], "floor": "#404040", "walls": "#5a3a2a",
         "ceiling": "#202028"},
        {"kind": "box", "name": "altar", "at": [0, 0, 4], "size": [2, 1, 1], "surface": "#c0c0c0", "solid": True},
        {"kind": "portal", "name": "door", "at": [7.9, 0, 0], "size": [1.6, 2.6], "facing": 270,
         "surface": "#8000ff", "server": "127.0.0.1", "channel": "#V-ChatLobby"},
    ],
}

LOBBY = {
    "about": "A test lobby.",
    "background": "#181010",
    "entry": {"at": [0, -3], "facing": 0},
    "things": [
        {"kind": "room", "name": "lobby", "size": [10, 4, 10], "floor": "#304050", "walls": "#6a5a4a",
         "ceiling": "#202028"},
        {"kind": "portal", "name": "away", "at": [4.9, 0, 0], "size": [1.6, 2.6], "facing": 270,
         "surface": "#0080ff", "server": "irc.example.org", "channel": "#V-ChatElsewhere"},
    ],
}


class PresenceRude(_TwoSessions):
    """Long, foreign, crafted and crowded: what a Session does beyond polite small talk."""

    def got(self, session, kind, count=1):
        """The texts of a kind that a session has heard, once there are enough of them."""
        texts = lambda: [e.get("text", "") for e in session.events_since(0) if e["kind"] == kind]     # noqa: E731
        wait_for(lambda: len(texts()) >= count, what=f"{count} {kind}")
        return texts()

    def sent(self, nick, start=b""):
        return [line for line in self.server.inbox.get(nick, []) if line.startswith(start) and b"X-VCHAT" not in line]

    def test_every_language_arrives(self):
        self.alpha.say("Привет 🖤 café")
        self.alpha.say("un café, s’il vous plaît")
        self.assertEqual(self.got(self.beta, "said", 2), ["Привет 🖤 café", "un café, s’il vous plaît"])
        # The original V-Chat reads cp1252, so what that can write goes out that way.
        self.assertIn("PRIVMSG #room :un café, s’il vous plaît".encode("cp1252"), self.sent("alpha"))
        self.server.inject("alpha", ":Zoë!u@h JOIN #room".encode("cp1252"))
        wait_for(lambda: member(self.alpha, "zoë"), what="Zoë")
        self.alpha.whisper("Zoë", "hi")
        wait_for(lambda: self.sent("alpha", b"PRIVMSG Z"), what="the whisper")
        self.assertEqual(self.sent("alpha", b"PRIVMSG Z"), [b"PRIVMSG Zo\xeb :hi"])

    def test_cyrillic_of_1998(self):
        """The original V-Chat on a Russian Windows writes CP1251, and can read nothing else."""
        self.server.inject("alpha", ":Ivan!u@h JOIN #room".encode())
        self.server.inject("alpha", b":Ivan!u@h PRIVMSG #room :" + "Привет всем!".encode("cp1251"))
        self.server.inject("alpha", b":Ivan!u@h PRIVMSG #room :" + "Я".encode("cp1251"))        # by itself it could be ß
        self.assertEqual(self.got(self.alpha, "said", 2), ["Привет всем!", "Я"])
        self.alpha.say("Привет, Иван!")
        self.alpha.say("Привет 🖤")
        # beta never heard Ivan, and still reads both.
        self.assertEqual(self.got(self.beta, "said", 2), ["Привет, Иван!", "Привет 🖤"])
        self.assertEqual(self.sent("alpha", b"PRIVMSG #room"), [b"PRIVMSG #room :" + "Привет, Иван!".encode("cp1251"),
                                                                "PRIVMSG #room :Привет 🖤".encode()])
        # Once somebody here writes UTF-8, nobody is left out by it.
        self.server.inject("alpha", ":Olga!u@h PRIVMSG #room :И тебе привет".encode())
        self.assertEqual(self.got(self.alpha, "said", 5)[-1], "И тебе привет")
        self.alpha.say("Всем")
        wait_for(lambda: "PRIVMSG #room :Всем".encode() in self.sent("alpha"), what="UTF-8")

    def test_a_chosen_alphabet(self):
        gamma = presence.Session("127.0.0.1", port=self.server.port, nick="gamma", code_page=1253)
        gamma.connect(timeout=5)
        self.addCleanup(gamma.close)
        gamma.join("#room")
        self.server.inject("gamma", b":Eleni!u@h PRIVMSG #room :" + "Καλημέρα".encode("cp1253"))
        self.assertEqual(self.got(gamma, "said"), ["Καλημέρα"])
        gamma.say("Καλημέρα κι από εμένα")
        gamma.say("Привет")
        self.got(self.beta, "said", 2)
        self.assertEqual(self.sent("gamma", b"PRIVMSG #room"), [b"PRIVMSG #room :" + "Καλημέρα κι από εμένα".encode("cp1253"),
                                                                "PRIVMSG #room :Привет".encode()])
        with self.assertRaises(presence.PresenceError):
            presence.Session("127.0.0.1", code_page=1)

    def test_avatars_with_any_name(self):
        for avatar in ("Медведь.png", "Zoë.png", "🖤.png"):
            gamma = self._session("gamma" + str(len(avatar)), avatar)
            gamma.join("#room")
            wait_for(lambda: member(self.alpha, gamma.nick) and member(self.alpha, gamma.nick).avatar == avatar, what=avatar)
        # On the wire the first is as a Russian Windows has it.
        self.assertTrue(any("Медведь.png".encode("cp1251") in line for line in self.server.inbox["gamma" + str(len("Медведь.png"))]))

    def test_a_private_avatar_of_somebody_with_another_alphabet(self):
        """Its name is scrambled with the sender's, as bytes."""
        note = chatproto.AvatarNote("Secret.vwp", extra=7, private=True)
        nick = "Иван".encode("cp1251")
        self.server.inject("alpha", b":" + nick + b"!u@h PRIVMSG #room :" + chatproto.ctcp(
            chatproto.CTCP_TAG, chatproto.encode_avatar(note, nick=nick, channel=b"#room")))
        wait_for(lambda: member(self.alpha, "иван") and member(self.alpha, "иван").avatar == "Secret.vwp", what="his avatar")

    def test_a_portal_with_an_old_name(self):
        """A channel in an old world file is an address, and has to stay the bytes that others use."""
        old = "#Кафе".encode("cp1251")
        self.alpha.join("#Кафе", spelled=old)
        self.assertIn(b"JOIN " + old, self.server.inbox["alpha"])
        self.assertEqual(self.alpha.channel, "#Кафе")
        self.alpha.say("тут")
        wait_for(lambda: self.sent("alpha", b"PRIVMSG " + old), what="words for that channel")

    def test_refused_it_stays(self):
        self.server.refused.add("#closed")
        with self.assertRaisesRegex(presence.PresenceError, "#closed"):
            self.alpha.join("#closed", timeout=5)
        self.assertEqual((self.alpha.channel, self.alpha.joined), ("#room", True))
        self.alpha.say("still here")
        self.assertEqual(self.got(self.beta, "said"), ["still here"])

    def test_long_words_arrive_whole(self):
        for words in ("Ж" * 900, " ".join(f"word{i}" for i in range(200)), "é" * 900):
            before = len(self.sent("alpha", b"PRIVMSG beta"))
            self.alpha.whisper("beta", words)
            gap = " " if " " in words else ""
            heard = lambda: [line.split(b" :", 1)[1] for line in self.sent("alpha", b"PRIVMSG beta")[before:]]  # noqa: E731
            wait_for(lambda: gap.join(letters.read(p) for p in heard()) == words, what="all of it")
            parts = heard()
            self.assertGreater(len(parts), 1)
            self.assertTrue(all(len(p) + len(b":alpha!username00@ PRIVMSG beta :") + 63 <= 510 for p in parts))

    def test_nothing_said_becomes_a_command(self):
        before = len(self.server.inbox["alpha"])
        for call in (lambda: self.alpha.whisper("beta :hi\r\nJOIN #elsewhere", "x"),
                     lambda: self.alpha.whisper("beta,#room", "x"),
                     lambda: self.alpha.join("#a\r\nQUIT"),
                     lambda: self.alpha.join("#a,#b"),
                     lambda: self.alpha.send("PRIVMSG #room :a\nQUIT"),
                     lambda: presence.Session("127.0.0.1", self.server.port, nick="a b").connect(timeout=2)):
            with self.assertRaises(presence.PresenceError):
                call()
        self.alpha.say("one\r\nJOIN #elsewhere\x01ACTION waves\x01")
        self.assertEqual(self.got(self.beta, "said"), ["one JOIN #elsewhere ACTION waves "])
        time.sleep(0.1)
        self.assertEqual([line for line in self.server.inbox["alpha"][before:] if b"X-VCHAT" not in line],
                         [b"PRIVMSG #room :one JOIN #elsewhere ACTION waves "])

    def test_a_crowd_does_not_keep_the_server_waiting(self):
        presence.SEND_GAP = 0.3
        for i in range(60):
            self.server.inject("alpha", f":guest{i}!u@h JOIN #room".encode())
        time.sleep(0.5)
        start = time.time()
        self.server.ping(b"still there")
        wait_for(lambda: b"PONG :still there" in self.server.inbox["alpha"], what="the answer")
        self.assertLess(time.time() - start, 1.0)
        time.sleep(1.5)
        told = {line.split()[1] for line in self.server.inbox["alpha"] if b"X-VCHAT" in line}
        self.assertLess(len([t for t in told if t.startswith(b"guest")]), 6)
        self.assertEqual(len(self.alpha.members), 61)

    def test_when_every_name_is_taken_it_gives_up(self):
        self.server.by_nick = lambda nick: object()
        s = presence.Session("127.0.0.1", port=self.server.port, nick="gamma")
        with self.assertRaises(presence.PresenceError) as caught:
            s.connect(timeout=5)
        self.assertIn("nicknames", str(caught.exception))
        self.assertLessEqual(s.nick_tries, 10)

    def test_a_line_without_an_end(self):
        self.server.inject("alpha", b"x" * 300_000)
        self.server.inject("alpha", b":beta!u@h PRIVMSG #room :still here?")
        self.assertEqual(self.got(self.alpha, "said"), ["still here?"])


class PresenceWorlds(unittest.TestCase):
    """Built worlds: entry point, walls, go_to and portals, watched by a second Session."""

    def setUp(self):
        fast_presence(self)
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        build.build_world(HALL, os.path.join(self.tmp.name, "Hall"), self.tmp.name)
        build.build_world(LOBBY, os.path.join(self.tmp.name, "Lobby"), self.tmp.name)
        self.server = TinyIrc()
        # V-Chat decides the world from the topic, not the channel name;
        # #V-ChatHall also resolves by name, so these agree here.
        self.server.topics["#V-ChatHall"] = "v:{-a Hall }"
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)
        # "localhost" on purpose: the Hall portal names 127.0.0.1, which is the same host.
        self.alpha = presence.Session("localhost", port=self.server.port, nick="alpha",
                                      avatar="Duggan.png", worlds_root=self.tmp.name)
        self.beta = presence.Session("127.0.0.1", port=self.server.port, nick="beta",
                                     avatar="Cat.png", worlds_root=self.tmp.name)
        for s in (self.alpha, self.beta):
            s.connect(timeout=5)
            self.addCleanup(s.close)

    def _both_in_hall(self):
        self.alpha.join("#V-ChatHall")
        self.beta.join("#V-ChatHall")
        wait_for(lambda: member(self.beta, "alpha") and member(self.beta, "alpha").place,
                 what="beta sees alpha in the Hall")

    def test_entry_viewpoint_and_world(self):
        out = self.alpha.join("#V-ChatHall")
        self.assertEqual(out["world"], "Hall")
        self.assertEqual(out["me"]["at"], [0.0, 1.6, -5.0])

    def test_wall_blocked_walk(self):
        self._both_in_hall()
        out = self.alpha.walk_to(0.0, 6.0)                    # through the altar at z=3.5..4.5
        self.assertEqual(out["stopped_by"], "a wall")
        self.assertAlmostEqual(out["me"]["at"][2], 3.2, places=1)
        wait_for(lambda: abs(member(self.beta, "alpha").place.z - 3.2) < 0.11,
                 what="beta sees alpha stopped by the altar")

    def test_go_to_stops_close_and_faces_it(self):
        self._both_in_hall()
        out = self.alpha.go_to("altar")
        self.assertEqual(out["me"]["at"], [0.0, 1.6, 2.5])
        self.assertEqual(out["facing"], "north")

    def test_portal_switches_channel_and_world(self):
        self._both_in_hall()
        out = self.alpha.use_portal("portal01")
        self.assertEqual(out["channel"], "#V-ChatLobby")
        self.assertEqual(out["world"], "Lobby")
        self.assertEqual(out["me"]["at"], [0.0, 1.6, -3.0])
        out = self.alpha.use_portal("portal01")               # the Lobby's portal leaves this server
        self.assertEqual(out["server"], "irc.example.org")
        self.assertIn("another server", out["note"])

    def test_topic_picks_the_world(self):
        self.server.topics["#Nowhere"] = "Welcome! v:{-a Lobby }"
        self.alpha.join("#Nowhere")
        wait_for(lambda: self.alpha.world and self.alpha.world.name == "Lobby",
                 what="the topic loads the Lobby")


class RealIrcd(unittest.TestCase):
    """Two Sessions through miniircd, an IRCd nobody here wrote (step 3, headless half).

    Skipped unless miniircd is importable (pip install miniircd). TinyIrc above
    only proves presence against our own reading of IRC; this proves the same
    journey against a real server's registration, NAMES and relay behaviour.
    """

    def test_two_sessions_through_miniircd(self):
        import shutil
        import socket
        import subprocess

        try:
            import miniircd  # noqa: F401
            server_py = miniircd.__file__
        except ImportError:
            exe = shutil.which("miniircd")
            if not exe:
                self.skipTest("miniircd is not installed (pip install miniircd)")
            server_py = None
        fast_presence(self)
        with tempfile.TemporaryDirectory() as state:
            probe = socket.socket()
            probe.bind(("127.0.0.1", 0))
            port = probe.getsockname()[1]
            probe.close()
            cmd = [sys.executable, server_py] if server_py else [exe]
            extra = ["--setuid", "root"] if hasattr(os, "geteuid") and os.geteuid() == 0 else []
            proc = subprocess.Popen(cmd + ["--listen", "127.0.0.1", "--ports", str(port),
                                           "--state-dir", state] + extra,
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            self.addCleanup(proc.wait, timeout=5)
            self.addCleanup(proc.terminate)
            deadline = time.time() + 15
            while True:
                try:
                    socket.create_connection(("127.0.0.1", port), timeout=1).close()
                    break
                except OSError:
                    if time.time() > deadline or proc.poll() is not None:
                        self.fail("miniircd did not start listening")
                    time.sleep(0.1)
            alpha = presence.Session("127.0.0.1", port=port, nick="alpha", avatar="Duggan.png")
            beta = presence.Session("127.0.0.1", port=port, nick="beta", avatar="Cat.png")
            self.addCleanup(alpha.close)
            self.addCleanup(beta.close)
            alpha.connect(timeout=10)
            beta.connect(timeout=10)
            alpha.join("#room")
            beta.join("#room")
            wait_for(lambda: member(alpha, "beta") and member(alpha, "beta").place
                     and member(alpha, "beta").avatar == "Cat.png",
                     timeout=10, what="alpha sees beta through miniircd")
            wait_for(lambda: member(beta, "alpha") and member(beta, "alpha").place
                     and member(beta, "alpha").avatar == "Duggan.png",
                     timeout=10, what="beta sees alpha through miniircd")
            alpha.new_events(); beta.new_events()
            alpha.say("hello from alpha")
            alpha.gesture("wave")
            seen = []
            deadline = time.time() + 10
            while time.time() < deadline and len([e for e in seen if e["kind"] in ("said", "gesture")]) < 2:
                seen += beta.wait(max(0.0, deadline - time.time()))
            self.assertEqual([e["kind"] for e in seen if e["kind"] in ("said", "gesture")],
                             ["said", "gesture"])
            self.assertEqual(member(beta, "alpha").last_gesture, "waves")
            self.assertIn("alpha", [p["nick"] for p in beta.look()["people"]])


if __name__ == "__main__":
    unittest.main()
