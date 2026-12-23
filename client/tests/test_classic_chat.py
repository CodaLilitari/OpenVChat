"""Drive the Classic window over a loopback IRC session with an independent peer."""
from pathlib import Path
import subprocess
import sys
import tempfile

import test_two_clients_miniircd as live  # also finds the Python packages of this repository


class TextOnlyPeer(live.presence.Session):
    """An IRC user who does not announce a V-Chat position."""
    def _announce(self, target=None):
        pass


def check_find_member(client, peer, port, motd):
    def ready():
        if client.poll() is not None:
            raise AssertionError("Client stopped before opening Find Member")
        return any(e["kind"] == "said" and e.get("who") == "OpenVChat"
                   and e.get("text") == "Ready to find" for e in peer.events_since(0))

    live.wait_for(ready, timeout=25, what="Find Member to open")
    other = TextOnlyPeer("127.0.0.1", port=port, nick="Needle")
    try:
        other.connect(timeout=5)
        other.join("#V-ChatLobby", timeout=5)
        # Two announcements after the dialog opens. The first filtered row
        # (Needle) has no position. Only Neighbor can be approached.
        peer.walk_to(5, -4)

        def approached():
            if client.poll() is not None:
                raise AssertionError("Client stopped before announcing its move")
            with peer.lock:
                member = peer.members.get("openvchat")
                p = member and member.place
                return p and abs(p.x - 3.5) < .02 and abs(p.z + 4) < .02

        live.wait_for(approached, timeout=10, what="OpenVChat to approach Neighbor")
        peer.say("Position confirmed")
        print("Ctrl+F followed Neighbor to (5, -4). Peer observed OpenVChat at (3.5, -4).")

        def selected():
            if any(e["kind"] == "whisper" and e.get("who") == "OpenVChat"
                   and e.get("text") == "Selected with Down" for e in peer.events_since(0)):
                return True
            if client.poll() is not None:
                raise AssertionError("Client stopped before sending the selected whisper")
            return False

        live.wait_for(selected, timeout=10, what="keyboard-selected whisper")
        print("Ctrl+W followed by Down selected Neighbor, confirmed by private delivery.")

        def from_client(kind, text):
            if client.poll() is not None:
                raise AssertionError("Client stopped during Ignore check")
            return any(e["kind"] == kind and e.get("who") == "OpenVChat" and e.get("text") == text
                       for e in peer.events_since(0))

        live.wait_for(lambda: from_client("said", "Ignore enabled"), what="Ignore toolbar click")
        peer.say("Muted public")
        peer.whisper("OpenVChat", "Muted private")
        peer.act("Muted action")
        peer.send("NOTICE OpenVChat :Muted notice")
        peer.gesture("angry")
        peer.send("NICK RenamedPeer")
        live.wait_for(lambda: peer.nick == "RenamedPeer", timeout=4, what="peer rename")
        peer.say("Muted after rename")
        peer.send("NICK Neighbor")
        live.wait_for(lambda: peer.nick == "Neighbor", timeout=4, what="original nickname")
        # This place follows the messages and renames on the same connection.
        peer.walk_to(6, -4)
        other.say("Other member visible")
        live.wait_for(lambda: from_client("whisper", "Retained private text"),
                      what="preserved private draft after Ignore")
        # The client refreshes its cached notice after this synchronization point.
        motd.write_text("A new notice from the garden.", encoding="utf-8")
        peer.whisper("OpenVChat", "Messages restored")
        print("Ignore covered chat, whisper, action, notice, gesture and a rename. Private draft returned intact.")
    finally:
        other.close()


def main(exe, *args):
    with tempfile.TemporaryDirectory() as folder:
        tmp = Path(folder)
        root = Path(args[0]) if args else tmp / "VChat"
        capture = Path(args[1]) if len(args) > 1 else tmp / "classic.png"
        if not args:
            live.build.build_world({
                "name": "Lobby",
                "entry": {"at": [0, 1.5, -4], "facing": 0},
                "things": [{"kind": "floor", "name": "floor", "size": [16, 16],
                            "colour": [100, 120, 140]}],
            }, str(root / "Worlds/Lobby"), folder)
        port = live.free_port()
        state = tmp / "ircd"
        state.mkdir()
        peer = live.presence.Session("127.0.0.1", port=port, nick="Neighbor",
                                     avatar="Duggan.png", worlds_root=str(root))
        motd = tmp/"notice.txt" if not args else None
        if motd:
            motd.write_text("Welcome to Inlet\nThe garden is open 100% of the day.\nBring a friend to the fountain.", encoding="utf-8")
        server = live.start_miniircd(str(state), port, motd)
        try:
            peer.connect(timeout=10)
            peer.join("#V-ChatLobby")
            cmd = [exe, str(capture), str(root), "Lobby", "Cluck.png", str(port)]
            if not args:
                cmd.append("--moving-peer")
            with subprocess.Popen(cmd) as client:
                try:
                    if not args:
                        check_find_member(client, peer, port, motd)
                    if client.wait(timeout=45):
                        raise subprocess.CalledProcessError(client.returncode, cmd)
                finally:
                    if client.poll() is None:
                        client.kill()
            events = []

            def received():
                events.extend((e["kind"], e.get("gesture", e.get("text")))
                              for e in peer.new_events() if e.get("who") in ("OpenVChat", "InletGuest"))
                return {("said", "Hello from the Classic window!"), ("gesture", "waves"),
                        ("gesture", "shrugs"),
                        ("whisper", "Just for Neighbor"), ("said", "Profile confirmed")}.issubset(events)

            live.wait_for(received, what="Classic speech, wave, shrug and whisper")
            sent = [e["who"] for e in peer.events_since(0)
                    if e["kind"] == "said" and e.get("text") == "Profile confirmed"]
            if sent != ["InletGuest"]:
                raise AssertionError(f"Expected a single message as InletGuest, got {sent}")
            print("Peer confirmed the new profile nickname without leaving the room.")
            print("Classic displayed and refreshed the server notice." if motd else "Classic displayed the server's missing notice reply.")
            if events.count(("gesture", "shrugs")) != 1:
                raise AssertionError("Alt+A, G, H must send exactly one shrug")
            if events.count(("gesture", "waves")) != 1:
                raise AssertionError("Only the public wave should reach the room")
            if args:
                print("Peer confirmed that Select Avatar's gesture previews stayed local.")
            for body, expected in (("Just for Neighbor", "whisper"), ("mouse private", "whisper"),
                                   ("thinks mouse thought", "action"), ("mouse emote", "action"),
                                   ("thinks menu thought", "action")):
                kinds = [kind for kind, value in events if value == body]
                if kinds != [expected]:
                    raise AssertionError(f"{body!r} expected once as {expected}, got {kinds}")
            print("Classic keyboard chat, wave and member-list whisper passed.")
            print("Peer confirmed exactly one Shrug through Alt+A, G, H.")
            print("Peer confirmed toolbar Think, Emote, Whisper and Alt+A, T with no duplicate deliveries.")
        finally:
            peer.close()
            server.terminate()
            server.communicate(timeout=5)


if __name__ == "__main__":
    main(*sys.argv[1:])
