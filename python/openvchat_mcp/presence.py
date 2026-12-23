"""Being in a V-Chat world: an IRC session that speaks V-Chat's avatar messages.

A Session joins a channel the way V-Chat 2.0 does: it announces an avatar and a
place, answers newcomers directly, plays gestures as chat actions and walks by
sending places. It keeps track of everyone else's avatar, place and gestures, and
of what was said, as events an agent can read.

When it knows which world folder a channel shows, it also knows the world: where
avatars arrive, the walls that stop them, the height limits, the portals and links.
"""
import collections
import contextlib
import math
import os
import random
import re
import socket
import ssl
import threading
import time
import urllib.parse

from vchatfmt import chatproto, hotlinks, letters, worldfolder

WALK_SPEED = 3.0          # units a second
STEP_SECONDS = 1.0        # one place message a second while walking, to stay clear of flood limits
SEND_GAP = 0.6            # seconds between lines once the burst allowance is spent
BURST = 4
CLOSE_TO = 1.5            # how far from a thing go_to stops
LINE_BYTES = 510          # an IRC line's length, without its end
MAX_LINE_IN = 16384       # no server sends a longer line
MAX_MEMBERS = 2000
NICK_TRIES = 8
MOTD_LINES = 256
STYLES = re.compile(r"\x03(?:\d{1,2}(?:,\d{1,2})?)?|[\x00-\x08\x0a-\x1f\x7f]")      # IRC's colours, bold and the like


class PresenceError(Exception):
    pass


def to_wire(words, code_page=0, cyrillic=False):
    """Chat as bytes. The original V-Chat knows only the alphabet of its own Windows, so what fits goes out in
    that (code_page, or 0 for Western); anything else ("Привет", emoji) goes as UTF-8. cyrillic: people here
    write that the old way. Readers can tell, see vchatfmt/letters.py."""
    pages = [code_page] if code_page else [letters.WESTERN] + [letters.CYRILLIC] * bool(cyrillic)
    for page in pages:
        data = letters.encode(words, page)
        if data is not None and letters.read(data, code_page, cyrillic) == words:
            return data
    return words.encode("utf-8", "replace")


def split_for_wire(words, room, code_page=0, cyrillic=False):
    """One line of chat as pieces of at most room bytes, parted at spaces where it can be."""
    data = to_wire(words, code_page, cyrillic)
    several = not data.isascii() and data == words.encode("utf-8", "replace")
    pieces = []
    while len(data) > room:
        end = room
        while several and data[end] & 0xC0 == 0x80:         # never through a letter
            end -= 1
        space = data.rfind(b" ", 0, end + 1)
        if space > room // 2:
            pieces.append(data[:space])
            data = data[space + 1:]
        else:
            pieces.append(data[:end])
            data = data[end:]
    if data:
        pieces.append(data)
    return pieces


def _word(name, what):
    """A nickname or channel that cannot turn into more of a command than that."""
    name = str(name)
    if not name or len(name) > 200 or name.startswith(":") or re.search(r"[\x00-\x20,\x7f]", name):
        raise PresenceError(f"{name!r} cannot be {what}")
    return name


class Member:
    def __init__(self, nick):
        self.nick = nick
        self.place = None
        self.avatar = None
        self.last_gesture = None
        self.vchat = False         # has sent V-Chat's own messages

    def as_dict(self, me=None):
        out = {"nick": self.nick, "uses_vchat": self.vchat}
        if self.avatar:
            out["avatar"] = self.avatar
        if self.place:
            p = self.place
            out["at"] = [round(p.x, 2), round(p.y, 2), round(p.z, 2)]
            out["facing"] = worldfolder.compass(p.bearing)
            if me:
                dx, dz = p.x - me.x, p.z - me.z
                out["distance"] = round(math.hypot(dx, dz), 1)
                out["direction"] = worldfolder.compass(worldfolder.bearing(dx, dz)) if out["distance"] > 0.05 else "here"
        if self.last_gesture:
            out["last_gesture"] = self.last_gesture
        return out


