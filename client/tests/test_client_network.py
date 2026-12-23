#!/usr/bin/env python3
"""What the client does when the other side is rude, slow, broken or hostile.

Starts the real openvchat-client, headless, against small servers of our own: an IRC server that
says whatever a test wants, and callers of the agent port that are not the user's agent. Only
Python's standard library is needed; the TLS tests also use the openssl program, and skip without it.

    python client/tests/test_client_network.py <path/to/openvchat-client> [unittest options]
"""
import http.client
import json
import os
import shutil
import signal
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.abspath(os.path.join(HERE, "..", "..", "python")))

from vchatfmt import build, chatproto, hotlinks, image, studio  # noqa: E402

CLIENT = None           # set from the command line
WORLDS = None           # a V-Chat folder made for these tests
CHANNEL = "#V-ChatLobby"


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def make_worlds(root):
    """Lobby, with a portal to Den, a portal nobody may use, and links good and bad; Den; and a world in Russian."""
    portal = {"kind": "portal", "server": "127.0.0.1", "size": [1.6, 2.6]}
    lobby = {"entry": {"at": [0, 1.6, -4], "facing": 0}, "things": [
        {"kind": "floor", "name": "floor", "size": [16, 16], "surface": "#64788c"},
        {**portal, "name": "portal01", "at": [5, 0, 5], "channel": "#V-ChatDen"},
        {**portal, "name": "portal02", "at": [-5, 0, 5], "channel": "#V-ChatPrivate"},
        {"kind": "panel", "name": "page", "at": [0, 0, 5], "size": [1, 1], "surface": "#ffffff",
         "link": {"url": "https://example.org/a b", "description": "A page"}},
        {"kind": "panel", "name": "program", "at": [2, 0, 5], "size": [1, 1], "surface": "#ffffff",
         "link": {"url": "https://example.org/", "description": "Not a page"}}]}
    den = {"entry": {"at": [2, 1.6, 3], "facing": 90}, "things": [
        {"kind": "floor", "name": "floor", "size": [16, 16], "surface": "#8c6464"}]}
    for name, spec in (("Lobby", lobby), ("Den", den)):
        build.build_world(spec, os.path.join(root, "Worlds", name), root)
    path = os.path.join(root, "Worlds", "Lobby", "Data", "hotlinks.txt")
    links = hotlinks.load(path)
    for link in links:
        if link.object == "program":
            link.address = "file:///C:/Windows/System32/calc.exe"
    hotlinks.save(links, path)
    observatory = os.path.join(root, "Worlds", "Обсерватория")
    build.build_world({"entry": {"at": [0, 1.6, -4], "facing": 0}, "things": [
        {"kind": "floor", "name": "Пол", "size": [16, 16], "surface": "#202040"},
        {**portal, "name": "portal01", "at": [5, 0, 5], "channel": "#Кафе", "description": "В кафе"},
        {"kind": "panel", "name": "Карта 🖤", "at": [0, 0, 5], "size": [1, 1], "surface": "#ffffff",
         "link": {"url": "https://example.org/", "description": "Карта звёзд"}}]}, observatory, root)
    # As somebody's original V-Chat Author on a Russian Windows would have it: the channel in CP1251 too.
    path = os.path.join(observatory, "Data", "hotlinks.txt")
    with open(path, "rb") as f:
        text = f.read()
    with open(path, "wb") as f:
        f.write(text.replace("#Кафе".encode(), "#Кафе".encode("cp1251")))


