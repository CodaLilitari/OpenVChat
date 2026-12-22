#!/usr/bin/env python3
"""Autonomous OpenVChat MCP tour-guide agent ("Vespera") for StarlightObservatory.

Apache-2.0 with the OpenVChat AI Attribution Addendum (original example script).

Vespera connects to an IRC server (or attaches to a running 64-bit SDL3
``openvchat-client --agent-port ...``) strictly through OpenVChat's MCP tools,
announces ``Vespera.png``, greets newcomers in ``#StarlightObservatory``,
answers questions about the world's landmarks, plays V-Chat gestures, and leads
visitors on a four-stop guided tour around the rotunda.

Examples:
    # Run a self-contained two-agent local demo (builds the world if needed):
    python examples/starlight_tour_agent.py --demo

    # Host live on a local V-Chat IRC server:
    python examples/starlight_tour_agent.py --server 127.0.0.1 --port 6667 \\
        --worlds-root ~/.local/share/openvchat/demo/Worlds

    # Drive a live 64-bit SDL3 openvchat-client window via its loopback bridge:
    python examples/starlight_tour_agent.py --client-url http://127.0.0.1:9123 \\
        --worlds-root ~/.local/share/openvchat/demo/Worlds
"""

from __future__ import annotations

import argparse
import collections
import os
import socketserver
import sys
import tempfile
import threading
import time
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
PYTHON_DIR = REPO_ROOT / "python"
EXAMPLES_DIR = Path(__file__).resolve().parent
for p in (PYTHON_DIR, EXAMPLES_DIR):
    if str(p) not in sys.path:
        sys.path.insert(0, str(p))

from openvchat_mcp import __version__, presence, tools as mcp_tools  # noqa: E402
from openvchat_mcp.server import Server  # noqa: E402
from vchatfmt import letters, originals  # noqa: E402


TOUR_STOPS: list[tuple[str, str, str]] = [
    (
        "astrolabe_base",
        "happy",
        "Stop 1 — The Brass Armillary Astrolabe: three counter-rotating brass rings orbit our glowing celestial core beneath the open dome.",
    ),
    (
        "east_window",
        "wave",
        "Stop 2 — Stained Glass & Aurora Friezes: rose windows frame the East and West alcoves while animated four-frame ANIM0420 auroras shimmer overhead.",
    ),
    (
        "portal01",
        "wave",
        "Stop 3 — The North Portal: step straight through this walk-in portal whenever you want to return to #V-ChatLobby.",
    ),
    (
        "observatory_plaque",
        "happy",
        "Stop 4 — The South Observatory Plaque: this links to OpenVChat on GitHub — every mesh, texture, WAV sound, and frame of Vespera.png here was built through MCP tools.",
    ),
]

WELCOME_SPOT: tuple[float, float] = (0.0, -4.2)

# Two guides in one room would greet, wave at and answer each other without end, so nobody gets more
# than a few answers a minute.
ANSWERS_EACH = 8
ANSWERS_SECONDS = 60.0

HELP_LINE = (
    "Welcome to Starlight Observatory! Say 'tour' for a 4-stop walk, or ask about "
    "'astrolabe', 'dome', 'aurora', 'portal', 'plaque', 'wave', or 'dance'."
)


def _mcp_call(srv: Server, tool_name: str, **arguments) -> dict:
    resp = srv.handle({
        "jsonrpc": "2.0",
        "id": 1,
        "method": "tools/call",
        "params": {"name": tool_name, "arguments": arguments},
    })
    res = resp["result"]
    if res.get("isError"):
        raise RuntimeError(f"MCP tool {tool_name} failed: {res['content'][0]['text']}")
    return res


