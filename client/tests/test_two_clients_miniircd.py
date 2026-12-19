#!/usr/bin/env python3
"""End-to-end live test (Lane B + Lane C finish line):
Spins up a real miniircd server, launches TWO copies of the 64-bit SDL3 openvchat-client
(headless with --agent-port), attaches OpenVChat's MCP vchat_* tools to one of them, and
verifies both clients + a Python presence.Session see each other's avatars, places,
gestures, chat, whispers, and live 3D rendered views (/frame.png)."""
import base64
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
PYTHON_ROOT = os.path.abspath(os.path.join(HERE, "..", "..", "python"))
sys.path.insert(0, PYTHON_ROOT)

from vchatfmt import build  # noqa: E402
from openvchat_mcp import presence, tools  # noqa: E402
from openvchat_mcp.server import Server  # noqa: E402


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    p = s.getsockname()[1]
    s.close()
    return p


def wait_for(pred, timeout=15.0, what="condition"):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if pred():
            return
        time.sleep(0.1)
    raise AssertionError(f"timed out waiting for {what}")


def get_json(url):
    with urllib.request.urlopen(url, timeout=5) as r:
        return json.loads(r.read().decode("utf-8"))


def get_bytes(url):
    with urllib.request.urlopen(url, timeout=5) as r:
        return r.read()


def start_miniircd(state_dir, port, motd=None):
    extra = ["--setuid", "root"] if hasattr(os, "geteuid") and os.geteuid() == 0 else []
    ircd_args = ["--listen", "127.0.0.1", "--ports", str(port), "--state-dir", state_dir] + extra
    if motd is not None:
        ircd_args.extend(["--motd", str(motd)])
    try:
        import miniircd  # noqa: F401
        # Avoid slow mDNS reverse-DNS stalls in socket.getfqdn("127.0.0.1") on macOS CI runners.
        bootstrap = (
            "import socket, sys, miniircd; "
            "_orig = socket.getfqdn; "
            "socket.getfqdn = lambda n='': 'localhost' if n in ('', '127.0.0.1', '::1') else _orig(n); "
            "miniircd.main()"
        )
        cmd = [sys.executable, "-c", bootstrap] + ircd_args
    except ImportError:
        exe = shutil.which("miniircd")
        if not exe:
            raise RuntimeError("miniircd not found")
        cmd = [exe] + ircd_args
    proc = subprocess.Popen(
        cmd,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
    )
    deadline = time.time() + 20
    while time.time() < deadline:
        try:
            socket.create_connection(("127.0.0.1", port), timeout=1).close()
            return proc
        except OSError:
            if proc.poll() is not None:
                err = proc.stderr.read().decode("utf-8", "replace") if proc.stderr else ""
                raise RuntimeError(f"miniircd exited unexpectedly ({proc.returncode}): {err}")
            time.sleep(0.1)
    proc.terminate()
    try:
        _, err_b = proc.communicate(timeout=3)
        err = err_b.decode("utf-8", "replace") if err_b else ""
    except Exception:
        err = ""
    raise RuntimeError(f"miniircd did not listen in time: {err}")