class Irc:
    """One client's IRC server. It welcomes and lets in; tests change that and add the rest."""

    def __init__(self, tls=None):
        self.listener = socket.create_server(("127.0.0.1", 0))
        self.port = self.listener.getsockname()[1]
        self.tls = tls
        self.lines = []                     # (when, bytes)
        self.changed = threading.Condition()
        self.sock = None
        self.gone = False
        self.nick = b"?"
        self.refused_channels = {b"#V-ChatPrivate"}
        self.taken = lambda nick: False
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()

    def _run(self):
        buf = b""
        try:
            sock, _ = self.listener.accept()
            if self.tls:
                sock = self.tls.wrap_socket(sock, server_side=True)
            self.sock = sock
            while True:
                chunk = sock.recv(65536)
                if not chunk:
                    break
                buf += chunk
                *whole, buf = buf.split(b"\n")
                for line in whole:
                    self._got(line.rstrip(b"\r"))
        except OSError:
            pass
        with self.changed:
            self.gone = True
            self.changed.notify_all()

    def _got(self, line):
        with self.changed:
            self.lines.append((time.monotonic(), line))
            self.changed.notify_all()
        word, _, rest = line.partition(b" ")
        if word == b"NICK":
            if self.taken(rest):
                self.send(b":irc 433 * " + rest + b" :Nickname is already in use")
            else:
                self.nick = rest
                if any(at.startswith(b"USER") for _, at in self.lines):
                    self.send(b":irc 001 " + rest + b" :Welcome")
        elif word == b"USER" and self.nick != b"?":
            self.send(b":irc 001 " + self.nick + b" :Welcome")
        elif word == b"JOIN":
            if rest in self.refused_channels:
                self.send(b":irc 473 " + self.nick + b" " + rest + b" :Cannot join channel (+i)")
            else:
                self.send(b":" + self.nick + b"!u@h JOIN " + rest)
                self.send(b":irc 353 " + self.nick + b" = " + rest + b" :" + self.nick + b" @Mallory")

    def send(self, line):
        try:
            self.sock.sendall(line + b"\r\n")
        except OSError:
            pass

    def sent(self, start=b"", since=0):
        with self.changed:
            return [line for _, line in self.lines[since:] if line.startswith(start)]

    def chat(self, target, since=0):
        """The plain words sent to a channel or person, as bytes."""
        head = b"PRIVMSG " + target + b" :"
        return [line[len(head):] for line in self.sent(head, since) if b"X-VCHAT" not in line]

    def wait(self, check, seconds=8.0):
        deadline = time.monotonic() + seconds
        with self.changed:
            while not check():
                left = deadline - time.monotonic()
                if left <= 0:
                    raise AssertionError("the client sent only: " + repr([line for _, line in self.lines][-20:]))
                self.changed.wait(left)

    def close(self):
        for s in (self.sock, self.listener):
            if s:
                s.close()


class Client:
    """A headless openvchat-client in the Lobby, with its agent port open."""

    def __init__(self, test, *options, env=None, world="Lobby"):
        self.port = free_port()
        self.token = None
        self.out = tempfile.TemporaryFile()
        self.process = subprocess.Popen(
            [CLIENT, "--headless", "--width", "128", "--height", "96", "--renderer", "classic",
             "--vchat-root", WORLDS, "--world", world, "--agent-port", str(self.port), *options],
            stdout=self.out, stderr=subprocess.STDOUT,
            env={**{k: v for k, v in os.environ.items() if k != "OPENVCHAT_ORIGINALS"}, **(env or {})})
        test.addCleanup(self.stop)
        deadline = time.monotonic() + 30
        while True:
            try:
                socket.create_connection(("127.0.0.1", self.port), 1).close()
                return
            except OSError:
                if self.process.poll() is not None or time.monotonic() > deadline:
                    raise AssertionError("the client did not start: " + self.output())
                time.sleep(0.05)

    def output(self):
        self.out.seek(0)
        return self.out.read().decode("utf-8", "replace")

    def stop(self):
        if self.process.poll() is None:
            self.process.kill()
        self.process.wait(10)
        self.out.close()

    def ask(self, method, path, body=None, headers=None, host=None):
        """(status, bytes) for one request to the agent port."""
        conn = http.client.HTTPConnection("127.0.0.1", self.port, timeout=30)
        try:
            conn.putrequest(method, path, skip_host=True)
            conn.putheader("Host", host or f"127.0.0.1:{self.port}")
            if self.token:
                conn.putheader("Authorization", "Bearer " + self.token)
            for name, value in (headers or {}).items():
                conn.putheader(name, value)
            if body is not None:
                conn.putheader("Content-Length", str(len(body)))
            conn.endheaders(body)
            answer = conn.getresponse()
            return answer.status, answer.read()
        finally:
            conn.close()

    def state(self):
        status, body = self.ask("GET", "/state")
        assert status == 200, body
        return json.loads(body.decode("utf-8"))

    def do(self, op, **more):
        """(status, answer) for a command."""
        status, body = self.ask("POST", "/cmd", json.dumps({"op": op, **more}).encode(),
                                {"Content-Type": "application/json"})
        return status, json.loads(body.decode("utf-8"))

    def wait(self, check, seconds=10.0):
        deadline = time.monotonic() + seconds
        while True:
            state = self.state()
            if check(state):
                return state
            if time.monotonic() > deadline:
                raise AssertionError(f"the client's state stayed {state}")
            time.sleep(0.05)

    def event(self, kind, words="", seconds=10.0):
        """Waits for an event of a kind that has these words in it."""
        found = []

        def check(state):
            found[:] = [e for e in state["events"] if e["kind"] == kind and words in e["text"]]
            return found
        self.wait(check, seconds)
        return found[0]