def topic_world(topic):
    """The world a channel topic names, or None: V-Chat reads it from a v:{-a <world> block
    in the topic (vchat20.exe 0x00414cff, built by 0x004060ab), never from the channel's name.
    When `-a` holds a world.adf URL (as real V-Chat 2.0 servers send), returns the world's
    folder segment (e.g. `http://.../worlds/lobby/world.adf` -> `lobby`)."""
    if not topic:
        return None
    mark = topic.find("v:{")
    if mark < 0:
        return None
    tokens = topic[mark + 3:].split()
    for i, token in enumerate(tokens[:-1]):
        if token.lower() == "-a":
            raw = tokens[i + 1].rstrip("}").strip()
            if not raw:
                return None
            is_url_or_path = "://" in raw or "/" in raw or "\\" in raw
            if not is_url_or_path:
                return raw
            path = raw
            if "://" in path:
                after = path.split("://", 1)[1]
                path = after.split("/", 1)[1] if "/" in after else ""
            path = path.split("?", 1)[0].split("#", 1)[0]
            parts = [p for p in path.replace("\\", "/").split("/") if p]
            if parts and parts[-1].lower() == "world.adf":
                parts.pop()
            if not parts:
                return None
            # Web addresses write other letters as %D0%9B; a name must not become a way elsewhere by that.
            name = letters.read(urllib.parse.unquote_to_bytes(parts[-1]))
            return parts[-1] if re.search(r"[\x00-\x1f/\\:]", name) else name
    return None


def _crosses(a, b, c, d):
    """Where segment a-b meets segment c-d, as a fraction along a-b, or None."""
    rx, rz = b[0] - a[0], b[1] - a[1]
    sx, sz = d[0] - c[0], d[1] - c[1]
    denom = rx * sz - rz * sx
    if abs(denom) < 1e-12:
        return None
    t = ((c[0] - a[0]) * sz - (c[1] - a[1]) * sx) / denom
    u = ((c[0] - a[0]) * rz - (c[1] - a[1]) * rx) / denom
    return t if 0.0 <= t <= 1.0 and 0.0 <= u <= 1.0 else None