class StarlightTourGuide:
    """Autonomous tour-guide state machine driven purely by OpenVChat MCP calls."""

    def __init__(
        self,
        srv: Server | None = None,
        *,
        nick: str = "Vespera",
        avatar: str = "Vespera.png",
        channel: str = "#StarlightObservatory",
        world_dir: str | Path | None = None,
        worlds_root: str | Path | None = None,
        on_log=None,
    ) -> None:
        self.srv = srv or Server("openvchat", __version__, mcp_tools.TOOLS)
        self.nick = nick
        self.avatar = avatar
        self.channel = channel
        self.world_dir = str(world_dir) if world_dir else None
        self.worlds_root = str(worlds_root) if worlds_root else None
        self.session: str | None = None
        self.greeted: set[str] = set()
        self.answered: dict[str, collections.deque] = {}
        self.actions: list[dict] = []
        self._log = on_log or (lambda msg: None)

    def _call(self, tool_name: str, **arguments) -> dict:
        if self.session and "session" not in arguments and tool_name.startswith("vchat_") and tool_name not in (
            "vchat_connect",
            "vchat_attach_client",
        ):
            arguments["session"] = self.session
        return _mcp_call(self.srv, tool_name, **arguments)

    def connect(self, server: str, port: int = 6667, password: str | None = None, tls: bool = False) -> str:
        args = {
            "server": server,
            "port": int(port),
            "nick": self.nick,
            "avatar": self.avatar,
            "tls": bool(tls),
        }
        if password:
            args["password"] = password
        if self.worlds_root:
            args["worlds_root"] = self.worlds_root
        res = self._call("vchat_connect", **args)
        sc = res["structuredContent"]
        self.session = sc["session"]
        self.nick = sc.get("nick", self.nick)
        self._log(f"[{self.nick}] connected to {server}:{port} (session {self.session})")
        return self.session

    def attach_client(self, client_url: str, token: str | None = None) -> str:
        args = {"client_url": client_url}
        if token:
            args["token"] = token
        if self.worlds_root:
            args["worlds_root"] = self.worlds_root
        res = self._call("vchat_attach_client", **args)
        sc = res["structuredContent"]
        self.session = sc["session"]
        self.nick = sc.get("nick", self.nick)
        self._log(f"[{self.nick}] attached to SDL3 client at {client_url} (session {self.session})")
        return self.session

    def join(self) -> dict:
        args = {"channel": self.channel}
        if self.world_dir:
            args["world"] = self.world_dir
        res = self._call("vchat_join", **args)
        self._log(f"[{self.nick}] joined {self.channel}")
        self._call("vchat_gesture", gesture="wave")
        return res["structuredContent"]

    def say(self, text: str) -> None:
        self._call("vchat_say", text=text)
        self._log(f"<{self.nick}> {text}")

    def whisper(self, target: str, text: str) -> None:
        self._call("vchat_whisper", nick=target, text=text)
        self._log(f"<{self.nick} -> {target}> {text}")

    def gesture(self, name: str) -> None:
        self._call("vchat_gesture", gesture=name)
        self._log(f"* {self.nick} ({name})")

    def go_to(self, landmark: str) -> bool:
        try:
            self._call("vchat_go_to", name=landmark)
            return True
        except RuntimeError as exc:
            self._log(f"[{self.nick}] could not walk to {landmark}: {exc}")
            return False

    def walk(self, x: float, z: float) -> None:
        self._call("vchat_walk", x=float(x), z=float(z))

    def greet_visitor(self, who: str) -> None:
        self.greeted.add(who.lower())
        self.gesture("wave")
        self.say(
            f"Welcome to Starlight Observatory, {who}! Say 'tour' for a guided walk, "
            "or ask about the astrolabe, dome, aurora, portal, or plaque."
        )
        self.actions.append({"action": "greet", "who": who})

    def run_tour(self, requester: str | None = None) -> list[str]:
        intro = (
            f"Right this way, {requester} — starting our four-stop tour of Starlight Observatory!"
            if requester
            else "Starting a four-stop guided tour of Starlight Observatory!"
        )
        self.gesture("wave")
        self.say(intro)
        visited: list[str] = []
        for landmark, gest, line in TOUR_STOPS:
            if self.go_to(landmark):
                visited.append(landmark)
            self.gesture(gest)
            self.say(line)
        self.walk(*WELCOME_SPOT)
        self.gesture("happy")
        self.say("That completes our tour — feel free to explore the rotunda or step through the North portal anytime!")
        self.actions.append({"action": "tour", "who": requester, "stops": visited})
        return visited

    def handle_speech(self, speaker: str, text: str, *, is_whisper: bool = False) -> str | None:
        low = text.strip().lower()
        if not low:
            return None

        reply_fn = (lambda msg: self.whisper(speaker, msg)) if is_whisper else self.say

        if any(w in low for w in ("tour", "guide", "show me around")):
            self.run_tour(requester=speaker)
            return "tour"

        if any(w in low for w in ("astrolabe", "armillary", "core", "rings")):
            self.go_to("astrolabe_base")
            self.gesture("happy")
            reply_fn(
                "The central brass armillary astrolabe has three tilted rings spinning in counter-rotation around "
                "the celestial core, perched atop an octagonal marble-and-stone pedestal."
            )
            self.actions.append({"action": "reply", "topic": "astrolabe", "who": speaker})
            return "astrolabe"

        if any(w in low for w in ("dome", "stars", "sky", "ceiling", "pillar")):
            self.gesture("happy")
            reply_fn(
                "Overhead rises our 16-sided vaulted starlight dome painted with a procedural twilight nebula, "
                "supported by eight octagonal stone pillars and four spinning brass star-spires."
            )
            self.actions.append({"action": "reply", "topic": "dome", "who": speaker})
            return "dome"

        if any(w in low for w in ("aurora", "window", "stained", "glass")):
            self.go_to("east_window")
            self.gesture("wave")
            reply_fn(
                "Each upper gallery carries a four-frame ANIM0420 shimmering aurora frieze, paired with glowing "
                "stained-glass rose windows in the East and West alcoves."
            )
            self.actions.append({"action": "reply", "topic": "aurora", "who": speaker})
            return "aurora"

        if any(w in low for w in ("portal", "lobby", "leave", "exit")):
            self.go_to("portal01")
            self.gesture("wave")
            reply_fn(
                "The North alcove portal (portal01) connects straight back to #V-ChatLobby — walk into the swirling "
                "indigo gateway whenever you want to jump channels."
            )
            self.actions.append({"action": "reply", "topic": "portal", "who": speaker})
            return "portal"

        if any(w in low for w in ("plaque", "github", "link", "about", "who built")):
            self.go_to("observatory_plaque")
            self.gesture("happy")
            reply_fn(
                "The South alcove plaque links to OpenVChat on GitHub. This entire observatory and my 20-frame "
                "avatar were generated procedurally with OpenVChat's MCP tools."
            )
            self.actions.append({"action": "reply", "topic": "plaque", "who": speaker})
            return "plaque"

        if any(w in low for w in ("dance", "silly", "celebrate", "spin")):
            self.gesture("silly")
            reply_fn(f"Here is a celebratory stargazer twirl for you, {speaker}!")
            self.actions.append({"action": "gesture", "topic": "silly", "who": speaker})
            return "silly"

        if any(w in low for w in ("wave", "hello", "hi ", "hey", "greetings")) or low in ("hi", "hello"):
            self.gesture("wave")
            reply_fn(f"Hello under the starlight, {speaker}! Say 'tour' if you'd like me to walk you around.")
            self.actions.append({"action": "gesture", "topic": "wave", "who": speaker})
            return "wave"

        if "help" in low or "?" in low:
            reply_fn(HELP_LINE)
            self.actions.append({"action": "reply", "topic": "help", "who": speaker})
            return "help"

        return None

    def _enough_for(self, who: str) -> bool:
        """Has this person had all the answers of this minute? Counts the one about to be given."""
        times = self.answered.setdefault(who.lower(), collections.deque(maxlen=ANSWERS_EACH))
        now = time.monotonic()
        if len(times) == ANSWERS_EACH and now - times[0] < ANSWERS_SECONDS:
            return True
        times.append(now)
        return False

    def handle_events(self, events: list[dict]) -> list[str]:
        handled: list[str] = []
        for ev in events:
            kind = ev.get("kind")
            who = ev.get("who") or ev.get("nick") or ""
            if who.lower() == self.nick.lower():
                continue
            if kind in ("arrived", "join", "said", "whisper", "gesture") and self._enough_for(who):
                continue
            if kind in ("arrived", "join") and who:
                if who.lower() not in self.greeted:
                    self.greet_visitor(who)
                    handled.append(f"greet:{who}")
            elif kind == "said" and who:
                topic = self.handle_speech(who, ev.get("text", ""), is_whisper=False)
                if topic:
                    handled.append(f"said:{topic}")
            elif kind == "whisper" and who:
                topic = self.handle_speech(who, ev.get("text", ""), is_whisper=True)
                if topic:
                    handled.append(f"whisper:{topic}")
            elif kind == "gesture" and who:
                if "wave" in str(ev.get("gesture", "")).lower():
                    self.gesture("wave")
                    handled.append(f"wave_back:{who}")
        return handled

    def step(self, wait_seconds: float = 2.0) -> list[str]:
        res = self._call("vchat_wait", seconds=float(wait_seconds))
        events = res["structuredContent"].get("events", [])
        return self.handle_events(events)

    def run_forever(self, wait_seconds: float = 2.0, max_cycles: int | None = None) -> None:
        cycles = 0
        try:
            while max_cycles is None or cycles < max_cycles:
                self.step(wait_seconds=wait_seconds)
                cycles += 1
        except KeyboardInterrupt:
            pass

    def close(self) -> None:
        if self.session:
            try:
                self._call("vchat_leave", disconnect=True)
            except Exception:
                pass
            self.session = None