def main():
    if len(sys.argv) < 2:
        sys.exit("usage: test_two_clients_miniircd.py <path/to/openvchat-client>")
    client_exe = sys.argv[1]
    worlds_root = os.environ.get("OPENVCHAT_ORIGINALS")
    procs = []
    tmp_ctx = tempfile.TemporaryDirectory()
    tmp = tmp_ctx.name

    try:
        if not worlds_root:
            # Build a tiny synthetic Lobby so this test also runs cleanly without OPENVCHAT_ORIGINALS.
            spec = {
                "name": "Lobby",
                "background": [16, 32, 48],
                "entry": {"at": [0, 1.5, -4], "facing": 0},
                "things": [
                    {"kind": "floor", "name": "floor", "size": [16, 16], "colour": [100, 120, 140]},
                    {"kind": "box", "name": "pillar", "at": [0, 1.5, 4], "size": [2, 3, 2], "colour": [200, 140, 80]},
                ],
            }
            worlds_root = os.path.join(tmp, "VChat")
            build.build_world(spec, os.path.join(worlds_root, "Worlds", "Lobby"), tmp)

        irc_port = free_port()
        state_dir = os.path.join(tmp, "ircd")
        os.makedirs(state_dir, exist_ok=True)
        ircd = start_miniircd(state_dir, irc_port)
        procs.append(ircd)

        port1 = free_port()
        port2 = free_port()

        c1 = subprocess.Popen(
            [client_exe, "--headless", "--width", "256", "--height", "192",
             "--vchat-root", worlds_root, "--world", "Lobby", "--renderer", "classic",
             "--server", "127.0.0.1", "--port", str(irc_port),
             "--nick", "Vespera1", "--avatar", "Duggan.png", "--channel", "#V-ChatLobby",
             "--agent-port", str(port1)],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
        )
        procs.append(c1)

        c2 = subprocess.Popen(
            [client_exe, "--headless", "--width", "256", "--height", "192",
             "--vchat-root", worlds_root, "--world", "Lobby", "--renderer", "modern",
             "--server", "127.0.0.1", "--port", str(irc_port),
             "--nick", "Vespera2", "--avatar", "Cat.png", "--channel", "#V-ChatLobby",
             "--agent-port", str(port2)],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
        )
        procs.append(c2)

        url1 = f"http://127.0.0.1:{port1}"
        url2 = f"http://127.0.0.1:{port2}"

        def ready(url):
            try:
                st = get_json(url + "/state")
                return st.get("connected") and st.get("channel") == "#V-ChatLobby"
            except Exception:
                return False

        wait_for(lambda: ready(url1), timeout=15, what="client 1 joined #V-ChatLobby")
        wait_for(lambda: ready(url2), timeout=15, what="client 2 joined #V-ChatLobby")

        # Verify mutual discovery through miniircd (avatars + places)!
        def sees(url, other_nick, expected_avatar):
            st = get_json(url + "/state")
            for p in st.get("people", []):
                if p.get("nick") == other_nick and p.get("uses_vchat") and p.get("avatar") == expected_avatar and "at" in p:
                    return True
            return False

        wait_for(lambda: sees(url1, "Vespera2", "Cat.png"), timeout=10, what="client 1 sees client 2")
        wait_for(lambda: sees(url2, "Vespera1", "Duggan.png"), timeout=10, what="client 2 sees client 1")

        # Also connect a Python presence.Session (same wire protocol as V-Chat 2.0) to verify wire interop!
        py_sess = presence.Session("127.0.0.1", port=irc_port, nick="PyAgent", avatar="Default.png", worlds_root=worlds_root)
        py_sess.connect(timeout=10)
        try:
            py_sess.join("#V-ChatLobby")
            wait_for(
                lambda: "vespera1" in py_sess.members and py_sess.members["vespera1"].place is not None
                        and "vespera2" in py_sess.members and py_sess.members["vespera2"].place is not None,
                timeout=10, what="Python presence sees both SDL3 clients"
            )

            # Lane C: Attach MCP server tools to Client 1, drive movement/gesture/chat/whisper, and inspect live 3D render!
            tools.MANAGER.close_all()
            mcp = Server("openvchat", "test", tools.TOOLS)
            att = mcp.call("vchat_attach_client", {"client_url": url1, "worlds_root": worlds_root})
            assert not att.get("isError"), att["content"][0]["text"]
            sid = att["structuredContent"]["session"]

            # Walk, gesture, say, whisper via MCP -> verify Client 2 receives all of them through miniircd!
            assert not mcp.call("vchat_walk", {"session": sid, "x": 1.5, "z": 1.0}).get("isError")
            assert not mcp.call("vchat_gesture", {"session": sid, "gesture": "wave"}).get("isError")
            assert not mcp.call("vchat_say", {"session": sid, "text": "hello from SDL3 client 1"}).get("isError")
            assert not mcp.call("vchat_whisper", {"session": sid, "nick": "Vespera2", "text": "secret hi"}).get("isError")

            def c2_saw_all():
                st = get_json(url2 + "/state")
                evs = st.get("events", [])
                saw_said = any(e.get("kind") == "said" and "hello from SDL3 client 1" in e.get("text", "") for e in evs)
                saw_whisp = any(e.get("kind") == "whisper" and "secret hi" in e.get("text", "") for e in evs)
                saw_gest = any(e.get("kind") == "gesture" and e.get("gesture") == "waves" for e in evs)
                saw_move = any(
                    p.get("nick") == "Vespera1" and "at" in p and abs(p["at"][0] - 1.5) < 0.25
                    for p in st.get("people", [])
                )
                return saw_said and saw_whisp and saw_gest and saw_move

            wait_for(c2_saw_all, timeout=10, what="client 2 receives walk, wave gesture, chat, and whisper")

            # Verify vchat_look returns Client 1's actual 3D rendered PNG frame!
            looked = mcp.call("vchat_look", {"session": sid, "map": True})
            assert not looked.get("isError"), looked["content"][0]["text"]
            assert looked["structuredContent"].get("rendered_view") is True
            images = [c for c in looked["content"] if c["type"] == "image"]
            assert len(images) >= 1, "expected live rendered 3D PNG in vchat_look"
            raw_png = base64.b64decode(images[0]["data"])
            assert raw_png[:8] == b"\x89PNG\r\n\x1a\n", "invalid PNG header from client /frame.png"

            # Also verify Client 2 (modern SDL3 GPU renderer) returns a valid live 3D PNG frame!
            c2_png = get_bytes(url2 + "/frame.png")
            assert c2_png[:8] == b"\x89PNG\r\n\x1a\n"
            st1 = get_json(url1 + "/state")
            st2 = get_json(url2 + "/state")
            # Verify accessibility narration recorded gesture & chat announcements in text!
            a11y2 = [a.get("text", "") for a in st2.get("accessibility", [])]
            assert any("Vespera1 waves." in t for t in a11y2), f"missing gesture announcement in {a11y2}"
            assert any("hello from SDL3 client 1" in t for t in a11y2), f"missing chat announcement in {a11y2}"
            print(f"PASS two-client miniircd + MCP Lane C test! "
                  f"client1=({st1['renderer']}, {len(raw_png)}B PNG), "
                  f"client2=({st2['renderer']}, {len(c2_png)}B PNG)")
            tools.MANAGER.close_all()
        finally:
            py_sess.close()
    finally:
        for p in reversed(procs):
            try:
                p.terminate()
                p.wait(timeout=3)
            except Exception:
                try:
                    p.kill()
                except Exception:
                    pass
        tmp_ctx.cleanup()


if __name__ == "__main__":
    main()
