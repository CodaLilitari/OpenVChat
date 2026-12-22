"""Standalone OpenVChat Avatar Server (classic V-Chat 2.0 HTTP+FTP & modern HTTP API).

Speaks the exact 4-step V-Chat 2.0 publish handshake:
  1. GET /?InitializeUpload -> Result=6 (Cookie, ServerType, IsStaging, banner)
  2. GET /?Publish?FileName=... -> Result=1 (UploadSignature, UploadTo=ftp://...)
  3. Anonymous FTP STOR to UploadTo
  4. GET /?UploadComplete?UploadSignature=... -> Result=9 (AvailableURL) or Result=7 (staged)

Also serves:
  - GET /avatars/<name>    (published .png / .vwp avatars, with CORS)
  - GET /avatars.lst       (V-Chat avatar directory listing)
  - POST /api/publish      (modern HTTP upload alternative for browser/WebAssembly clients)

Who may change what:
  - "Jane$Pip.png" belongs to the publisher Jane. Only a request with her password may add or
    replace it, whichever way it arrives.
  - Names can be in any language, but not in two that look alike: "Аdmin" with a Cyrillic A
    would pass for somebody else.
  - A name without "$" belongs to nobody, so it can be added but not replaced, unless the
    server was started with allow_open_replace.
  - The password is V-Chat's: scrambled with a cookie that travels beside it, so anyone on the
    path can read it. Publishers should use one they use nowhere else.

Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
"""

from __future__ import annotations

import dataclasses
import hashlib
import hmac
import http.server
import json
import os
import posixpath
import secrets
import socket
import socketserver
import sys
import threading
import time
import unicodedata
import urllib.parse
from pathlib import Path
from typing import Dict, List, Optional, Tuple

from vchatfmt import avatar as vchat_avatar
from vchatfmt import letters
from vchatfmt import vwp as vchat_vwp

from .protocol import (
    Result,
    compute_upload_signature,
    ehex_decode,
    format_response,
    unscramble_password,
)

MAX_AVATAR_BYTES = 2 * 1024 * 1024  # 2 MiB hard upload cap
VALID_EXTS = {".png", ".vwp"}
LONGEST_FILE_NAME = 96     # letters; and 200 bytes
LONGEST_PUBLISHER = 48
# Windows opens devices, not files, under these names, whatever the extension.
RESERVED_STEMS = {"con", "prn", "aux", "nul"} | {f"{d}{n}" for d in ("com", "lpt") for n in range(1, 10)}
LOOPBACK = {"127.0.0.1", "localhost", "::1"}

IDLE_SECONDS = 60.0        # a control connection or HTTP request that goes quiet is dropped
MAX_CONNECTIONS = 64       # at once, for each of the HTTP and FTP listeners
MAX_PENDING = 32           # uploads begun and not finished; each may hold MAX_AVATAR_BYTES
MAX_COOKIES = 4096
MAX_PUBLISHERS = 4096
MAX_BAD_PASSWORDS = 5      # for one publisher, before it has to wait
BAD_PASSWORD_WAIT = 60.0


@dataclasses.dataclass
class AvatarServerConfig:
    data_dir: Path
    host: str = "127.0.0.1"
    http_port: int = 8080
    ftp_port: int = 2121
    public_host: str = ""
    staging: bool = False
    server_type: int = 1
    banner: Tuple[str, ...] = ("OpenVChat Avatar Server",)
    validate_avatars: bool = True
    max_avatars: int = 4096
    allow_open_replace: bool = False       # let anyone replace an avatar that has no publisher
    allowed_origins: Tuple[str, ...] = ()  # web pages elsewhere that may upload; "*" for any


@dataclasses.dataclass
class _PendingUpload:
    token: str
    filename: str
    pub_name: str
    replace: bool
    server_sig: int
    expected_client_sig: int
    created_at: float
    uploaded_bytes: Optional[bytes] = None


def _hash_password(password: str, salt_hex: Optional[str] = None) -> Tuple[str, str]:
    salt = bytes.fromhex(salt_hex) if salt_hex else secrets.token_bytes(16)
    digest = hashlib.pbkdf2_hmac("sha256", password.encode("utf-8"), salt, 100_000)
    return salt.hex(), digest.hex()