class AgentPortTests(unittest.TestCase):
    """The port is for the user's agent, not for every web page the user has open."""

    def setUp(self):
        self.client = Client(self)

    def command(self, **options):
        body = b'{"op":"set_camera","mode":"overview"}'
        return self.client.ask("POST", "/cmd", body, options.pop("headers", None), **options)[0]

    def test_other_web_pages_get_nothing(self):
        for headers in ({"Origin": "https://elsewhere.example"}, {"Origin": "null"},
                        {"Origin": "http://localhost.elsewhere.example"}, {"Sec-Fetch-Site": "cross-site"}):
            headers = {"Content-Type": "application/json", **headers}
            self.assertEqual(self.command(headers=headers), 403, headers)
            self.assertEqual(self.client.ask("GET", "/state", headers=headers)[0], 403, headers)
        # A page whose address was made to point at this computer still calls it by its own name.
        self.assertEqual(self.command(host="elsewhere.example"), 403)
        self.assertEqual(self.client.ask("GET", "/state", host=f"elsewhere.example:{self.client.port}")[0], 403)
        self.assertEqual(self.command(headers={"Content-Type": "text/plain"}), 415)
        self.assertEqual(self.client.state()["camera_mode"], "avatar")

        self.assertEqual(self.command(headers={"Origin": "http://localhost:8000"}), 200)
        self.assertEqual(self.client.state()["camera_mode"], "overview")
        self.assertEqual(self.client.ask("GET", "/state", host=f"localhost:{self.client.port}")[0], 200)

    def test_requests_that_make_no_sense(self):
        ask = self.client.ask
        for body in (b"", b"[]", b"{", b'{"op":"say","text":"\\ud"}', b'{"op":"walk","x":1e999}', b"\xff\xfe",
                     b'{"a":' + b"[" * 5000):
            self.assertEqual(ask("POST", "/cmd", body)[0], 400, body[:40])
        self.assertEqual(ask("POST", "/cmd", b" " * 300_000)[0], 413)
        self.assertEqual(ask("GET", "/" + "a" * 20_000)[0], 413)
        self.assertEqual(ask("POST", "/cmd", headers={"Transfer-Encoding": "chunked"})[0], 411)
        self.assertEqual(ask("PUT", "/state")[0], 405)
        self.assertEqual(ask("GET", "/elsewhere")[0], 404)
        self.assertEqual(self.client.do("load_world", world="//elsewhere.example/share/World")[0], 400)
        self.assertEqual(self.client.state()["world"], "Lobby")

    def test_a_refusal_reaches_a_caller_that_is_still_sending(self):
        with socket.create_connection(("127.0.0.1", self.client.port), 10) as s:
            s.sendall(b"POST /cmd HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 400000\r\n\r\n")
            for _ in range(8):
                s.sendall(b" " * 50_000)
                time.sleep(0.03)
            self.assertEqual(s.makefile("rb").readline(), b"HTTP/1.1 413 Content Too Large\r\n")

    def test_a_silent_caller_does_not_hold_up_the_others(self):
        silent = [socket.create_connection(("127.0.0.1", self.client.port), 5) for _ in range(5)]
        try:
            start = time.monotonic()
            self.assertEqual(self.client.state()["world"], "Lobby")
            self.assertLess(time.monotonic() - start, 2)
        finally:
            for s in silent:
                s.close()

    def test_callers_that_hang_up_do_not_end_the_client(self):
        for _ in range(20):
            s = socket.create_connection(("127.0.0.1", self.client.port), 5)
            s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
            s.sendall(b"GET /frame.png HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n")
            time.sleep(0.02)
            s.close()
        self.assertEqual(self.client.state()["world"], "Lobby")

    def test_what_is_seen_is_what_was_just_done(self):
        for mode in ("overview", "avatar") * 5:
            self.assertEqual(self.client.do("set_camera", mode=mode)[0], 200)
            self.assertEqual(self.client.state()["camera_mode"], mode)
        status, png = self.client.ask("GET", "/frame.png")
        self.assertEqual((status, png[:8]), (200, b"\x89PNG\r\n\x1a\n"))

    def test_what_studio_makes(self):
        """A room and an avatar from OpenVChat Studio, with a name of 2026."""
        with tempfile.TemporaryDirectory() as root:
            for folder in ("Worlds", "Shared/Avatars"):
                os.makedirs(os.path.join(root, folder))
            studio.export_world(os.path.join(root, "Worlds"),
                                studio.make_plan("Лунный зал 🌙", "Midnight", True, studio.START))
            strip, _ = studio.make_avatar(studio.CHARACTER_COLORS, "lantern")
            studio.save_png(os.path.join(root, "Shared/Avatars/Люмен.png"), strip)
            client = Client(self, "--vchat-root", root, "--avatar", "Люмен.png", world="Лунный зал 🌙")
            state = client.state()
            self.assertEqual((state["world"], state["me"]["avatar"]), ("Лунный зал 🌙", "Люмен.png"))
            view = image.read_png(client.ask("GET", "/frame.png")[1])
            self.assertGreater(len({view.pixel(x, y) for x in range(0, 128, 4) for y in range(0, 96, 4)}), 12)
            client.stop()                                   # before its folder goes

    def test_a_token_keeps_others_out(self):
        locked = Client(self, env={"OPENVCHAT_AGENT_TOKEN": "Secret"})
        self.assertEqual(locked.ask("GET", "/state")[0], 401)
        for wrong in ("secret", "Secre", "Secret2", ""):
            self.assertEqual(locked.ask("GET", "/state", headers={"Authorization": "Bearer " + wrong})[0], 401, wrong)
        locked.token = "Secret"
        self.assertEqual(locked.state()["world"], "Lobby")

    @unittest.skipIf(os.name == "nt", "Windows has no polite way to end a program without a window")
    def test_a_polite_request_to_end_is_enough(self):
        self.client.process.send_signal(signal.SIGTERM)
        self.assertEqual(self.client.process.wait(5), 0)