# ---- Ephemeral loopback IRC relay for --demo -------------------------------------------------------


class _DemoIrcRelay(socketserver.ThreadingTCPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self) -> None:
        super().__init__(("127.0.0.1", 0), _DemoIrcHandler)
        self.port = self.server_address[1]
        self.lock = threading.Lock()
        self.clients: dict = {}

    def members_of(self, channel: str):
        with self.lock:
            return [(h, c["nick"]) for h, c in self.clients.items() if channel.lower() in c["channels"]]

    def send_to(self, handler, line: bytes) -> None:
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


class _DemoIrcHandler(socketserver.BaseRequestHandler):
    def handle(self) -> None:
        srv: _DemoIrcRelay = self.server  # type: ignore[assignment]
        with srv.lock:
            srv.clients[self] = {"nick": "", "registered": False, "channels": set(), "lock": threading.Lock()}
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
                        self._on_line(line)
        except OSError:
            pass
        finally:
            self._cleanup()

    def _cleanup(self) -> None:
        srv: _DemoIrcRelay = self.server  # type: ignore[assignment]
        with srv.lock:
            info = srv.clients.pop(self, None)
        if not info or not info["nick"]:
            return
        nick = info["nick"]
        for ch in list(info["channels"]):
            for other, _ in srv.members_of(ch):
                srv.send_to(other, f":{nick}!u@127.0.0.1 QUIT :leaving".encode("utf-8"))

    def _on_line(self, raw: bytes) -> None:
        srv: _DemoIrcRelay = self.server  # type: ignore[assignment]
        if b" :" in raw:
            head, trailing = raw.split(b" :", 1)
            parts = head.decode("utf-8", "replace").split()
        else:
            parts = raw.decode("utf-8", "replace").split()
            trailing = b""
        if not parts:
            return
        cmd = parts[0].upper()
        with srv.lock:
            info = srv.clients[self]
            nick = info["nick"]

        if cmd == "PING":
            token = trailing or (parts[1].encode("utf-8") if len(parts) > 1 else b"pong")
            srv.send_to(self, b":demo.local PONG demo.local :" + token)
        elif cmd == "NICK" and len(parts) > 1:
            with srv.lock:
                info["nick"] = parts[1]
                nick = info["nick"]
                need_welcome = not info["registered"]
                info["registered"] = True
            if need_welcome:
                srv.send_to(self, f":demo.local 001 {nick} :Welcome to Starlight Demo IRC".encode("utf-8"))
        elif cmd == "USER":
            with srv.lock:
                need_welcome = bool(info["nick"]) and not info["registered"]
                if need_welcome:
                    info["registered"] = True
                nick = info["nick"]
            if need_welcome:
                srv.send_to(self, f":demo.local 001 {nick} :Welcome to Starlight Demo IRC".encode("utf-8"))
        elif cmd == "JOIN" and len(parts) > 1:
            ch = parts[1]
            with srv.lock:
                info["channels"].add(ch.lower())
            members = srv.members_of(ch)
            join_line = f":{nick}!u@127.0.0.1 JOIN :{ch}".encode("utf-8")
            for other, _ in members:
                srv.send_to(other, join_line)
            names = " ".join(n for _, n in members if n)
            srv.send_to(self, f":demo.local 353 {nick} = {ch} :{names}".encode("utf-8"))
            srv.send_to(self, f":demo.local 366 {nick} {ch} :End of NAMES".encode("utf-8"))
        elif cmd in ("PRIVMSG", "NOTICE") and len(parts) > 1:
            target = parts[1]
            payload = f":{nick}!u@127.0.0.1 {cmd} {target} :".encode("utf-8") + trailing
            if target.startswith("#"):
                for other, _ in srv.members_of(target):
                    if other is not self:
                        srv.send_to(other, payload)
            else:
                with srv.lock:
                    dest = [h for h, c in srv.clients.items() if c["nick"].lower() == target.lower()]
                for other in dest:
                    srv.send_to(other, payload)
        elif cmd == "PART" and len(parts) > 1:
            ch = parts[1]
            for other, _ in srv.members_of(ch):
                srv.send_to(other, f":{nick}!u@127.0.0.1 PART {ch}".encode("utf-8"))
            with srv.lock:
                info["channels"].discard(ch.lower())
        elif cmd == "QUIT":
            self._cleanup()