def _verify_password(password: str, salt_hex: str, digest_hex: str) -> bool:
    _, calc = _hash_password(password, salt_hex)
    return hmac.compare_digest(calc, digest_hex)


def _signed_i32_random() -> int:
    # Generate a non-zero signed 32-bit integer suitable for %d in vchat20.exe
    val = secrets.randbits(31)
    return val if val != 0 else 1


def _is_plain_name(name: str, longest: int) -> bool:
    """Letters and digits of any language, emoji, and . _ - ; nothing that takes no room or looks like a space.
    Latin, Greek and Cyrillic letters look alike, so a name has only one kind of them."""
    if not 1 <= len(name) <= longest or unicodedata.normalize("NFC", name) != name:
        return False
    alphabets = set()
    for c in name:
        kind = unicodedata.category(c)
        if c not in "._-" and kind[0] not in "LMN" and kind not in ("So", "Sk"):
            return False
        if kind[0] == "L":
            alphabets.add(unicodedata.name(c, "").split(" ")[0])
    return len(alphabets & {"LATIN", "GREEK", "CYRILLIC"}) <= 1


def _is_plain_avatar_name(name: str) -> bool:
    """A bare file name we would store: no path, drive, device or odd character."""
    stem, ext = os.path.splitext(name)
    if (ext.lower() not in VALID_EXTS or ".." in name or len(name) > LONGEST_FILE_NAME or
            len(name.encode("utf-8", "replace")) > 200):
        return False
    if not all(_is_plain_name(part, LONGEST_FILE_NAME) for part in stem.split("$")):
        return False
    return name.split(".", 1)[0].lower() not in RESERVED_STEMS


def _sanitize_avatar_name(raw_name: str, pub_name: str) -> Optional[str]:
    """The name to store an upload under, or None. A "$" is only for the publisher in front of it."""
    base = unicodedata.normalize("NFC", posixpath.basename(raw_name.replace("\\", "/")).strip())
    if not _is_plain_avatar_name(base):
        return None
    if pub_name:
        if not _is_plain_name(pub_name, LONGEST_PUBLISHER):
            return None
        prefix = f"{pub_name}$"
        if not base.lower().startswith(prefix.lower()):
            base = f"{pub_name}${base}"
        return base if _is_plain_avatar_name(base) else None
    return None if "$" in base else base


def _validate_avatar_payload(filename: str, data: bytes) -> Optional[str]:
    """Validate uploaded avatar bytes using vchatfmt. Returns error string or None."""
    if not data:
        return "empty file"
    if len(data) > MAX_AVATAR_BYTES:
        return "file exceeds 2 MiB limit"
    ext = os.path.splitext(filename)[1].lower()
    if ext not in VALID_EXTS:
        return f"unsupported extension {ext}"
    if (ext == ".vwp") != vchat_vwp.is_private_avatar(data):
        return f"the file is not a {ext} avatar"
    try:
        image = vchat_avatar.read(data).image      # opens private avatars too: the file holds its password
    except Exception as exc:
        return f"invalid V-Chat avatar: {exc}"
    if (image.width, image.height) != (vchat_avatar.WIDTH, vchat_avatar.HEIGHT):
        return (f"the image is {image.width} x {image.height}; a V-Chat avatar is "
                f"{vchat_avatar.WIDTH} x {vchat_avatar.HEIGHT}")
    return None