class ChatTests(unittest.TestCase):
    def setUp(self):
        self.irc = Irc()
        self.addCleanup(self.irc.close)

    def join(self, *options, **more):
        client = Client(self, "--server", "127.0.0.1", "--port", str(self.irc.port), "--nick", "Pip",
                        "--channel", CHANNEL, *options, **more)
        client.wait(lambda s: s["joined"])
        self.irc.wait(lambda: len(self.irc.sent(b"PRIVMSG " + CHANNEL.encode())) >= 2)     # avatar and place
        return client

    def said(self, count, target=CHANNEL.encode(), since=0):
        self.irc.wait(lambda: len(self.irc.chat(target, since)) >= count)
        return self.irc.chat(target, since)

    def test_every_language_arrives(self):
        client = self.join()
        self.assertEqual(client.do("say", text="Привет 🖤 café")[0], 200)
        self.assertEqual(client.do("say", text="un café, s’il vous plaît")[0], 200)
        first, second = self.said(2)
        self.assertEqual(first.decode("utf-8"), "Привет 🖤 café")
        # What the original V-Chat's own character set can write is written in it, so that it can read it.
        self.assertEqual(second.decode("cp1252"), "un café, s’il vous plaît")
        self.irc.send(b":Mallory!u@h PRIVMSG " + CHANNEL.encode() + " :Здравствуйте 🖤".encode())
        self.irc.send(b":Mallory!u@h PRIVMSG " + CHANNEL.encode() + " :déjà vu".encode("cp1252"))
        client.event("said", "Здравствуйте 🖤")
        client.event("said", "déjà vu")

    def test_cyrillic_of_1998(self):
        """The original V-Chat on a Russian Windows writes CP1251, and can read nothing else."""
        client = self.join()
        here = CHANNEL.encode()
        self.irc.send(b":Ivan!u@h PRIVMSG " + here + b" :" + "Привет всем!".encode("cp1251"))
        self.irc.send(b":Ivan!u@h PRIVMSG " + here + b" :" + "Я".encode("cp1251"))      # by itself it could be ß
        self.irc.send(b":Ivan!u@h PRIVMSG Pip :\x01ACTION " + "машет".encode("cp1251") + b"\x01")
        for kind, words in (("said", "Привет всем!"), ("said", "Я"), ("action", "машет")):
            client.event(kind, words)
        client.do("say", text="Привет, Иван!")
        client.do("say", text="я")
        client.do("say", text="Привет 🖤")
        client.do("say", text="café")
        self.assertEqual(self.said(4), ["Привет, Иван!".encode("cp1251"), "я".encode("cp1251"), "Привет 🖤".encode(),
                                        "café".encode("cp1252")])
        # Once somebody here writes UTF-8, nobody is left out by it.
        self.irc.send(b":Olga!u@h PRIVMSG " + here + " :И тебе привет".encode())
        client.event("said", "И тебе привет")
        client.do("say", text="Всем")
        self.assertEqual(self.said(5)[-1], "Всем".encode())

    def test_a_chosen_alphabet(self):
        client = self.join("--code-page", "1253")
        self.irc.send(b":Eleni!u@h PRIVMSG " + CHANNEL.encode() + b" :" + "Καλημέρα".encode("cp1253"))
        client.event("said", "Καλημέρα")
        client.do("say", text="Καλημέρα κι από εμένα")
        client.do("say", text="Привет")
        self.assertEqual(self.said(2), ["Καλημέρα κι από εμένα".encode("cp1253"), "Привет".encode()])

    def test_the_message_of_the_day(self):
        client = self.join()
        notice = lambda: client.do("motd")[1]["motd"]                       # noqa: E731
        self.irc.sock.sendall(b":irc 375 Pip :News\r\n:irc 37")                # it may arrive in any pieces
        time.sleep(0.1)
        self.irc.sock.sendall(b"2 Pip :\x0304,00Caf\xe9\x03\r\n")
        for line in (b"372 Pip :", b"372 Pip :100% ## \x02local\x02", b"376 Pip :End of notice"):
            self.irc.send(b":irc " + line)
        client.wait(lambda s: notice()["complete"])
        self.assertEqual(notice(), {"heading": "News", "text": "Café\n\n100% ## local", "complete": True})
        # A new one takes its place, up to what anyone would read.
        self.irc.send(b":irc 375 Pip :Updated")
        for _ in range(400):
            self.irc.send(b":irc 372 Pip :a line")
        self.irc.send(b":irc 376 Pip :End")
        client.wait(lambda s: notice()["heading"] == "Updated" and notice()["text"].count("a line") == 256)
        self.assertFalse(notice()["complete"])
        self.irc.send(b":irc 422 Pip :There is none")
        client.wait(lambda s: notice() == {"heading": "", "text": "", "complete": False})
        # It belongs to the connection.
        client.do("leave", disconnect=True)
        self.assertEqual(client.do("motd")[0], 400)

    def test_where_everyone_has_the_original(self):
        """Then emoji become what people wrote before there were any."""
        settings = tempfile.NamedTemporaryFile("w", suffix=".ini", delete=False)
        self.addCleanup(os.unlink, settings.name)
        settings.write("utf8_chat=0\n")
        settings.close()
        client = self.join("--config", settings.name)
        client.do("say", text="🙂 ❤️ 🖤 👩‍🚀 café Я")
        self.assertEqual(self.said(1), [":) <3 :black_heart: :woman_astronaut: café ?".encode("cp1252")])

    def test_a_world_in_russian(self):
        client = self.join(world="Обсерватория")
        state = client.state()
        self.assertEqual(state["world"], "Обсерватория")
        self.assertEqual([(p["object"], p["leads_to"]) for p in state["portals"]], [("portal01", "#Кафе")])
        # The channel's name in the file is where the others are, so it is what we ask for, byte for byte.
        old = "#Кафе".encode("cp1251")
        self.assertEqual(client.do("portal", name="portal01")[1]["channel"], "#Кафе")
        self.assertEqual(self.irc.sent(b"JOIN")[-1], b"JOIN " + old)
        self.assertEqual(client.do("say", text="тут")[0], 200)
        self.said(1, target=old)
        # A topic names a world as web addresses do, and the original in small letters.
        self.irc.send(b":irc 332 Pip " + old + b" :v:{-a http://example.org/worlds/lobby/world.adf}")
        client.wait(lambda s: s["world"] == "Lobby")
        for name in ("%D0%BE%D0%B1%D1%81%D0%B5%D1%80%D0%B2%D0%B0%D1%82%D0%BE%D1%80%D0%B8%D1%8F".encode(), "ОБСЕРВАТОРИЯ".encode("cp1251")):
            self.irc.send(b":irc 332 Pip " + old + b" :v:{-a http://example.org/worlds/" + name + b"/world.adf}")
            client.wait(lambda s: s["world"] == "Обсерватория")
            self.irc.send(b":irc 332 Pip " + old + b" :v:{-a http://example.org/worlds/den/world.adf}")
            client.wait(lambda s: s["world"] == "Den")

    def test_avatars_with_any_name(self):
        client = self.join("--avatar", "Медведь.png")
        self.irc.wait(lambda: any("Медведь.png".encode("cp1251") in line for line in self.irc.sent(b"PRIVMSG")))
        for nick, name in ((b"Mallory", "Кошка.png"), (b"Mallory", "🖤.png")):
            note = chatproto.encode_avatar(chatproto.AvatarNote(name))
            self.irc.send(b":" + nick + b"!u@h PRIVMSG " + CHANNEL.encode() + b" :" + chatproto.ctcp(chatproto.CTCP_TAG, note))
            client.wait(lambda s: any(p.get("avatar") == name for p in s["people"]))

    def test_long_words_arrive_whole(self):
        client = self.join()
        letters, words = "Ж" * 900, " ".join(f"word{i}" for i in range(120))
        self.assertEqual(client.do("say", text=letters)[0], 200)
        self.irc.wait(lambda: len(b"".join(self.irc.chat(CHANNEL.encode()))) == 1800)
        self.assertEqual("".join(p.decode("utf-8") for p in self.irc.chat(CHANNEL.encode())), letters)
        self.assertEqual(client.do("whisper", nick="Mallory", text=words)[0], 200)
        self.irc.wait(lambda: " ".join(p.decode() for p in self.irc.chat(b"Mallory")) == words)
        # The server puts our name in front, and the whole line still has to fit.
        self.assertTrue(all(len(b":Pip!username00@" + b"h" * 63 + b" " + line) <= 510
                            for line in self.irc.sent(b"PRIVMSG")))

    def test_nothing_said_becomes_a_command(self):
        client = self.join()
        count = len(self.irc.sent())
        evil = "Mallory :hi\r\nJOIN #elsewhere"
        self.assertEqual(client.do("whisper", nick=evil, text="x")[0], 400)
        self.assertEqual(client.do("whisper", nick="Mallory,Anna", text="x")[0], 400)
        self.assertEqual(client.do("whisper", nick=CHANNEL, text="x")[0], 400)
        self.assertEqual(client.do("join", channel="#a\r\nQUIT")[0], 400)
        self.assertEqual(client.do("say", text="one\r\nJOIN #elsewhere\0\x01ACTION waves\x01")[0], 200)
        self.irc.wait(lambda: self.irc.chat(CHANNEL.encode(), count))
        self.assertEqual(self.irc.chat(CHANNEL.encode(), count), [b"one  JOIN #elsewhere  ACTION waves "])
        self.assertEqual(self.irc.sent(b"JOIN", count), [])
        self.assertEqual(client.do("connect", server="127.0.0.1\r\nx", port=1)[0], 400)

    def test_the_state_can_always_be_read(self):
        client = self.join()
        here = CHANNEL.encode()
        self.irc.send(b":An\xe9\xff!u@h JOIN " + here)
        self.irc.send(b":An\xe9\xff!u@h PRIVMSG " + here + b" :" + ("Ж" * 250).encode())
        self.irc.send(b":Mallory!u@h PRIVMSG " + here + b" :\xd0\xff\x02\x7f \xf0\x9f\"\\")
        note = chatproto.AvatarNote("café.png", 0, 0)
        self.irc.send(b":Mallory!u@h PRIVMSG " + here + b" :" +
                      chatproto.ctcp(chatproto.CTCP_TAG, chatproto.encode_avatar(note)))
        state = client.wait(lambda s: any(p.get("avatar") for p in s["people"]))
        self.assertIn("café.png", [p.get("avatar") for p in state["people"]])
        client.event("said", "ЖЖЖ")
        # A name is answered in the bytes the server knows it by.
        self.assertEqual(client.do("whisper", nick="Anéÿ", text="hi")[0], 200)
        self.assertEqual(self.said(1, b"An\xe9\xff"), [b"hi"])

    def test_a_crowd_arriving_is_greeted_once(self):
        client = self.join()
        count = len(self.irc.sent())
        for i in range(60):
            self.irc.send(b":guest%d!u@h JOIN %s" % (i, CHANNEL.encode()))
        slowest = 0.0
        end = time.monotonic() + 4
        while time.monotonic() < end:
            start = time.monotonic()
            self.assertEqual(client.do("face", bearing=int(start * 10) % 360)[0], 200)
            slowest = max(slowest, time.monotonic() - start)
        self.assertLess(slowest, 1.5)
        self.assertEqual(len(client.state()["people"]), 61)
        greetings = [line for line in self.irc.sent(b"PRIVMSG", count) if b"X-VCHAT \\a" in line]
        self.assertLess(len(greetings), 8, "avatars announced")
        self.assertTrue(any(line.startswith(b"PRIVMSG " + CHANNEL.encode()) for line in greetings))

    def test_talking_fast_is_slowed_but_the_server_is_answered_at_once(self):
        client = self.join()
        time.sleep(1)
        count = len(self.irc.sent())
        for i in range(14):
            self.assertEqual(client.do("say", text=f"line {i}")[0], 200)
        asked = time.monotonic()
        self.irc.send(b"PING :are you there")
        self.irc.wait(lambda: self.irc.sent(b"PONG", count), 2)
        self.assertLess(time.monotonic() - asked, 1)
        self.said(14, since=count)
        self.assertEqual(self.irc.chat(CHANNEL.encode(), count), [b"line %d" % i for i in range(14)])
        times = [at for at, line in self.irc.lines[count:] if b":line " in line]
        self.assertGreater(times[-1] - times[0], 3)

    def test_strangers_cannot_make_us_flood(self):
        self.join()
        count = len(self.irc.sent())
        for _ in range(100):
            self.irc.send(b":Mallory!u@h PRIVMSG Pip :\x01VERSION\x01")
        time.sleep(3)
        self.assertLess(len(self.irc.sent(b"NOTICE", count)), 15)

    def test_a_line_without_an_end(self):
        client = self.join()
        for _ in range(64):
            self.irc.send(b"x" * 65536 if _ else b"")
            self.irc.sock.sendall(b"y" * 65536)
        self.irc.send(b"")
        self.irc.send(b":Mallory!u@h PRIVMSG " + CHANNEL.encode() + b" :still here?")
        client.event("said", "still here?")

    def test_a_portal_that_is_shut_leaves_us_where_we_are(self):
        client = self.join()
        count = len(self.irc.sent())
        status, answer = client.do("portal", name="portal02")
        self.assertEqual(status, 400)
        self.assertIn("+i", answer["error"])
        state = client.state()
        self.assertEqual((state["channel"], state["world"], state["joined"]), (CHANNEL, "Lobby", True))
        self.assertEqual(self.irc.sent(b"PART", count), [])

    def test_a_portal_takes_us_along(self):
        client = self.join()
        status, state = client.do("portal", name="portal01")
        self.assertEqual((status, state["channel"], state["world"]), (200, "#V-ChatDen", "Den"))
        self.irc.wait(lambda: self.irc.sent(b"PART " + CHANNEL.encode()))
        # What is still said in the room we left is not said here.
        self.irc.send(b":Mallory!u@h PRIVMSG " + CHANNEL.encode() + b" :too late")
        self.irc.send(b":Pip!u@h PART " + CHANNEL.encode())
        self.irc.send(b":Mallory!u@h PRIVMSG #V-ChatDen :welcome")
        client.event("said", "welcome")
        state = client.state()
        self.assertEqual([e for e in state["events"] if "too late" in e["text"]], [])
        self.assertTrue(state["joined"])

    def test_topics_open_worlds_but_not_paths(self):
        client = self.join()
        here = CHANNEL.encode()
        for topic in (rb"v:{-a \\elsewhere.example\share\Den\..}", rb"v:{-a ..}", rb"v:{-a C:}", rb"v:{-a Nowhere}"):
            self.irc.send(b":Mallory!u@h TOPIC " + here + b" :" + topic)
        client.event("notice", "Nowhere")
        self.assertEqual(client.state()["world"], "Lobby")
        self.irc.send(b":Mallory!u@h TOPIC " + here + b" :v:{-a http://example.org/worlds/den/world.adf}")
        client.wait(lambda s: s["world"] == "Den")

    def test_links_open_web_pages_only(self):
        client = self.join()
        self.assertEqual(client.do("portal", name="page")[0], 200)
        client.event("notice", "https://example.org/a%20b")
        self.assertEqual(client.do("portal", name="program")[0], 200)
        client.event("refused", "calc.exe")

    def test_a_name_that_is_taken(self):
        self.irc.taken = lambda nick: nick in (b"Pip", b"Pip_")
        client = self.join()
        self.assertEqual(client.state()["nick"], "Pip__")

    def test_when_every_name_is_taken_it_gives_up(self):
        self.irc.taken = lambda nick: True
        client = Client(self, "--server", "127.0.0.1", "--port", str(self.irc.port), "--nick", "Pip")
        client.event("error", "nickname")
        self.assertLess(len(self.irc.sent(b"NICK")), 12)
        self.assertFalse(client.state()["connecting"])

    def test_everyone_has_a_name_of_their_own(self):
        client = Client(self, "--server", "127.0.0.1", "--port", str(self.irc.port))
        client.wait(lambda s: s["connected"])
        self.assertRegex(client.state()["nick"], r"^Guest\d{4}$")

    def test_the_server_says_why_it_ends(self):
        client = self.join()
        self.irc.send(b"ERROR :Closing Link: too many cats")
        self.irc.sock.shutdown(socket.SHUT_RDWR)
        client.event("disconnected", "too many cats")
        state = client.state()
        self.assertEqual((state["connected"], state["joined"], state["people"]), (False, False, []))
        self.assertIn("too many cats", client.output())

    def test_last_words_are_still_said(self):
        client = self.join()
        self.assertEqual(client.do("say", text="goodbye")[0], 200)
        self.assertEqual(client.do("leave", disconnect=True)[0], 200)
        self.irc.wait(lambda: self.irc.gone)
        lines = self.irc.sent()
        self.assertLess(lines.index(b"PRIVMSG " + CHANNEL.encode() + b" :goodbye"),
                        [line[:4] for line in lines].index(b"QUIT"))

    def test_connecting_does_not_stop_the_window(self):
        deaf = socket.create_server(("127.0.0.1", 0))       # accepts, and never says a word
        self.addCleanup(deaf.close)
        client = Client(self, "--server", "127.0.0.1", "--port", str(deaf.getsockname()[1]))
        start = time.monotonic()
        self.assertTrue(client.state()["connecting"])
        self.assertEqual(client.do("face", bearing=90)[0], 200)
        self.assertLess(time.monotonic() - start, 2)
        status, answer = client.do("connect", server="127.0.0.1", port=free_port())
        self.assertEqual(status, 400)
        self.assertIn("does not answer", answer["error"])


