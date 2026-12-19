"""Exercise initial IRC registration with a headless OpenVChat client on loopback.

Run with python test_login_nickname.py <path to openvchat-client>.
"""
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile


def login(exe, nickname, code, expected, accept):
    with tempfile.TemporaryDirectory() as work, socket.socket() as server:
        server.bind(("127.0.0.1", 0))
        server.listen(1)
        server.settimeout(8)
        cmd = [exe, "--headless", "--frames", "1", "--renderer", "classic",
               "--server", "127.0.0.1", "--port", str(server.getsockname()[1]),
               "--nick", nickname, "--channel", "#Lobby"]
        env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy")
        env.pop("OPENVCHAT_ORIGINALS", None)
        child = subprocess.Popen(cmd, env=env, cwd=work)
        try:
            conn, _ = server.accept()
            with conn, conn.makefile("rb") as stream:
                conn.settimeout(4)

                def expect(prefix):
                    line = stream.readline()
                    if not line.startswith(prefix):
                        raise AssertionError(f"Expected {prefix!r}, got {line!r}")
                    return line.rstrip(b"\r\n")

                seen = []
                for i, name in enumerate(expected):
                    actual = expect(b"NICK ")[5:].decode("ascii")
                    if actual in seen or actual != name or len(actual) > 30:
                        raise AssertionError(f"Unexpected nickname {actual!r} after {seen}")
                    seen.append(actual)
                    if i == 0:
                        expect(b"USER ")
                    if accept and i == len(expected) - 1:
                        conn.sendall(f":localhost 001 {name} :Welcome\r\n".encode())
                        expect(b"JOIN #Lobby")
                        conn.sendall(f":{name}!u@localhost JOIN :#Lobby\r\n".encode())
                    else:
                        conn.sendall(f":localhost {code} * {name} :Rejected\r\n".encode())
                if not accept:
                    # Stop on a permanent error or after the last collision.
                    # The server deliberately stays open beyond the response.
                    expect(b"QUIT :")
                else:
                    # After JOIN, the client may send V-Chat presence before QUIT.
                    for _ in range(20):
                        line = stream.readline()
                        if line.startswith(b"QUIT :"):
                            break
                        if not line or line.startswith(b"NICK "):
                            raise AssertionError(f"Unexpected post-login response {line!r}")
                    else:
                        raise AssertionError("No QUIT after successful login")
            if child.wait(timeout=5):
                raise AssertionError("Native client did not exit cleanly")
            print("PASS", code, seen, "joined" if accept else "stopped")
        finally:
            if child.poll() is None:
                child.terminate()
                child.wait(timeout=5)


def check(exe):
    exe = str(Path(exe).resolve(strict=True))
    name = "OpenVChatGuest0123456789012345"
    alternatives = [name[:28] + "_" + str(i) for i in range(1, 4)]
    login(exe, name, 433, [name] + alternatives, False)
    login(exe, name, 433, [name] + alternatives[:1], True)
    login(exe, alternatives[0], 433, alternatives, True)
    login(exe, "Test", 433, ["Test", "Test_"], True)
    login(exe, "Guest", 436, ["Guest", "Guest_"], True)
    for code in (432, 438):
        login(exe, name, code, [name], False)


if __name__ == "__main__":
    check(sys.argv[1])