class _AvatarStore:
    """Thread-safe publisher database, cookie store, and pending upload registry."""

    def __init__(self, cfg: AvatarServerConfig):
        self.cfg = cfg
        self.lock = threading.RLock()
        self.data_dir = Path(cfg.data_dir)
        self.avatars_dir = self.data_dir / "avatars"
        self.staging_dir = self.data_dir / "staging"
        self.publishers_file = self.data_dir / "publishers.json"
        self.avatars_dir.mkdir(parents=True, exist_ok=True)
        self.staging_dir.mkdir(parents=True, exist_ok=True)
        self.publishers: Dict[str, Dict[str, str]] = {}
        self.bad_passwords: Dict[Tuple[str, str], List[float]] = {}   # by caller and publisher
        self.cookies: Dict[int, float] = {}
        self.pending_by_token: Dict[str, _PendingUpload] = {}
        self.pending_by_sig: Dict[int, _PendingUpload] = {}
        self._load_publishers()
        self._write_avatars_lst()

    def _load_publishers(self) -> None:
        if self.publishers_file.exists():
            try:
                self.publishers = json.loads(self.publishers_file.read_text("utf-8"))
            except Exception:
                self.publishers = {}

    def _save_publishers(self) -> None:
        tmp = self.publishers_file.with_suffix(".tmp")
        tmp.write_text(json.dumps(self.publishers, indent=2, sort_keys=True), "utf-8")
        tmp.replace(self.publishers_file)

    def _write_avatars_lst(self) -> None:
        names = sorted(
            p.name
            for p in self.avatars_dir.iterdir()
            if p.is_file() and p.suffix.lower() in VALID_EXTS
        )
        (self.data_dir / "avatars.lst").write_bytes(b"".join(letters.write(name) + b"\r\n" for name in names))

    def _prune_expired(self) -> None:
        now = time.time()
        self.cookies = {k: ts for k, ts in self.cookies.items() if now - ts < 3600}
        expired_tokens = [
            tok for tok, p in self.pending_by_token.items() if now - p.created_at > 1800
        ]
        for tok in expired_tokens:
            p = self.pending_by_token.pop(tok, None)
            if p:
                self.pending_by_sig.pop(p.expected_client_sig, None)

    def issue_cookie(self) -> int:
        with self.lock:
            self._prune_expired()
            while len(self.cookies) >= MAX_COOKIES:
                self.cookies.pop(next(iter(self.cookies)))      # the oldest
            c = _signed_i32_random()
            self.cookies[c] = time.time()
            return c

    def check_or_register_publisher(
        self, pub_name: str, cookie: int, encoded_pwd: str, new_pub: bool, caller: str = ""
    ) -> Optional[Tuple[Result, int]]:
        """Validate publisher auth. Returns (error_result, new_cookie) or None on OK."""
        if not _is_plain_name(pub_name, LONGEST_PUBLISHER):
            return Result.INVALID_NAME, self.issue_cookie()
        key = pub_name.lower()
        with self.lock:
            self._prune_expired()
            if cookie not in self.cookies:
                return Result.BAD_COOKIE, self.issue_cookie()
            existing = self.publishers.get(key)
            now = time.time()
            self.bad_passwords = {
                who: recent for who, times in self.bad_passwords.items()
                if (recent := [t for t in times if now - t < BAD_PASSWORD_WAIT])
            }
            if len(self.bad_passwords.get((caller, key), ())) >= MAX_BAD_PASSWORDS:
                return Result.BAD_PASSWORD, self.issue_cookie()
            if new_pub and existing is not None:
                return Result.PUB_EXISTS, self.issue_cookie()
            if new_pub and len(self.publishers) >= MAX_PUBLISHERS:
                return Result.SERVER_FULL, self.issue_cookie()
        try:
            password = unscramble_password(encoded_pwd, cookie)
        except Exception:
            password = ""
        # Hashing is slow on purpose, so it happens outside the lock.
        if new_pub and password:
            salt_hex, digest_hex = _hash_password(password)
            with self.lock:
                if key in self.publishers:
                    return Result.PUB_EXISTS, self.issue_cookie()
                self.publishers[key] = {"name": pub_name, "salt": salt_hex, "digest": digest_hex}
                self._save_publishers()
            return None
        if password and existing is not None and _verify_password(
            password, existing["salt"], existing["digest"]
        ):
            return None
        if existing is not None:
            with self.lock:
                self.bad_passwords.setdefault((caller, key), []).append(time.time())
        return Result.BAD_PASSWORD, self.issue_cookie()

    def _may_store(self, filename: str, pub_name: str, replace: bool) -> Optional[Result]:
        """Why this name cannot be written now, or None. The one place that decides it."""
        held = [d / filename for d in (self.avatars_dir, self.staging_dir) if (d / filename).exists()]
        if held:
            return None if replace and (pub_name or self.cfg.allow_open_replace) else Result.FILE_EXISTS
        stored = sum(1 for d in (self.avatars_dir, self.staging_dir) for _ in d.iterdir())
        return Result.SERVER_FULL if stored >= self.cfg.max_avatars else None

    def _store(self, filename: str, data: bytes) -> None:
        dest_dir = self.staging_dir if self.cfg.staging else self.avatars_dir
        tmp = self.data_dir / f"{secrets.token_hex(8)}.upload"
        tmp.write_bytes(data)
        tmp.replace(dest_dir / filename)
        if not self.cfg.staging:
            self._write_avatars_lst()

    def begin_publish(
        self, filename: str, pub_name: str, replace: bool
    ) -> Tuple[Optional[_PendingUpload], Optional[Result]]:
        with self.lock:
            self._prune_expired()
            refusal = self._may_store(filename, pub_name, replace)
            if refusal is None and len(self.pending_by_token) >= MAX_PENDING:
                refusal = Result.SERVER_FULL
            if refusal is not None:
                return None, refusal
            token = secrets.token_hex(8)
            server_sig = _signed_i32_random()
            client_sig = compute_upload_signature(server_sig)
            pending = _PendingUpload(
                token=token,
                filename=filename,
                pub_name=pub_name,
                replace=replace,
                server_sig=server_sig,
                expected_client_sig=client_sig,
                created_at=time.time(),
            )
            self.pending_by_token[token] = pending
            self.pending_by_sig[client_sig] = pending
            return pending, None

    def store_ftp_payload(self, path: str, data: bytes) -> bool:
        parts = [p for p in path.replace("\\", "/").split("/") if p]
        if len(parts) < 2:
            return False
        token = parts[0]
        with self.lock:
            pending = self.pending_by_token.get(token)
            if pending is None:
                return False
            pending.uploaded_bytes = data
            return True

    def finish_publish(
        self, client_sig: int, base_http_url: str
    ) -> Tuple[Result, Optional[str], Optional[str]]:
        """Complete upload by UploadSignature. Returns (Result, available_url, error_msg)."""
        with self.lock:
            pending = self.pending_by_sig.pop(client_sig, None)
            if pending is None:
                return Result.SERVER_MESSAGE, None, "Unknown or expired UploadSignature"
            self.pending_by_token.pop(pending.token, None)
            if pending.uploaded_bytes is None:
                return Result.SERVER_MESSAGE, None, "No avatar file was uploaded"
            if self.cfg.validate_avatars:
                err = _validate_avatar_payload(pending.filename, pending.uploaded_bytes)
                if err:
                    return Result.SERVER_MESSAGE, None, err
            # Somebody else may have taken the name since this upload began.
            refusal = self._may_store(pending.filename, pending.pub_name, pending.replace)
            if refusal is not None:
                return refusal, None, None
            self._store(pending.filename, pending.uploaded_bytes)
            if self.cfg.staging:
                return Result.COMPLETE_OK, None, None
            avail = f"{base_http_url.rstrip('/')}/avatars/{urllib.parse.quote(pending.filename)}"
            return Result.AVAILABLE, avail, None

    def direct_publish(
        self, filename: str, data: bytes, replace: bool, base_http_url: str
    ) -> Tuple[bool, str]:
        with self.lock:
            clean = _sanitize_avatar_name(filename, "")
            if not clean:
                return False, "invalid avatar filename"
            if self.cfg.validate_avatars:
                err = _validate_avatar_payload(clean, data)
                if err:
                    return False, err
            refusal = self._may_store(clean, "", replace)
            if refusal is not None:
                return False, ("file already exists" if refusal == Result.FILE_EXISTS else "the server is full")
            self._store(clean, data)
            if not self.cfg.staging:
                return (
                    True,
                    f"{base_http_url.rstrip('/')}/avatars/{urllib.parse.quote(clean)}",
                )
            return True, "staged"