@unittest.skipUnless(shutil.which("openssl"), "the openssl program is not here")
class TlsTests(unittest.TestCase):
    """The password goes to the server that was asked for, or nowhere."""

    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.mkdtemp()
        cls.right = cls.certificate("right", "DNS:localhost,IP:127.0.0.1")
        cls.wrong = cls.certificate("wrong", "DNS:elsewhere.example")

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.folder, ignore_errors=True)

    @classmethod
    def certificate(cls, name, names):
        conf, key, cert = (os.path.join(cls.folder, name + ext) for ext in (".cnf", ".key", ".pem"))
        with open(conf, "w", encoding="ascii") as f:
            f.write("[req]\ndistinguished_name=dn\nx509_extensions=ext\nprompt=no\n[dn]\nCN=OpenVChat test\n"
                    f"[ext]\nsubjectAltName={names}\nbasicConstraints=critical,CA:true\n")
        subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "3", "-config", conf,
                        "-keyout", key, "-out", cert], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        return cert, key

    def server(self, which):
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(*which)
        irc = Irc(context)
        self.addCleanup(irc.close)
        return irc

    def connect(self, irc, *options, trust=None):
        client = Client(self, "--server", "127.0.0.1", "--tls", "--port", str(irc.port), "--nick", "Pip",
                        "--channel", CHANNEL, "--password", "hunter2", *options,
                        env={"SSL_CERT_FILE": trust[0]} if trust else None)
        client.wait(lambda s: s["joined"] or (not s["connecting"] and s["last_error"]))
        if "no TLS" in client.state()["last_error"]:
            self.skipTest("this client was built without TLS")
        return client

    def fingerprint(self, which):
        import hashlib
        with open(which[0], encoding="ascii") as f:
            return hashlib.sha256(ssl.PEM_cert_to_DER_cert(f.read())).hexdigest()

    def test_a_certificate_nobody_vouches_for(self):
        irc = self.server(self.right)
        client = self.connect(irc)
        self.assertIn("cannot be trusted", client.state()["last_error"])
        self.assertEqual(irc.sent(), [])
        self.assertIn(self.fingerprint(self.right), client.output())

    def test_a_trusted_certificate_for_another_server(self):
        irc = self.server(self.wrong)
        client = self.connect(irc, trust=self.wrong)
        self.assertIn("cannot be trusted", client.state()["last_error"])
        self.assertEqual(irc.sent(), [])

    def test_a_trusted_certificate(self):
        irc = self.server(self.right)
        client = self.connect(irc, trust=self.right)
        self.assertTrue(client.state()["joined"], client.state()["last_error"])
        self.assertEqual(irc.sent(b"PASS"), [b"PASS hunter2"])
        # Reading and writing at the same time, a lot of both.
        for i in range(300):
            irc.send(b":Mallory!u@h PRIVMSG " + CHANNEL.encode() + b" :" + b"%d " % i * 90)
        self.assertEqual(client.do("say", text="hello over TLS")[0], 200)
        irc.wait(lambda: b"hello over TLS" in irc.chat(CHANNEL.encode()))
        client.event("said", "299 299")

    def test_a_certificate_the_user_knows(self):
        colons = ":".join(self.fingerprint(self.right)[i:i + 2] for i in range(0, 64, 2)).upper()
        self.assertTrue(self.connect(self.server(self.right), "--tls-pin", colons).state()["joined"])
        irc = self.server(self.wrong)
        self.assertFalse(self.connect(irc, "--tls-pin", colons).state()["joined"])
        self.assertEqual(irc.sent(), [])


if __name__ == "__main__":
    if len(sys.argv) < 2 or sys.argv[1].startswith("-"):
        sys.exit("usage: test_client_network.py <path/to/openvchat-client> [unittest options]")
    CLIENT = os.path.abspath(sys.argv.pop(1))
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as WORLDS:
        make_worlds(WORLDS)
        result = unittest.main(argv=sys.argv, exit=False).result
    sys.exit(0 if result.wasSuccessful() else 1)