class Session:
    def __init__(self, server, port=6667, nick="agent", avatar=None, password=None, tls=False,
                 worlds_root=None, realname="OpenVChat agent", code_page=0):
        self.server, self.port, self.tls = server, int(port), bool(tls)
        self.nick, self.avatar, self.password = nick, avatar, password
        self.realname = realname
        self.worlds_root = worlds_root
        self.sock = None
        self.lock = threading.RLock()
        self.changed = threading.Condition(self.lock)
        self.events = collections.deque(maxlen=400)
        self.seq = 0
        self.read_upto = 0
        self.registered = False
        self.closed = False
        self.channel = None
        self.joined = False
        self.members = {}
        self.world = None
        self.me = chatproto.Place(0.0, 0.0, 0.0, 64)
        self.sent_times = collections.deque(maxlen=BURST)
        self.pace_lock = threading.Lock()      # held by whoever waits for a turn to talk
        self.send_lock = threading.Lock()      # held only while bytes go out
        if code_page and code_page not in letters.CODE_PAGES:
            raise PresenceError(f"there is no code page {code_page}; it is 0, 874 or 1250 to 1258")
        self.code_page = code_page
        self.old_cyrillic = self.new_cyrillic = False       # how Cyrillic is written here, see _heard()
        self.spelled = {}                      # names as the server spells them, by how we show them
        self.newcomers = []                    # who has not been told our avatar and place yet
        self.nick_tries = 0
        self.refused = None                    # why the last channel would not have us
        self.reader = None
        self.error = None
        self.motd_lines, self.motd_done = [], False         # what the server tells everyone who connects

    # ---- the connection ----------------------------------------------------------------------------

    def connect(self, timeout=20.0):
        _word(self.nick, "a nickname")
        raw = socket.create_connection((self.server, self.port), timeout=timeout)
        if self.tls:
            raw = ssl.create_default_context().wrap_socket(raw, server_hostname=self.server)
        raw.settimeout(None)
        self.sock = raw
        self.reader = threading.Thread(target=self._read_loop, name="vchat-irc", daemon=True)
        self.reader.start()
        threading.Thread(target=self._greet_loop, name="vchat-greet", daemon=True).start()
        if self.password:
            self.send(f"PASS {self.password}")
        self.send(b"NICK " + self._spell(self.nick))
        self.send(f"USER {re.sub(r'[^A-Za-z0-9]', '', self.nick)[:9] or 'agent'} 0 * :{self.realname}")
        deadline = time.time() + timeout
        with self.lock:
            while not self.registered and not self.closed and time.time() < deadline:
                self.changed.wait(0.5)
            if not self.registered:
                raise PresenceError(self.error or f"{self.server} did not welcome us within {timeout:.0f} s")

    def motd(self, seconds=3.0):
        """The server's message of the day, where its house rules often are; "" if it has none."""
        deadline = time.time() + seconds
        with self.lock:
            while not self.motd_done and not self.closed and time.time() < deadline:
                self.changed.wait(max(0.01, deadline - time.time()))
            return "\n".join(self.motd_lines).strip("\n")

    def send(self, line, pace=True):
        """Sends one IRC line, keeping to a few lines a second so servers do not take it for flooding.
        Without pace it goes at once, past whoever is waiting for a turn."""
        data = to_wire(line) if isinstance(line, str) else line
        if any(end in data for end in (b"\r", b"\n", b"\0")):
            raise PresenceError("a line break cannot be part of a message")
        with self.pace_lock if pace else contextlib.nullcontext():
            if pace and len(self.sent_times) == BURST:
                wait = self.sent_times[0] + BURST * SEND_GAP - time.time()
                if wait > 0:
                    time.sleep(wait)
            with self.send_lock:
                if self.closed or self.sock is None:
                    raise PresenceError("not connected")
                self.sock.sendall(data[:LINE_BYTES] + b"\r\n")
            if pace:
                self.sent_times.append(time.time())

    def _show(self, data):
        """A name from the server, as text; remembers its bytes, which are what the server knows it by."""
        name = letters.read(data, self.code_page)
        if not data.isascii():
            if len(self.spelled) > 4096:
                self.spelled.clear()
            self.spelled[name] = data
        return name

    def _spell(self, name):
        return self.spelled.get(name) or name.encode("utf-8", "replace")

    def _heard(self, data):
        """What somebody said. Remembers in which letters people here write Cyrillic, to answer in them."""
        if letters.is_utf8(data):
            words = data.decode("utf-8")
            self.new_cyrillic = self.new_cyrillic or any("\u0400" <= c <= "\u04ff" for c in words)
            return words
        if not self.code_page and letters.looks_cyrillic(data) > 0:
            self.old_cyrillic = True
        return letters.read(data, self.code_page, self.old_cyrillic)

    def _greet_loop(self):
        """Tells newcomers our avatar and place, as V-Chat does; but when many come at once, tells the
        channel, once. Not done while reading: a crowd would keep the server's PING waiting."""
        while True:
            with self.lock:
                while not self.newcomers and not self.closed:
                    self.changed.wait(1.0)
                if self.closed:
                    return
                new, self.newcomers = self.newcomers, []
            try:
                for who in new if len(new) <= 2 else [None]:
                    self._announce(who)
            except (OSError, PresenceError):
                continue

    def close(self, message="Leaving"):
        if self.sock and not self.closed:
            try:
                self.send(f"QUIT :{message}", pace=False)
            except Exception:
                pass
        self.closed = True
        try:
            if self.sock:
                self.sock.close()
        except OSError:
            pass

    # ---- events ------------------------------------------------------------------------------------

    def _event(self, kind, **fields):
        with self.lock:
            self.seq += 1
            fields.update({"n": self.seq, "kind": kind, "time": time.strftime("%H:%M:%S")})
            self.events.append(fields)
            self.changed.notify_all()

    def new_events(self):
        with self.lock:
            out = [e for e in self.events if e["n"] > self.read_upto]
            if out:
                self.read_upto = out[-1]["n"]
            return out

    def events_since(self, n):
        """Events after number n, without moving the look/wait cursor: for readers
        (such as an HTTP event stream) that must not steal events from each other."""
        with self.lock:
            return [e for e in self.events if e["n"] > n]

    def event_number(self):
        """The newest event's number (0 before any), a cursor for events_since."""
        with self.lock:
            return self.seq

    def wait(self, seconds):
        """New events, waiting up to seconds for the first one."""
        deadline = time.time() + max(0.0, seconds)
        with self.lock:
            while self.seq <= self.read_upto and not self.closed and time.time() < deadline:
                self.changed.wait(min(1.0, deadline - time.time()))
        return self.new_events()

    # ---- reading -----------------------------------------------------------------------------------

    def _read_loop(self):
        buf = b""
        endless = False
        try:
            while not self.closed:
                chunk = self.sock.recv(4096)
                if not chunk:
                    break
                buf += chunk
                if b"\n" not in buf and len(buf) > MAX_LINE_IN:
                    buf, endless = b"", True            # pass over it, up to its end
                if endless and b"\n" in buf:
                    buf, endless = buf.split(b"\n", 1)[1], False
                while b"\n" in buf:
                    line, buf = buf.split(b"\n", 1)
                    line = line.rstrip(b"\r")
                    if line:
                        try:
                            self._handle(line)
                        except Exception as error:      # one odd line must not end the session
                            self._event("error", text=f"could not read a line from the server: {error}")
        except OSError as error:
            if not self.closed:
                self.error = str(error)
        with self.lock:
            was = self.closed
            self.closed = True
            self.joined = False
            self.changed.notify_all()
        if not was:
            self._event("disconnected", text=self.error or "the server closed the connection")

    @staticmethod
    def _parse(line):
        prefix = b""
        if line.startswith(b":"):
            prefix, _, line = line[1:].partition(b" ")
        trailing = None
        if b" :" in line:
            line, _, trailing = line.partition(b" :")
        params = line.split()
        if trailing is not None:
            params.append(trailing)
        command = params[0].decode("ascii", "replace").upper() if params else ""
        return letters.read(prefix.split(b"!", 1)[0]), command, params[1:]

    def _same(self, a, b):
        return a.lower() == b.lower()

    def _same_server(self, server):
        """Is a portal's server the one this session is on? localhost and 127.0.0.1 are one host,
        and an empty server in a hotlink means this one."""
        local = ("localhost", "127.0.0.1", "::1", "[::1]")
        server = (server or "").strip().lower()
        if not server:
            return True
        if server in local and self.server.lower() in local:
            return True
        return self._same(server, self.server)

    def _handle(self, line):
        _, command, params = self._parse(line)
        sender = line[1:].split(b" ", 1)[0].split(b"!", 1)[0] if line.startswith(b":") else b""
        nick = self._show(sender)
        text = self._show
        if command == "PING":
            self.send(b"PONG :" + (params[-1] if params else b""), pace=False)
        elif command == "001":
            with self.lock:
                if params:
                    self.nick = text(params[0])
                self.registered = True
                self.changed.notify_all()
        elif command in ("375", "372", "376", "422"):       # its heading, a line, its end, or that there is none
            with self.lock:
                if command == "375":
                    self.motd_lines, self.motd_done = [], False
                elif command == "372" and len(self.motd_lines) < MOTD_LINES and params:
                    self.motd_lines.append(STYLES.sub("", letters.read(params[-1], self.code_page)))
                elif command != "372":
                    self.motd_done = True
                    self.changed.notify_all()
        elif command in ("433", "432"):
            if not self.registered:
                self.nick_tries += 1
                if self.nick_tries > NICK_TRIES:
                    self.error = "the server accepts none of the nicknames tried; choose another one"
                    with self.lock:
                        self.closed = True
                        self.changed.notify_all()
                    self.sock.close()
                    return
                # Short, once the simple way has failed: some servers cut names at nine letters.
                self.nick = self.nick + "_" if self.nick_tries < 3 else f"{self.nick[:5]}{random.randint(100, 999)}"
                self.send(b"NICK " + self._spell(self.nick), pace=False)
        elif command == "ERROR":
            self.error = text(params[-1]) if params else "the server ended the session"
        elif command == "JOIN" and params:
            channel = text(params[0])
            if self._same(nick, self.nick):
                with self.lock:
                    if self.channel is not None and not self._same(self.channel, channel):
                        self.members = {}          # a new channel; NAMES may already have filled this one
                        self.old_cyrillic = self.new_cyrillic = False
                    self.channel, self.joined = channel, True
                    self.changed.notify_all()
            else:
                with self.lock:
                    if len(self.members) < MAX_MEMBERS:
                        self.members[nick.lower()] = Member(nick)
                        self.newcomers.append(nick)         # see _greet_loop
                self._event("arrived", who=nick)
        elif command == "353" and len(params) >= 4:
            with self.lock:
                for name in params[-1].split()[:MAX_MEMBERS]:
                    name = text(name.lstrip(b"@+%&~."))
                    if name and not self._same(name, self.nick):
                        self.members.setdefault(name.lower(), Member(name))
        elif command in ("PART", "KICK") and params:
            who = text(params[1]) if command == "KICK" and len(params) > 1 else nick
            if not self._same(text(params[0]), self.channel or ""):
                pass                                # the echo of a channel we moved on from
            elif self._same(who, self.nick):
                with self.lock:
                    self.joined = False
                    self.changed.notify_all()
                self._event("left", channel=text(params[0]), by=nick if command == "KICK" else None)
            else:
                with self.lock:
                    self.members.pop(who.lower(), None)
                self._event("left", who=who)
        elif command == "QUIT":
            with self.lock:
                self.members.pop(nick.lower(), None)
            self._event("left", who=nick, why=text(params[-1]) if params else "")
        elif command == "NICK" and params:
            new = text(params[-1])
            with self.lock:
                if self._same(nick, self.nick):
                    self.nick = new
                elif nick.lower() in self.members:
                    m = self.members.pop(nick.lower())
                    m.nick = new
                    self.members[new.lower()] = m
            self._event("renamed", who=nick, now=new)
        elif command in ("332", "TOPIC") and len(params) >= 2:
            # 332 is "<nick> <channel> :<topic>", TOPIC "<channel> :<topic>": the topic is last either way.
            self._topic(letters.read(params[-1]))
        elif command in ("PRIVMSG", "NOTICE") and len(params) >= 2:
            self._message(nick, text(params[0]), params[1], command == "NOTICE", sender)
        elif command in ("401", "404", "473", "474", "475", "471", "403"):
            with self.lock:
                self.refused = letters.read(params[-1]) if params else command
                self.changed.notify_all()
            self._event("refused", text=self.refused)

    def _message(self, nick, target, body, notice, sender):
        to_me = not target.startswith(("#", "&", "%", "+"))
        if not to_me and self.channel and not self._same(target, self.channel):
            return                                  # from the channel we are on our way out of
        member = None
        with self.lock:
            if nick.lower() in self.members:
                member = self.members[nick.lower()]
        found = chatproto.split_ctcp(body)
        if found:
            tag, data = found
            if tag == chatproto.CTCP_TAG:
                note = chatproto.decode(data, nick=sender, channel=self._spell(self.channel or ""))
                if note is None:
                    return
                if member is None:
                    # Their first place can beat the NAMES list that would name them; a real
                    # client's places must not be dropped for arriving early.
                    if not nick or self._same(nick, self.nick):
                        return
                    member = Member(nick)
                    with self.lock:
                        if len(self.members) >= MAX_MEMBERS:
                            return
                        self.members.setdefault(nick.lower(), member)
                        member = self.members[nick.lower()]
                with self.lock:
                    member.vchat = True
                    if isinstance(note, chatproto.Place):
                        first = member.place is None
                        member.place = note
                    else:
                        first = False
                        if note.file:
                            member.avatar = note.file
                        elif note.private:
                            member.avatar = "(a private avatar)"
                if first:
                    self._event("appeared", who=nick, **{"at": [round(note.x, 2), round(note.y, 2), round(note.z, 2)]})
            elif tag == "ACTION":
                words = self._heard(data)
                if words in chatproto.GESTURE_ACTIONS:
                    if member:
                        member.last_gesture = words
                    self._event("gesture", who=nick, gesture=words)
                else:
                    self._event("action", who=nick, text=words, private=to_me)
            elif tag in ("VERSION", "PING") and not notice and sender:
                # Only while there is room to talk, or a stranger could make us flood the server.
                if len(self.sent_times) == BURST and time.time() < self.sent_times[0] + BURST * SEND_GAP:
                    return
                answer = (chatproto.ctcp("PING", data) if tag == "PING" else
                          b"\x01VERSION OpenVChat agent (V-Chat 2.0 protocol)\x01")
                self.send(b"NOTICE " + sender + b" :" + answer)
            return
        said = self._heard(body)
        if notice and not member:
            self._event("notice", who=nick or self.server, text=said)
        elif to_me:
            self._event("whisper", who=nick, text=said)
        else:
            self._event("said", who=nick, text=said)

    # ---- V-Chat's own messages ---------------------------------------------------------------------

    def _vchat(self, target, data):
        self.send(b"PRIVMSG " + self._spell(target) + b" :" + chatproto.ctcp(chatproto.CTCP_TAG, data))

    def _avatar_extra(self):
        """LoadImage's pwChecksum for our avatar file, as a receiver will demand it.

        Only a .vwp has one (chatproto.avatar_extra); it needs the file's bytes,
        looked up as given, then under the worlds root (Avatars, Shared\\Avatars).
        Anything unreadable announces 0, which real clients then reject in favour
        of their default avatar - the same outcome as before this was computed.
        """
        if not self.avatar or not self.avatar.lower().endswith(".vwp"):
            return 0
        base = self.avatar.replace("\\", "/").split("/")[-1]
        candidates = [self.avatar]
        if self.worlds_root:
            candidates += [os.path.join(self.worlds_root, base),
                           os.path.join(self.worlds_root, "Avatars", base),
                           os.path.join(self.worlds_root, "Shared", "Avatars", base)]
        for path in candidates:
            try:
                with open(path, "rb") as f:
                    return chatproto.avatar_extra(self.avatar, f.read())
            except (OSError, ValueError):
                continue
        return 0

    def _announce(self, target=None):
        target = target or self.channel
        if not target:
            return
        if self.avatar:
            # A .vwp avatar travels scrambled, as the client sends it (0x004184cc).
            note = chatproto.AvatarNote(self.avatar, extra=self._avatar_extra(),
                                        private=self.avatar.lower().endswith(".vwp"))
            self._vchat(target, chatproto.encode_avatar(note, nick=self._spell(self.nick),
                                                        channel=self._spell(self.channel)))
        self._vchat(target, chatproto.encode_place(self.me))

    # ---- what an agent can do ----------------------------------------------------------------------

    def _folder_named(self, names):
        if not self.worlds_root:
            return None
        wanted = [n.lower() for n in names if n]
        for folder in worldfolder.find_worlds(self.worlds_root):
            base = folder.rstrip("\\/").replace("\\", "/").split("/")[-1].lower()
            if base in wanted:
                return folder
        return None

    def resolve_world(self, channel):
        """The world folder a channel shows, by the Museum's #V-Chat<World> naming. The real
        client takes the world from the channel topic instead (see _topic); this stays as the
        guess to use before the topic arrives, and for servers that set no V-Chat topic."""
        name = channel.lstrip("#&%+")
        return self._folder_named([name, re.sub(r"(?i)^v-?chat-?", "", name)])

    def _topic(self, topic):
        """A channel topic: when it carries V-Chat's v:{-a <world> block, that world is the one
        the channel shows, so load it (the topic only arrives after the JOIN that guessed)."""
        name = topic_world(topic)
        if not name or (self.world and self._same(self.world.name, name)):
            return
        folder = self._folder_named([name])
        if not folder:
            return
        try:
            world = worldfolder.open_world(folder)
        except Exception:
            return
        with self.lock:
            self.world = world
        self._event("world", world=world.name, text=f"the channel topic shows {world.name}")

    def join(self, channel, world=None, timeout=15.0, spelled=None):
        """Goes to a channel. The old one is left once the new one lets us in. spelled: its name's bytes, when
        a world file has them in an old alphabet."""
        if not channel.startswith(("#", "&", "%", "+")):
            channel = "#" + channel
        _word(channel, "a channel's name")
        if spelled and not re.search(rb"[\x00-\x20,\x7f]", spelled):
            self.spelled[channel] = spelled
        folder = world or self.resolve_world(channel)
        opened = worldfolder.open_world(folder) if folder else None
        old, before = self.channel if self.joined else None, self.world
        with self.lock:
            self.refused = None
            if world or not (old and self._same(old, channel)):
                self.world = opened                 # its topic may name another one before we are done here
        self.send(b"JOIN " + self._spell(channel))
        deadline = time.time() + timeout
        with self.lock:
            while not (self.joined and self.channel and self._same(self.channel, channel)) \
                    and not self.refused and not self.closed and time.time() < deadline:
                self.changed.wait(0.5)
            if not (self.joined and self.channel and self._same(self.channel, channel)):
                self.world = before
                raise PresenceError(f"could not join {channel}" + (f": {self.refused}" if self.refused else ""))
        if old and not self._same(old, channel):
            self.send(b"PART " + self._spell(old))
        self.me = self._entry()
        self._announce()
        self._event("joined", channel=channel, world=self.world.name if self.world else None)
        return self.status()

    def _entry(self):
        if self.world:
            view = self.world.viewpoint("avatar")
            if view:
                p = view["position"]
                return chatproto.Place(p[0], p[1], p[2], chatproto.heading_from_bearing(view["bearing"]))
            w = self.world.world
            return chatproto.Place(0.0, (w.bottom + w.top) / 2 if w.top > w.bottom else 0.0, 0.0, 64)
        return chatproto.Place(0.0, 0.0, 0.0, 64)

    def _need_channel(self):
        if self.closed:
            raise PresenceError("not connected")
        if not self.joined:
            raise PresenceError("not in a channel; join one first")

    @staticmethod
    def _clean(words):
        """One line of plain chat: no line breaks, and no \\x01, which would forge a CTCP message."""
        return " ".join(str(words).replace("\x01", " ").splitlines())

    def _tell(self, target, words, before=b"", after=b""):
        """Words to a channel or person, in as many messages as they need. The server puts our whole
        name in front of each, and the line still has to fit."""
        start = b"PRIVMSG " + self._spell(target) + b" :" + before
        room = max(100, LINE_BYTES - len(start) - len(after) - len(self._spell(self.nick)) - 77)
        old_way = self.old_cyrillic and not self.new_cyrillic
        for piece in split_for_wire(words, room, self.code_page, old_way):
            self.send(start + piece + after)

    def say(self, words):
        self._need_channel()
        words = self._clean(words)
        self._tell(self.channel, words)
        self._event("said", who=self.nick, text=words)

    def whisper(self, nick, words):
        # V-Chat whispers with a plain PRIVMSG to the member (chatwrap.dll 0x10006be0);
        # there is no IRCX WHISPER in either binary.
        if self.closed:
            raise PresenceError("not connected")
        words = self._clean(words)
        self._tell(_word(nick, "a nickname"), words)
        self._event("whispered", to=nick, text=words)

    def gesture(self, name):
        self._need_channel()
        action = chatproto.gesture_action(name)
        if not action:
            raise PresenceError(f"no gesture called {name}; use wave, smile, flirt, shrug, sad, angry or silly")
        self._tell(self.channel, action, b"\x01ACTION ", b"\x01")
        self._event("gesture", who=self.nick, gesture=action)
        return action

    def act(self, words):
        self._need_channel()
        words = self._clean(words)
        self._tell(self.channel, words, b"\x01ACTION ", b"\x01")
        self._event("action", who=self.nick, text=words)

    def face(self, bearing):
        self._need_channel()
        self.me.heading = chatproto.heading_from_bearing(bearing)
        self._vchat(self.channel, chatproto.encode_place(self.me))
        return self.status()

    def _blocked(self, start, end):
        """How far along start-end (0 to 1) the first wall is, or None."""
        if not self.world:
            return None
        first = None
        for w in self.world.world.walls:
            t = _crosses(start, end, (w.x1, w.z1), (w.x2, w.z2))
            if t is not None and (first is None or t < first):
                first = t
        return first

    def walk_to(self, x, z, face_there=True):
        """Walks in a straight line, stopped by the world's walls. Returns where it ended and why."""
        self._need_channel()
        start = (self.me.x, self.me.z)
        end = (float(x), float(z))
        dist = math.hypot(end[0] - start[0], end[1] - start[1])
        stopped = None
        t = self._blocked(start, end)
        if t is not None and dist > 1e-6:
            keep = max(0.0, t * dist - 0.3)
            end = (start[0] + (end[0] - start[0]) * keep / dist, start[1] + (end[1] - start[1]) * keep / dist)
            stopped = "a wall"
            dist = keep
        if dist > 1e-6:
            self.me.heading = chatproto.heading_from_bearing(worldfolder.bearing(end[0] - start[0], end[1] - start[1]))
        steps = max(1, int(math.ceil(dist / (WALK_SPEED * STEP_SECONDS))))
        for i in range(1, steps + 1):
            f = i / steps
            self.me.x = start[0] + (end[0] - start[0]) * f
            self.me.z = start[1] + (end[1] - start[1]) * f
            self._vchat(self.channel, chatproto.encode_place(self.me))
            if i < steps:
                time.sleep(STEP_SECONDS)
        out = self.status()
        out["walked"] = round(dist, 2)
        if stopped:
            out["stopped_by"] = stopped
        return out

    def _thing(self, name):
        if not self.world:
            raise PresenceError("this channel's world is not known; join with its world folder")
        found = self.world.place(name)
        if not found:
            raise PresenceError(f"{self.world.name} has nothing called {name}")
        return found

    def go_to(self, name):
        _, centre, _ = self._thing(name)
        dx, dz = centre[0] - self.me.x, centre[2] - self.me.z
        dist = math.hypot(dx, dz)
        keep = max(0.0, dist - CLOSE_TO)
        x, z = self.me.x + dx * keep / dist if dist else self.me.x, self.me.z + dz * keep / dist if dist else self.me.z
        out = self.walk_to(x, z)
        if dist:
            self.me.heading = chatproto.heading_from_bearing(worldfolder.bearing(dx, dz))
            self._vchat(self.channel, chatproto.encode_place(self.me))
        out["facing"] = worldfolder.compass(self.me.bearing)
        return out

    def use_portal(self, name):
        """Takes a portal: walks up to it, then goes to the channel (and server) it leads to."""
        self._thing(name)
        link = None
        for l in self.world.links:
            if l.kind == hotlinks.PORTAL and l.object.lower() == name.lower():
                link = l
        if not link:
            raise PresenceError(f"{name} is not a portal")
        if not link.enabled:
            raise PresenceError(f"{name} is switched off")
        self.go_to(name)
        if not self._same_server(link.server):
            self._event("portal", text=f"{name} leads to {link.channel} on another server, {link.server}")
            return {"portal": name, "leads_to": link.channel, "server": link.server,
                    "note": "That channel is on another server: connect there to follow it."}
        return self.join(link.channel, spelled=link.spelled_channel())

    def leave(self):
        if self.joined and self.channel:
            self.send(b"PART " + self._spell(self.channel))
        with self.lock:
            self.joined = False

    def status(self):
        with self.lock:
            me = self.me
            out = {"nick": self.nick, "server": f"{self.server}:{self.port}",
                   "connected": self.registered and not self.closed,
                   "channel": self.channel if self.joined else None,
                   "world": self.world.name if self.world else None,
                   "me": {"at": [round(me.x, 2), round(me.y, 2), round(me.z, 2)],
                          "facing": worldfolder.compass(me.bearing), "bearing": round(me.bearing, 1),
                          "avatar": self.avatar}}
        return out

    def look(self, radius=20.0):
        """Who and what is around: everyone in the channel, and the world's things near you."""
        out = self.status()
        with self.lock:
            out["people"] = sorted((m.as_dict(self.me) for m in self.members.values()),
                                   key=lambda m: m.get("distance", 1e9))
        if self.world:
            d = self.world.describe(max_objects=400)
            near = []
            for o in d["objects"]:
                dx, dz = o["at"][0] - self.me.x, o["at"][2] - self.me.z
                dist = math.hypot(dx, dz)
                if dist <= radius:
                    item = {"name": o["name"], "distance": round(dist, 1),
                            "direction": worldfolder.compass(worldfolder.bearing(dx, dz)) if dist > 0.05 else "here"}
                    for key in ("portal", "link", "spins", "animated"):
                        if key in o:
                            item[key] = o[key]
                    near.append(item)
            out["nearby"] = sorted(near, key=lambda i: i["distance"])[:25]
            out["portals"] = [{"object": p["object"], "leads_to": p["channel"], "walk_in": p["walk_in"],
                               "distance": round(math.hypot(p["at"][0] - self.me.x, p["at"][2] - self.me.z), 1)}
                              for p in d["portals"]]
        out["events"] = self.new_events()
        return out