class _BoundedThreads(socketserver.ThreadingMixIn):
    """One thread a connection, up to MAX_CONNECTIONS; past that, new ones are closed at once."""

    daemon_threads = True

    def process_request(self, request, client_address):
        slots = self.__dict__.setdefault("_slots", threading.BoundedSemaphore(MAX_CONNECTIONS))
        if not slots.acquire(blocking=False):
            self.shutdown_request(request)
            return
        super().process_request(request, client_address)

    def process_request_thread(self, request, client_address):
        try:
            super().process_request_thread(request, client_address)
        finally:
            self._slots.release()

    def handle_error(self, request, client_address):
        # Callers that hang up or send nonsense are ordinary here; one line is enough.
        print(f"avatar server: {client_address[0]}: {sys.exc_info()[1]!r}", file=sys.stderr)


class _HttpServer(_BoundedThreads, http.server.HTTPServer):
    pass


class _MinimalFtpServer(_BoundedThreads, socketserver.TCPServer):
    allow_reuse_address = True

    def __init__(self, server_address, store: _AvatarStore, advertise_host: str):
        self.store = store
        self.advertise_host = advertise_host
        super().__init__(server_address, _MinimalFtpHandler)


class _MinimalFtpHandler(socketserver.StreamRequestHandler):
    timeout = IDLE_SECONDS

    def _parse_port(self, arg: str) -> Optional[Tuple[str, int]]:
        """Where PORT points, if that is the caller itself. Anywhere else would make this
        server open connections on a stranger's behalf (the FTP bounce attack)."""
        try:
            nums = [int(x) for x in arg.split(",")]
        except ValueError:
            return None
        if len(nums) != 6 or not all(0 <= n <= 255 for n in nums):
            return None
        host, port = ".".join(str(n) for n in nums[:4]), (nums[4] << 8) | nums[5]
        return (host, port) if host == self.client_address[0] and port >= 1024 else None

    def _accept_from_caller(self, listener: socket.socket) -> socket.socket:
        """The data connection, from the same machine as the control connection."""
        while True:
            conn, peer = listener.accept()
            if peer[0] == self.client_address[0]:
                return conn
            conn.close()

    def handle(self) -> None:
        self.wfile.write(b"220 OpenVChat Avatar FTP ready\r\n")
        self.wfile.flush()
        cwd = "/"
        pasv_sock: Optional[socket.socket] = None
        port_addr: Optional[Tuple[str, int]] = None
        try:
            while True:
                raw = self.rfile.readline(4096)
                if not raw:
                    break
                line = raw.decode("latin1").strip()
                if not line:
                    continue
                parts = line.split(" ", 1)
                cmd = parts[0].upper()
                arg = parts[1].strip() if len(parts) > 1 else ""

                if cmd == "USER":
                    self._send("331 Anonymous login ok, send password")
                elif cmd == "PASS":
                    self._send("230 Logged in")
                elif cmd == "SYST":
                    self._send("215 UNIX Type: L8")
                elif cmd == "FEAT":
                    self._send("211-Features:\r\n PASV\r\n EPSV\r\n SIZE\r\n211 End")
                elif cmd == "TYPE":
                    self._send("200 Type set")
                elif cmd == "PWD":
                    self._send(f'257 "{cwd}" is current directory')
                elif cmd == "CWD":
                    if arg.startswith("/"):
                        cwd = posixpath.normpath(arg)
                    else:
                        cwd = posixpath.normpath(posixpath.join(cwd, arg))
                    self._send(f"250 CWD command successful ({cwd})")
                elif cmd == "NOOP":
                    self._send("200 OK")
                elif cmd == "PASV":
                    if pasv_sock:
                        pasv_sock.close()
                    pasv_sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
                    pasv_sock.bind((self.server.server_address[0], 0))
                    pasv_sock.listen(1)
                    pasv_sock.settimeout(15.0)
                    p = pasv_sock.getsockname()[1]
                    adv = self.server.advertise_host
                    try:
                        ip = socket.gethostbyname(adv)
                    except OSError:
                        ip = "127.0.0.1"
                    h = ip.replace(".", ",")
                    self._send(f"227 Entering Passive Mode ({h},{p >> 8},{p & 255}).")
                elif cmd == "EPSV":
                    if pasv_sock:
                        pasv_sock.close()
                    pasv_sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
                    pasv_sock.bind((self.server.server_address[0], 0))
                    pasv_sock.listen(1)
                    pasv_sock.settimeout(15.0)
                    p = pasv_sock.getsockname()[1]
                    self._send(f"229 Entering Extended Passive Mode (|||{p}|)")
                elif cmd == "PORT":
                    port_addr = self._parse_port(arg)
                    if port_addr is not None:
                        self._send("200 PORT command successful")
                    else:
                        self._send("501 PORT must name your own address and a port from 1024 up")
                elif cmd == "STOR":
                    target_path = (
                        arg if arg.startswith("/") else posixpath.join(cwd, arg)
                    )
                    conn: Optional[socket.socket] = None
                    try:
                        if pasv_sock is not None:
                            self._send("150 Opening BINARY mode data connection")
                            conn = self._accept_from_caller(pasv_sock)
                            pasv_sock.close()
                            pasv_sock = None
                        elif port_addr is not None:
                            conn = socket.create_connection(port_addr, timeout=10.0)
                            port_addr = None
                            self._send("150 Opening BINARY mode data connection")
                        else:
                            self._send("425 Use PASV or PORT first")
                            continue

                        conn.settimeout(15.0)
                        buf = bytearray()
                        too_big = False
                        while True:
                            chunk = conn.recv(8192)
                            if not chunk:
                                break
                            if len(buf) + len(chunk) > MAX_AVATAR_BYTES + 1:
                                too_big = True
                                break
                            buf.extend(chunk)
                        conn.close()
                        conn = None
                        if too_big:
                            self._send("552 File exceeds maximum size")
                        elif self.server.store.store_ftp_payload(target_path, bytes(buf)):
                            self._send("226 Transfer complete")
                        else:
                            self._send("550 Invalid upload token or path")
                    except OSError:
                        if conn:
                            conn.close()
                        self._send("426 Connection closed; transfer aborted")
                elif cmd == "QUIT":
                    self._send("221 Goodbye")
                    break
                else:
                    self._send(f"502 Command {cmd} not implemented")
        finally:
            if pasv_sock:
                pasv_sock.close()

    def _send(self, msg: str) -> None:
        self.wfile.write((msg + "\r\n").encode("ascii", "replace"))
        self.wfile.flush()