def run_local_demo(out_root: str | Path | None = None, *, verbose: bool = True) -> dict:
    """Run an end-to-end two-agent interactive tour inside StarlightObservatory."""
    import build_starlight_observatory

    temp_ctx = tempfile.TemporaryDirectory(prefix="ovc_tour_demo_") if out_root is None else None
    try:
        root = Path(temp_ctx.name if temp_ctx is not None else out_root).resolve()
        world_dir = root / "Worlds" / "StarlightObservatory"
        if not (world_dir / "Data" / "world.wdb").is_file():
            build_starlight_observatory.build_observatory_and_avatar(root, server_host="127.0.0.1")

        transcript: list[str] = []

        def log(msg: str) -> None:
            transcript.append(msg)
            if verbose:
                print(msg)

        # Speed up local walk pacing during the self-contained demo without altering protocol frames.
        saved_pace = (presence.SEND_GAP, presence.STEP_SECONDS, presence.WALK_SPEED)
        presence.SEND_GAP, presence.STEP_SECONDS, presence.WALK_SPEED = 0.01, 0.01, 200.0

        irc = _DemoIrcRelay()
        irc_thread = threading.Thread(target=irc.serve_forever, daemon=True)
        irc_thread.start()

        guide_srv = Server("openvchat", __version__, mcp_tools.TOOLS)
        visitor_srv = Server("openvchat", __version__, mcp_tools.TOOLS)
        guide = StarlightTourGuide(
            guide_srv,
            nick="Vespera",
            avatar="Vespera.png",
            channel="#StarlightObservatory",
            world_dir=world_dir,
            worlds_root=root / "Worlds",
            on_log=log,
        )
        visitor_sid = None
        stop_ev = threading.Event()
        guide_err: list[Exception] = []

        try:
            guide.connect("127.0.0.1", irc.port)
            guide.join()

            def guide_loop() -> None:
                try:
                    while not stop_ev.is_set():
                        guide.step(wait_seconds=0.15)
                except Exception as exc:
                    guide_err.append(exc)

            gthread = threading.Thread(target=guide_loop, daemon=True)
            gthread.start()

            # Connect a second agent (Stargazer) and interact with Vespera!
            v_conn = _mcp_call(
                visitor_srv,
                "vchat_connect",
                server="127.0.0.1",
                port=irc.port,
                nick="Stargazer",
                avatar="Vespera.png",
                worlds_root=str(root / "Worlds"),
            )
            visitor_sid = v_conn["structuredContent"]["session"]
            _mcp_call(
                visitor_srv,
                "vchat_join",
                session=visitor_sid,
                channel="#StarlightObservatory",
                world=str(world_dir),
            )
            log("[Stargazer] joined #StarlightObservatory")

            visitor_events: list[dict] = []

            def collect(predicate, timeout: float = 5.0) -> None:
                deadline = time.time() + timeout
                while time.time() < deadline:
                    ev = _mcp_call(visitor_srv, "vchat_wait", session=visitor_sid, seconds=0.25)[
                        "structuredContent"
                    ]["events"]
                    visitor_events.extend(ev)
                    if predicate(visitor_events):
                        return

            # 1) Wait for Vespera's welcome greeting
            collect(lambda evs: any(e.get("kind") == "said" and "Welcome to Starlight Observatory" in e.get("text", "") for e in evs))

            # 2) Ask about the astrolabe
            log("<Stargazer> Tell me about the astrolabe!")
            _mcp_call(visitor_srv, "vchat_say", session=visitor_sid, text="Tell me about the astrolabe!")
            collect(lambda evs: any(e.get("kind") == "said" and "counter-rotating" in e.get("text", "") for e in evs))

            # 3) Request the full 4-stop guided tour
            log("<Stargazer> tour")
            _mcp_call(visitor_srv, "vchat_say", session=visitor_sid, text="tour")
            collect(
                lambda evs: any(e.get("kind") == "said" and "completes our tour" in e.get("text", "") for e in evs),
                timeout=8.0,
            )

            # 4) Celebrate with a dance gesture
            log("<Stargazer> dance")
            _mcp_call(visitor_srv, "vchat_say", session=visitor_sid, text="dance")
            collect(lambda evs: any(e.get("kind") == "said" and "stargazer twirl" in e.get("text", "") for e in evs))

            stop_ev.set()
            gthread.join(timeout=3.0)
            if guide_err:
                raise guide_err[0]

            return {
                "world_dir": str(world_dir),
                "guide_actions": list(guide.actions),
                "visitor_events": visitor_events,
                "transcript": transcript,
            }
        finally:
            stop_ev.set()
            if visitor_sid:
                try:
                    _mcp_call(visitor_srv, "vchat_leave", session=visitor_sid, disconnect=True)
                except Exception:
                    pass
            guide.close()
            irc.shutdown()
            irc.server_close()
            presence.SEND_GAP, presence.STEP_SECONDS, presence.WALK_SPEED = saved_pace
    finally:
        if temp_ctx is not None:
            temp_ctx.cleanup()


