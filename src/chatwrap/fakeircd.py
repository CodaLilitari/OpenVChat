#!/usr/bin/env python3
"""Scripted one-connection IRC server for check.exe's `modes` stage.

miniircd only implements MODE +/-k, so the o/v/b/l/p/s handling and the
mode setters are verified against this faker instead. It accepts one
client, completes registration, echoes its JOIN with a NAMES list that
carries '@' and '+' prefixes, then plays a timed sequence of MODE lines
from a channel peer. Every line the client sends is appended to the log
file named on the command line so the check can assert wire strings.

Usage: fakeircd.py <port> <logpath>
"""

import socket
import sys
import threading
import time

STAGE_GAP = 0.25


def main():
    port = int(sys.argv[1])
    log = open(sys.argv[2], "a", buffering=1)
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", port))
    srv.listen(5)
    conn, _ = srv.accept()
    # Readiness probes (e.g. Test-NetConnection) connect and hang up
    # without registering; the registration loop below re-accepts then.
    send_lock = threading.Lock()
    joined = threading.Event()
    state = {"nick": "modey"}

    def send(line):
        with send_lock:
            conn.sendall((line + "\r\n").encode())

    def stages():
        if not joined.wait(10):
            return
        nick = state["nick"]
        script = [
            ":pal!u@h MODE #room +nt",
            ":pal!u@h MODE #room -v lurker",
            ":pal!u@h MODE #room +o lurker",
            ":pal!u@h MODE #room +v lurker",
            ":pal!u@h MODE #room -o lurker",
            ":pal!u@h MODE #room +b *!*@bad.host",
            ":pal!u@h MODE #room +l 42",
            ":pal!u@h MODE #room +s",
            ":pal!u@h MODE #room +k secret",
            ":pal!u@h MODE #room +o " + nick,
        ]
        for line in script:
            time.sleep(STAGE_GAP)
            send(line)

    threading.Thread(target=stages, daemon=True).start()

    buf = b""
    welcomed = False
    conn.settimeout(3)
    while True:
        try:
            data = conn.recv(4096)
        except socket.timeout:
            if welcomed:
                continue
            data = b""
        if not data:
            if welcomed:
                break
            conn.close()
            conn, _ = srv.accept()
            conn.settimeout(3)
            buf = b""
            continue
        buf += data
        while b"\n" in buf:
            raw, buf = buf.split(b"\n", 1)
            line = raw.strip().decode("utf-8", "replace")
            if not line:
                continue
            log.write(line + "\n")
            parts = line.split(" ")
            cmd = parts[0].upper()
            if cmd == "NICK" and len(parts) > 1:
                state["nick"] = parts[1].lstrip(":")
            elif cmd == "USER" and not welcomed:
                welcomed = True
                send(":fake 001 %s :welcome" % state["nick"])
            elif cmd == "JOIN" and not joined.is_set():
                nick = state["nick"]
                send(":%s!u@h JOIN #room" % nick)
                send(":fake 353 %s = #room :%s @pal +lurker" % (nick, nick))
                send(":fake 366 %s #room :End of NAMES" % nick)
                joined.set()
            elif cmd == "MODE" and len(parts) == 2:
                send(":fake 324 %s #room +" % state["nick"])
            elif cmd == "MODE" and len(parts) >= 3 and parts[2] == "b":
                nick = state["nick"]
                send(":fake 367 %s #room *!*@bad.host pal!u@h 12345" % nick)
                send(":fake 368 %s #room :End of channel ban list" % nick)
            elif cmd == "PING":
                token = parts[1] if len(parts) > 1 else ":fake"
                send(":fake PONG %s" % token)
    conn.close()
    srv.close()


if __name__ == "__main__":
    main()