class AvatarServer:
    """Combined HTTP + anonymous FTP server speaking V-Chat 2.0 avatar publish protocol."""

    def __init__(self, cfg: AvatarServerConfig):
        self.cfg = cfg
        self.store = _AvatarStore(cfg)
        self._http: Optional[_HttpServer] = None
        self._ftp: Optional[_MinimalFtpServer] = None
        self._http_thread: Optional[threading.Thread] = None
        self._ftp_thread: Optional[threading.Thread] = None

    @property
    def http_port(self) -> int:
        assert self._http is not None
        return self._http.server_address[1]

    @property
    def ftp_port(self) -> int:
        assert self._ftp is not None
        return self._ftp.server_address[1]

    @property
    def advertise_host(self) -> str:
        return self.cfg.public_host or (
            "127.0.0.1" if self.cfg.host in {"0.0.0.0", ""} else self.cfg.host
        )

    @property
    def base_http_url(self) -> str:
        return f"http://{self.advertise_host}:{self.http_port}"

    def start(self) -> None:
        srv_ref = self

        class Handler(http.server.BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"
            timeout = IDLE_SECONDS

            def log_message(self, format: str, *args) -> None:
                return

            def _upload_origin_ok(self) -> bool:
                """Browsers name the page that sends an upload. Without this, any page the
                owner visits could publish to a server on this computer."""
                origin = self.headers.get("Origin")
                if not origin or "*" in srv_ref.cfg.allowed_origins or origin in srv_ref.cfg.allowed_origins:
                    return True
                name = (urllib.parse.urlsplit(origin).hostname or "").lower()
                return name in LOOPBACK or name == srv_ref.advertise_host.lower()

            def _send_bytes(
                self, status: int, content_type: str, data: bytes
            ) -> None:
                self.send_response(status)
                self.send_header("Content-Type", content_type)
                self.send_header("Content-Length", str(len(data)))
                self.send_header("Access-Control-Allow-Origin", "*")
                self.send_header("Connection", "close")
                self.end_headers()
                self.wfile.write(data)

            def do_OPTIONS(self) -> None:
                self.send_response(204)
                self.send_header("Access-Control-Allow-Origin", "*")
                self.send_header("Access-Control-Allow-Methods", "GET, POST, OPTIONS")
                self.send_header("Access-Control-Allow-Headers", "Content-Type")
                self.send_header("Content-Length", "0")
                self.end_headers()

            def do_GET(self) -> None:
                raw_path = self.path
                # Classic vchat20.exe URLs use '?' as command separator:
                #   /?InitializeUpload
                #   /?Publish?FileName=...&Replace=0&PubName=...&Cookie=...&Pwd=...
                #   /?UploadComplete?UploadSignature=<int>
                # Also accept /Publish?FileName=... and /UploadComplete?UploadSignature=...
                if "?InitializeUpload" in raw_path or raw_path.startswith("/InitializeUpload"):
                    cookie = srv_ref.store.issue_cookie()
                    banner = list(srv_ref.cfg.banner)
                    lines = [
                        f"Cookie={cookie}",
                        f"ServerType={srv_ref.cfg.server_type}",
                        f"IsStaging={1 if srv_ref.cfg.staging else 0}",
                        str(len(banner)),
                        *banner,
                    ]
                    self._send_bytes(200, "text/plain", format_response(Result.INIT_OK, lines))
                    return

                if "?Publish?" in raw_path or raw_path.startswith("/Publish?"):
                    q = (
                        raw_path.split("?Publish?", 1)[1]
                        if "?Publish?" in raw_path
                        else raw_path.split("?", 1)[1]
                    )
                    self._handle_publish(q)
                    return

                if "?UploadComplete?" in raw_path or raw_path.startswith("/UploadComplete?"):
                    q = (
                        raw_path.split("?UploadComplete?", 1)[1]
                        if "?UploadComplete?" in raw_path
                        else raw_path.split("?", 1)[1]
                    )
                    self._handle_upload_complete(q)
                    return

                parsed = urllib.parse.urlsplit(raw_path)
                path = parsed.path
                if path in {"/health", "/"}:
                    info = json.dumps(
                        {
                            "service": "openvchat-avatar-server",
                            "staging": srv_ref.cfg.staging,
                            "ftp_port": srv_ref.ftp_port,
                            "avatars": len(list(srv_ref.store.avatars_dir.iterdir())),
                        }
                    ).encode("utf-8")
                    self._send_bytes(200, "application/json", info)
                    return

                if path == "/avatars.lst":
                    lst = (srv_ref.store.data_dir / "avatars.lst").read_bytes()
                    self._send_bytes(200, "text/plain", lst)
                    return

                if path.startswith("/avatars/"):
                    # A name from avatars.lst comes back as it stands there, perhaps in an old alphabet.
                    name = letters.read(urllib.parse.unquote_to_bytes(path[len("/avatars/") :].encode("latin-1", "replace")))
                    if not _is_plain_avatar_name(name):
                        self._send_bytes(400, "text/plain", b"Bad filename\n")
                        return
                    fp = srv_ref.store.avatars_dir / name
                    if not fp.is_file():
                        self._send_bytes(404, "text/plain", b"Not found\n")
                        return
                    ctype = "image/png" if fp.suffix.lower() == ".png" else "application/octet-stream"
                    self._send_bytes(200, ctype, fp.read_bytes())
                    return

                self._send_bytes(404, "text/plain", b"Not found\n")

            def _handle_publish(self, query: str) -> None:
                params = dict(urllib.parse.parse_qsl(query, keep_blank_values=True))
                raw_fn = params.get("FileName", "")
                raw_pub = params.get("PubName", "")
                replace = params.get("Replace", "0") == "1"
                new_pub = params.get("NewPub", "0") == "1"

                try:
                    decoded_fn = letters.read(ehex_decode(raw_fn))
                    decoded_pub = unicodedata.normalize("NFC", letters.read(ehex_decode(raw_pub)))
                except ValueError:
                    self._send_bytes(200, "text/plain", format_response(Result.INVALID_NAME))
                    return

                if decoded_pub:
                    try:
                        cookie = int(params.get("Cookie", "0"))
                    except ValueError:
                        cookie = 0
                    auth_err = srv_ref.store.check_or_register_publisher(
                        decoded_pub, cookie, params.get("Pwd", ""), new_pub, self.client_address[0]
                    )
                    if auth_err is not None:
                        err_res, new_cookie = auth_err
                        wants_cookie = err_res in (Result.BAD_COOKIE, Result.PUB_EXISTS, Result.BAD_PASSWORD)
                        self._send_bytes(
                            200,
                            "text/plain",
                            format_response(err_res, [f"Cookie={new_cookie}"] if wants_cookie else []),
                        )
                        return

                clean_name = _sanitize_avatar_name(decoded_fn, decoded_pub)
                if not clean_name:
                    self._send_bytes(200, "text/plain", format_response(Result.INVALID_NAME))
                    return

                pending, err_res = srv_ref.store.begin_publish(
                    clean_name, decoded_pub, replace
                )
                if err_res is not None or pending is None:
                    self._send_bytes(
                        200,
                        "text/plain",
                        format_response(err_res or Result.SERVER_MESSAGE),
                    )
                    return

                upload_url = (
                    f"ftp://{srv_ref.advertise_host}:{srv_ref.ftp_port}"
                    f"/{pending.token}/{urllib.parse.quote(pending.filename, safe='$')}"
                )
                self._send_bytes(
                    200,
                    "text/plain",
                    format_response(
                        Result.UPLOAD_OK,
                        [
                            f"UploadSignature={pending.server_sig}",
                            f"UploadTo={upload_url}",
                        ],
                    ),
                )

            def _handle_upload_complete(self, query: str) -> None:
                params = dict(urllib.parse.parse_qsl(query, keep_blank_values=True))
                try:
                    sig = int(params.get("UploadSignature", "0"))
                except ValueError:
                    self._send_bytes(
                        200,
                        "text/plain",
                        format_response(Result.SERVER_MESSAGE, ["Invalid UploadSignature"]),
                    )
                    return
                res, avail, err = srv_ref.store.finish_publish(sig, srv_ref.base_http_url)
                if res == Result.AVAILABLE and avail:
                    lines = [f"AvailableURL={avail}"]
                elif res == Result.SERVER_MESSAGE and err:
                    lines = [err]
                else:
                    lines = []
                self._send_bytes(200, "text/plain", format_response(res, lines))

            def do_POST(self) -> None:
                parsed = urllib.parse.urlsplit(self.path)
                if parsed.path != "/api/publish":
                    self._send_bytes(404, "application/json", b'{"error":"not found"}')
                    return
                if not self._upload_origin_ok():
                    self._send_bytes(403, "application/json", b'{"error":"this page may not upload here"}')
                    return
                params = dict(urllib.parse.parse_qsl(parsed.query))
                filename = params.get("filename", "")
                replace = params.get("replace", "0") == "1"
                try:
                    length = int(self.headers.get("Content-Length", "0"))
                except ValueError:
                    length = -1
                if length <= 0 or length > MAX_AVATAR_BYTES:
                    self._send_bytes(413, "application/json", b'{"error":"invalid size"}')
                    return
                data = self.rfile.read(length)
                ok, detail = srv_ref.store.direct_publish(
                    filename, data, replace, srv_ref.base_http_url
                )
                status = 200 if ok else 400
                body = json.dumps(
                    {"ok": ok, "url" if ok else "error": detail}
                ).encode("utf-8")
                self._send_bytes(status, "application/json", body)

        self._ftp = _MinimalFtpServer(
            (self.cfg.host, self.cfg.ftp_port), self.store, self.advertise_host
        )
        self._http = _HttpServer(
            (self.cfg.host, self.cfg.http_port), Handler
        )
        self._ftp_thread = threading.Thread(
            target=self._ftp.serve_forever, name="avatar-ftp", daemon=True
        )
        self._http_thread = threading.Thread(
            target=self._http.serve_forever, name="avatar-http", daemon=True
        )
        self._ftp_thread.start()
        self._http_thread.start()

    def stop(self) -> None:
        if self._http is not None:
            self._http.shutdown()
            self._http.server_close()
            self._http = None
        if self._ftp is not None:
            self._ftp.shutdown()
            self._ftp.server_close()
            self._ftp = None
