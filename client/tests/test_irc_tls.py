"""Local TLS interoperability. Use ephemeral certificates and no system changes."""
import os
from pathlib import Path
import socket
import ssl
import subprocess
import sys
import tempfile


def certificate(folder, name, san, openssl):
    cert, key = folder / (name + ".pem"), folder / (name + ".key")
    subprocess.run([openssl, "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                    "-subj", "/CN=localhost", "-addext", "subjectAltName=" + san,
                    "-days", "1", "-keyout", str(key), "-out", str(cert)],
                   check=True, timeout=15, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    return cert, key


def exchange(conn, iteration):
    with conn.makefile("rb") as stream:
        def expect(prefix):
            for _ in range(16):
                line = stream.readline()
                if not line:
                    break
                if line.startswith(prefix):
                    return
            raise AssertionError(f"Expected {prefix!r}")
        expect(b"NICK TestGuest")
        expect(b"USER ")
        conn.sendall(b":localhost 001 TestGuest :Welcome\r\n")
        if iteration == 0:
            conn.sendall(b":localhost 375 TestGuest :News\r\n:localhost 37")
            conn.sendall(b"2 TestGuest :\x0304,00Caf\xe9\x03\r\n"
                         b":localhost 372 TestGuest :\r\n"
                         b":localhost 372 TestGuest :100% ## local\r\n"
                         b":localhost 376 TestGuest :End of notice\r\n")
        elif iteration == 1:
            conn.sendall(b":localhost 422 TestGuest :No notice today\r\n")
        expect(b"JOIN #Lobby")
        conn.sendall(b":TestGuest!user@localhost JOIN :#Lobby\r\n")
        if iteration == 0:
            expect(b"MOTD")
            conn.sendall(b":localhost 375 TestGuest :Updated\r\n" +
                         b":localhost 372 TestGuest :a line\r\n" * 260 +
                         b":localhost 376 TestGuest :End of update\r\n")
        expect(b"PRIVMSG #Lobby :test message")
        conn.sendall(b"PING :loopback\r\n")
        expect(b"PONG :loopback")
        conn.sendall(f":Neighbor!guest@localhost PRIVMSG #Lobby :{iteration}\r\n".encode())
        expect(b"QUIT :")


def cancel_case(exe, server, phase):
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(*server)
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.settimeout(8)
        listener.listen(1)
        child = subprocess.Popen([exe, str(listener.getsockname()[1]), "127.0.0.1", phase],
                                 env=dict(os.environ, SSL_CERT_FILE=str(server[0])),
                                 stdin=subprocess.PIPE)
        try:
            conn, _ = listener.accept()
            with conn:
                conn.settimeout(5)
                if phase == "handshake":
                    if not conn.recv(1):
                        raise AssertionError("no handshake")
                    child.stdin.write(b"\n")
                    child.stdin.flush()
                else:
                    with ctx.wrap_socket(conn, server_side=True) as stream:
                        with stream.makefile("rb") as reader:
                            if not reader.readline().startswith(b"NICK ") or not reader.readline().startswith(b"USER "):
                                raise AssertionError("expected registration")
                            if phase == "join":
                                stream.sendall(b":localhost 001 TestGuest :Welcome\r\n")
                                if not reader.readline().startswith(b"JOIN #Lobby"):
                                    raise AssertionError("missing JOIN")
                            child.stdin.write(b"\n")
                            child.stdin.flush()
                            if not reader.readline().startswith(b"QUIT :"):
                                raise AssertionError("expected cancellation without further commands")
                if child.wait(timeout=3):
                    raise AssertionError("cancellation failed during " + phase)
        finally:
            if child.poll() is None:
                child.kill()
                child.wait(timeout=5)
            child.stdin.close()
        print("Cancelled isolated login during", phase)


def run_case(exe, host, server, trust, accept):
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(*server)
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.settimeout(8)
        listener.listen(1)
        env = os.environ.copy()
        if trust is None:
            env.pop("SSL_CERT_FILE", None)
        else:
            env["SSL_CERT_FILE"] = str(trust)
        child = subprocess.Popen([exe, str(listener.getsockname()[1]), host,
                                  "accept" if accept else "reject"], env=env)
        try:
            for i in range(3 if accept else 1):
                conn, _ = listener.accept()
                with conn:
                    conn.settimeout(6)
                    try:
                        secured = ctx.wrap_socket(conn, server_side=True)
                    except (ssl.SSLError, ConnectionResetError) as exc:
                        # Windows can report WSAECONNRESET before the server
                        # reads a rejecting peer's alert. The native test must
                        # still confirm a certificate rejection and exit zero.
                        if accept:
                            raise
                        print("Rejected handshake for", host, type(exc).__name__)
                        break
                    with secured:
                        if not accept:
                            raise AssertionError("unexpected TLS acceptance")
                        exchange(secured, i)
            if child.wait(timeout=8):
                raise AssertionError("native TLS session failed")
        finally:
            if child.poll() is None:
                child.terminate()
                child.wait(timeout=5)


if __name__ == "__main__":
    exe, openssl = sys.argv[1:]
    with tempfile.TemporaryDirectory() as tmp:
        cert = certificate(Path(tmp), "loopback", "DNS:localhost,IP:127.0.0.1", openssl)
        dns_only = certificate(Path(tmp), "dns", "DNS:localhost", openssl)
        for phase in ("handshake", "welcome", "join"):
            cancel_case(exe, cert, phase)
        run_case(exe, "localhost", cert, cert[0], True)
        run_case(exe, "127.0.0.1", cert, cert[0], True)
        run_case(exe, "127.0.0.1", dns_only, dns_only[0], False)
        run_case(exe, "localhost", cert, dns_only[0], False)
        run_case(exe, "localhost", cert, None, False)
        print("Passed six TLS sessions, address matching and trust store checks")
        print("MOTD checked across reconnects, legacy text, empty lines, refresh, size cap and no notice")