def main(argv=None) -> int:
    letters.print_every_letter()
    ap = argparse.ArgumentParser(description="Autonomous Vespera tour-guide agent for StarlightObservatory.")
    ap.add_argument("--demo", action="store_true", help="Run a self-contained two-agent local demo and exit.")
    ap.add_argument("--server", default="127.0.0.1", help="IRC server host (default: 127.0.0.1).")
    ap.add_argument("--port", type=int, default=6667, help="IRC server port (default: 6667).")
    ap.add_argument("--password", default=None, help="Optional IRC server password.")
    ap.add_argument("--tls", action="store_true", help="Wrap IRC connection in TLS.")
    ap.add_argument("--client-url", default=None, help="Attach to a running SDL3 client bridge URL instead of direct IRC.")
    ap.add_argument("--token", default=None, help="Bearer token for --client-url.")
    ap.add_argument("--channel", default="#StarlightObservatory", help="Channel to host in.")
    ap.add_argument("--nick", default="Vespera", help="Agent nick (default: Vespera).")
    ap.add_argument("--avatar", default="Vespera.png", help="Avatar file name to announce (default: Vespera.png).")
    ap.add_argument("--worlds-root", default=str(originals.default_extract_dir().parent / "demo" / "Worlds"),
                    help="Folder containing StarlightObservatory.")
    ap.add_argument("--world-dir", default=None, help="Explicit world folder override.")
    ap.add_argument("--wait-seconds", type=float, default=2.0, help="Event poll slice in seconds.")
    args = ap.parse_args(argv)

    if args.demo:
        res = run_local_demo(verbose=True)
        print(f"\nDemo complete: {len(res['guide_actions'])} guide actions, {len(res['visitor_events'])} visitor events.")
        return 0

    guide = StarlightTourGuide(
        nick=args.nick,
        avatar=args.avatar,
        channel=args.channel,
        world_dir=args.world_dir,
        worlds_root=args.worlds_root,
        on_log=print,
    )
    try:
        if args.client_url:
            guide.attach_client(args.client_url, token=args.token)
        else:
            guide.connect(args.server, args.port, password=args.password, tls=args.tls)
            guide.join()
        guide.run_forever(wait_seconds=args.wait_seconds)
    finally:
        guide.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
