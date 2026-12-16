#!/usr/bin/env python3
"""Scripted IRC server for check.exe's `modes` and `numerics` stages.

miniircd only implements MODE +/-k and a fixed numeric set, so the
o/v/b/l/p/s handling, the mode setters, and the WHOIS/WHO/LIST/MOTD
reply family are verified against this faker instead. Each accepted
client that registers gets: a 001, its JOIN echoed with a 332 and a
NAMES list carrying '@' and '+' prefixes, then a timed sequence of
MODE lines from a channel peer. WHOIS/WHO/LIST/MOTD get scripted
numeric replies, and two magic channel messages ("whisperme",
"ctcpme") trigger a direct PRIVMSG and a direct CTCP back. Every line
the client sends is appended to the log file named on the command line
so the check can assert wire strings. Sessions repeat until killed;
bare TCP probes that never register are skipped.

Usage: fakeircd.py <port> <logpath>
"""

import socket
import sys
import threading
import time

STAGE_GAP = 0.25


def serve(conn, log):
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
            ":fake 366 %s #room :End of NAMES" % nick,
            ":pal!u@h INVITE %s :#elsewhere" % nick,
            ":fake 381 %s :You are now an IRC operator" % nick,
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
            try:
                send(line)
            except OSError:
                return

    threading.Thread(target=stages, daemon=True).start()
    conn.settimeout(3)
    buf = b""
    welcomed = False
    while True:
        try:
            data = conn.recv(4096)
        except socket.timeout:
            if welcomed:
                continue
            return
        except OSError:
            return
        if not data:
            return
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
                send(":fake 332 %s #room :v:{-a Lobby }" % nick)
                send(":fake 353 %s = #room :%s @pal +lurker" % (nick, nick))
                send(":fake 366 %s #room :End of NAMES" % nick)
                joined.set()
            elif cmd == "MODE" and len(parts) >= 2 and parts[1] == "ISIRCX":
                send(":fake 800 %s :IRCX enabled" % state["nick"])
            elif cmd == "LISTX":
                nick = state["nick"]
                send(":fake 812 %s #room lang 3 1 :Lobby topic" % nick)
                send(":fake 813 %s PICS-1.0" % nick)
                send(":fake 817 %s :End of LISTX" % nick)
            elif cmd == "PROP":
                nick = state["nick"]
                send(":fake 818 %s #room OWNERKEY :secret9" % nick)
                send(":fake 819 %s #room :End of properties" % nick)
            elif cmd == "MODE" and len(parts) == 2:
                send(":fake 324 %s #room +" % state["nick"])
            elif cmd == "MODE" and len(parts) >= 3 and parts[2] == "b":
                nick = state["nick"]
                send(":fake 367 %s #room *!*@bad.host pal!u@h 12345" % nick)
                send(":fake 368 %s #room :End of channel ban list" % nick)
            elif cmd == "WHOIS":
                nick = state["nick"]
                send(":fake 311 %s pal paluser palhost * :Pal Real" % nick)
                send(":fake 319 %s pal :@#room #elsewhere" % nick)
                send(":fake 313 %s pal :is an IRC operator" % nick)
                send(":fake 317 %s pal 42 1700000000 :seconds idle, signon time" % nick)
                send(":fake 318 %s pal :End of WHOIS" % nick)
            elif cmd == "WHO":
                nick = state["nick"]
                send(":fake 352 %s #room lurkuser lurkhost fake lurker H+ :0 Lurk Er" % nick)
                send(":fake 315 %s #room :End of WHO" % nick)
            elif cmd == "LIST":
                nick = state["nick"]
                send(":fake 322 %s #room 3 :v:{-a Lobby }" % nick)
                send(":fake 322 %s #quiet 1 :" % nick)
                send(":fake 323 %s :End of LIST" % nick)
            elif cmd == "MOTD":
                nick = state["nick"]
                send(":fake 375 %s :- fake Message of the Day -" % nick)
                send(":fake 372 %s :- be excellent" % nick)
                send(":fake 376 %s :End of MOTD" % nick)
            elif cmd == "PRIVMSG" and ":whisperme" in line:
                send(":pal!u@h PRIVMSG %s :psst" % state["nick"])
            elif cmd == "PRIVMSG" and ":ctcpme" in line:
                send(":pal!u@h PRIVMSG %s :\x01PING 123\x01" % state["nick"])
            elif cmd == "INVITE" and len(parts) >= 3:
                send(":fake 341 %s %s %s" % (state["nick"], parts[1], parts[2].lstrip(":")))
            elif cmd == "PRIVMSG" and ":errorme" in line:
                send("ERROR :test error text")
            elif cmd == "PING":
                token = parts[1] if len(parts) > 1 else ":fake"
                send(":fake PONG %s" % token)


def main():
    port = int(sys.argv[1])
    log = open(sys.argv[2], "a", buffering=1)
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", port))
    srv.listen(5)
    while True:
        conn, _ = srv.accept()
        try:
            serve(conn, log)
        finally:
            try:
                conn.close()
            except OSError:
                pass


if __name__ == "__main__":
    main()
