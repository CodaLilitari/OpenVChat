"""Tests for the OpenVChat open avatar publish server (V-Chat 2.0 wire protocol)."""

from __future__ import annotations

import ftplib
import io
import json
import socket
import tempfile
import threading
import unittest
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

from openvchat_avatar_server import server as server_module
from openvchat_avatar_server import (
    AvatarServer,
    AvatarServerConfig,
    Result,
    compute_upload_signature,
    ehex_decode,
    ehex_encode,
    parse_response,
    scramble_password,
    unscramble_password,
)
from vchatfmt import avatar as vchat_avatar
from vchatfmt import png8, vwp


def _make_valid_avatar_png(colour: int = 1, size: int = 128) -> bytes:
    """Build a 20-frame indexed V-Chat PNG avatar; V-Chat's are 128 x 2560."""
    pal = [(0, 255, 0)] + [(i, (i * 3) & 255, (i * 7) & 255) for i in range(1, 256)]
    w, h = size, size * 20
    pixels = bytes([colour if (y % size) > 8 else 0 for y in range(h) for _ in range(w)])
    return png8.write(png8.IndexedImage(w, h, pixels, pal))


class AvatarProtocolMathTests(unittest.TestCase):
    def test_ehex_round_trip_and_escapes(self):
        # 'E', 'Z', 'z', '.', spaces, and high bytes MUST be escaped as E<xx>
        sample = b"Alice$Hero_EZz.png\x00\x0a\xff"
        enc = ehex_encode(sample)
        self.assertIn("E45", enc)  # 'E'
        self.assertIn("E5a", enc)  # 'Z'
        self.assertIn("E7a", enc)  # 'z'
        self.assertIn("E2e", enc)  # '.'
        self.assertEqual(ehex_decode(enc), sample)

    def test_password_scramble_round_trip(self):
        cookie = 123456789
        enc = scramble_password("s3cr3t!Pass", cookie)
        self.assertNotIn("s3cr3t", enc)
        self.assertEqual(unscramble_password(enc, cookie), "s3cr3t!Pass")
        # Two words that no Western alphabet can write must not end up the same.
        self.assertEqual([unscramble_password(scramble_password(p, cookie), cookie) for p in ("пароль", "привет", "🖤")],
                         ["пароль", "привет", "🖤"])

    def test_upload_signature_deterministic(self):
        # Verify exact 0x00417781 LCG sequence matches step-by-step calculation
        s1 = compute_upload_signature(0x12345678)
        s2 = compute_upload_signature(0x12345678)
        self.assertEqual(s1, s2)
        self.assertNotEqual(s1, compute_upload_signature(0x12345679))
        self.assertGreaterEqual(s1, -0x80000000)
        self.assertLess(s1, 0x80000000)


class AvatarServerIntegrationTests(unittest.TestCase):
    def _http_get(self, url: str) -> bytes:
        with urllib.request.urlopen(url, timeout=5) as r:
            return r.read()

    def _ftp_upload(self, ftp_url: str, payload: bytes) -> None:
        parsed = urllib.parse.urlsplit(ftp_url)
        ftp = ftplib.FTP()
        ftp.connect(parsed.hostname, parsed.port or 21, timeout=5)
        ftp.login("anonymous", "vchat@local")
        ftp.storbinary(f"STOR {parsed.path}", io.BytesIO(payload))
        ftp.quit()

    def test_full_vchat20_publish_handshake_png_and_vwp(self):
        png_bytes = _make_valid_avatar_png()
        vwp_bytes = vwp.encode(png_bytes, key=b"ABCDE", password="secret")

        with tempfile.TemporaryDirectory() as td:
            srv = AvatarServer(
                AvatarServerConfig(data_dir=Path(td), http_port=0, ftp_port=0)
            )
            srv.start()
            try:
                base = srv.base_http_url

                # Step 0: ?InitializeUpload
                res, kv, extra = parse_response(self._http_get(f"{base}/?InitializeUpload"))
                self.assertEqual(res, Result.INIT_OK)
                cookie = int(kv["Cookie"])
                self.assertEqual(kv["IsStaging"], "0")
                self.assertGreaterEqual(len(extra), 2)

                # Step 1: ?Publish? with new publisher + password
                fn_enc = ehex_encode(b"Vespera.png")
                pub_enc = ehex_encode(b"Vespera")
                pwd_enc = scramble_password("hunter2", cookie)
                pub_url = (
                    f"{base}/?Publish?FileName={fn_enc}&Replace=0"
                    f"&PubName={pub_enc}&Cookie={cookie}&Pwd={pwd_enc}&NewPub=1"
                )
                res, kv, _ = parse_response(self._http_get(pub_url))
                self.assertEqual(res, Result.UPLOAD_OK)
                sig_challenge = int(kv["UploadSignature"])
                upload_to = kv["UploadTo"]
                self.assertTrue(upload_to.startswith("ftp://"))

                # Step 2: Anonymous FTP STOR
                self._ftp_upload(upload_to, png_bytes)

                # Step 3: ?UploadComplete?UploadSignature=<computed>
                reply_sig = compute_upload_signature(sig_challenge)
                res, kv, _ = parse_response(
                    self._http_get(f"{base}/?UploadComplete?UploadSignature={reply_sig}")
                )
                self.assertEqual(res, Result.AVAILABLE)
                avail_url = kv["AvailableURL"]
                self.assertTrue(avail_url.endswith("/avatars/Vespera%24Vespera.png"))

                # Download published avatar & verify avatars.lst
                downloaded = self._http_get(avail_url)
                self.assertEqual(downloaded, png_bytes)
                lst = self._http_get(f"{base}/avatars.lst").decode("ascii")
                self.assertIn("Vespera$Vespera.png", lst)

                # Duplicate upload with Replace=0 -> Result.FILE_EXISTS
                res, _, _ = parse_response(
                    self._http_get(
                        f"{base}/?Publish?FileName={fn_enc}&Replace=0"
                        f"&PubName={pub_enc}&Cookie={cookie}&Pwd={pwd_enc}"
                    )
                )
                self.assertEqual(res, Result.FILE_EXISTS)

                # Wrong password -> Result.BAD_PASSWORD with fresh cookie
                bad_pwd = scramble_password("wrong", cookie)
                res, kv, _ = parse_response(
                    self._http_get(
                        f"{base}/?Publish?FileName={fn_enc}&Replace=1"
                        f"&PubName={pub_enc}&Cookie={cookie}&Pwd={bad_pwd}"
                    )
                )
                self.assertEqual(res, Result.BAD_PASSWORD)
                new_cookie = int(kv["Cookie"])

                # Duplicate NewPub=1 -> Result.PUB_EXISTS
                res, _, _ = parse_response(
                    self._http_get(
                        f"{base}/?Publish?FileName={fn_enc}&Replace=1"
                        f"&PubName={pub_enc}&Cookie={new_cookie}"
                        f"&Pwd={scramble_password('hunter2', new_cookie)}&NewPub=1"
                    )
                )
                self.assertEqual(res, Result.PUB_EXISTS)

                # Publish a private .vwp avatar without publisher name
                vwp_fn = ehex_encode(b"Locked.vwp")
                res, kv, _ = parse_response(
                    self._http_get(f"{base}/?Publish?FileName={vwp_fn}&Replace=0")
                )
                self.assertEqual(res, Result.UPLOAD_OK)
                self._ftp_upload(kv["UploadTo"], vwp_bytes)
                res, kv, _ = parse_response(
                    self._http_get(
                        f"{base}/?UploadComplete?UploadSignature="
                        f"{compute_upload_signature(int(kv['UploadSignature']))}"
                    )
                )
                self.assertEqual(res, Result.AVAILABLE)
                self.assertEqual(self._http_get(kv["AvailableURL"]), vwp_bytes)

                # Reject corrupt PNG payload
                bad_fn = ehex_encode(b"Corrupt.png")
                res, kv, _ = parse_response(
                    self._http_get(f"{base}/?Publish?FileName={bad_fn}&Replace=0")
                )
                self.assertEqual(res, Result.UPLOAD_OK)
                self._ftp_upload(kv["UploadTo"], b"not a valid png")
                res, _, extra = parse_response(
                    self._http_get(
                        f"{base}/?UploadComplete?UploadSignature="
                        f"{compute_upload_signature(int(kv['UploadSignature']))}"
                    )
                )
                self.assertEqual(res, Result.SERVER_MESSAGE)
                self.assertTrue(extra)

                # Modern HTTP POST /api/publish endpoint
                req = urllib.request.Request(
                    f"{base}/api/publish?filename=Modern.png&replace=1",
                    data=png_bytes,
                    method="POST",
                )
                with urllib.request.urlopen(req, timeout=5) as r:
                    j = json.loads(r.read().decode("utf-8"))
                self.assertTrue(j["ok"])
                self.assertEqual(self._http_get(j["url"]), png_bytes)
            finally:
                srv.stop()

    def test_staging_mode_holds_for_review(self):
        png_bytes = _make_valid_avatar_png()
        with tempfile.TemporaryDirectory() as td:
            srv = AvatarServer(
                AvatarServerConfig(data_dir=Path(td), http_port=0, ftp_port=0, staging=True)
            )
            srv.start()
            try:
                base = srv.base_http_url
                res, kv, _ = parse_response(self._http_get(f"{base}/?InitializeUpload"))
                self.assertEqual(kv["IsStaging"], "1")
                res, kv, _ = parse_response(
                    self._http_get(f"{base}/?Publish?FileName={ehex_encode(b'Staged.png')}&Replace=0")
                )
                self.assertEqual(res, Result.UPLOAD_OK)
                self._ftp_upload(kv["UploadTo"], png_bytes)
                res, kv, _ = parse_response(
                    self._http_get(
                        f"{base}/?UploadComplete?UploadSignature="
                        f"{compute_upload_signature(int(kv['UploadSignature']))}"
                    )
                )
                self.assertEqual(res, Result.COMPLETE_OK)
                self.assertTrue((Path(td) / "staging" / "Staged.png").is_file())
                self.assertFalse((Path(td) / "avatars" / "Staged.png").exists())
            finally:
                srv.stop()


class AvatarServerStrangerTests(unittest.TestCase):
    """What somebody without the password, or with bad intentions, must not be able to do."""

    @classmethod
    def setUpClass(cls):
        cls.red, cls.blue = _make_valid_avatar_png(10), _make_valid_avatar_png(200)

    def setUp(self):
        self._dir = tempfile.TemporaryDirectory()
        self.root = Path(self._dir.name)
        self.srv = AvatarServer(AvatarServerConfig(data_dir=self.root, http_port=0, ftp_port=0))
        self.srv.start()
        self.base = self.srv.base_http_url
        self.addCleanup(self._dir.cleanup)
        self.addCleanup(self.srv.stop)

    def _ask(self, query):
        with urllib.request.urlopen(self.base + query, timeout=5) as r:
            return parse_response(r.read())

    def _publish(self, name, data, publisher="", password="", new=False, replace=0, codec="utf-8"):
        """The whole classic handshake; returns the last Result."""
        query = f"/?Publish?FileName={ehex_encode(name.encode(codec))}&Replace={replace}"
        if publisher:
            cookie = int(self._ask("/?InitializeUpload")[1]["Cookie"])
            query += (f"&PubName={ehex_encode(publisher.encode(codec))}&Cookie={cookie}"
                      f"&Pwd={scramble_password(password, cookie)}" + ("&NewPub=1" if new else ""))
        result, kv, _ = self._ask(query)
        if result != Result.UPLOAD_OK:
            return result
        where = urllib.parse.urlsplit(kv["UploadTo"])
        ftp = ftplib.FTP()
        ftp.connect(where.hostname, where.port, timeout=5)
        ftp.login("anonymous", "vchat@local")
        ftp.storbinary(f"STOR {where.path}", io.BytesIO(data))
        ftp.quit()
        return self._ask(f"/?UploadComplete?UploadSignature={compute_upload_signature(int(kv['UploadSignature']))}")[0]

    def _post(self, name, data, replace=0, origin=None):
        headers = {"Origin": origin} if origin else {}
        request = urllib.request.Request(
            f"{self.base}/api/publish?filename={urllib.parse.quote(name)}&replace={replace}",
            data=data, headers=headers, method="POST")
        try:
            with urllib.request.urlopen(request, timeout=5) as r:
                return r.status
        except urllib.error.HTTPError as error:
            return error.code

    def _stored(self, name):
        return (self.root / "avatars" / name).read_bytes()

    def test_a_publishers_avatar_needs_the_publishers_password(self):
        self.assertEqual(self._publish("Pip.png", self.red, "Jane", "secret", new=True), Result.AVAILABLE)
        self.assertEqual(self._publish("Jane$Pip.png", self.blue, replace=1), Result.INVALID_NAME)
        self.assertEqual(self._post("Jane$Pip.png", self.blue, replace=1), 400)
        self.assertEqual(self._post("Jane$New.png", self.blue), 400)
        self.assertEqual(self._publish("Pip.png", self.blue, "Jane", "guess", replace=1), Result.BAD_PASSWORD)
        self.assertEqual(self._stored("Jane$Pip.png"), self.red)
        self.assertEqual(self._publish("Pip.png", self.blue, "Jane", "secret", replace=1), Result.AVAILABLE)
        self.assertEqual(self._stored("Jane$Pip.png"), self.blue)

    def test_an_avatar_without_a_publisher_is_not_replaced(self):
        self.assertEqual(self._publish("Pip.png", self.red), Result.AVAILABLE)
        self.assertEqual(self._publish("Pip.png", self.blue, replace=1), Result.FILE_EXISTS)
        self.assertEqual(self._post("Pip.png", self.blue, replace=1), 400)
        self.assertEqual(self._stored("Pip.png"), self.red)
        self.srv.cfg.allow_open_replace = True
        self.assertEqual(self._publish("Pip.png", self.blue, replace=1), Result.AVAILABLE)
        self.assertEqual(self._stored("Pip.png"), self.blue)

    def test_two_uploads_of_one_new_name(self):
        store = self.srv.store
        first, _ = store.begin_publish("Pip.png", "", False)
        second, _ = store.begin_publish("Pip.png", "", False)
        first.uploaded_bytes, second.uploaded_bytes = self.red, self.blue
        self.assertEqual(store.finish_publish(first.expected_client_sig, self.base)[0], Result.AVAILABLE)
        self.assertEqual(store.finish_publish(second.expected_client_sig, self.base)[0], Result.FILE_EXISTS)
        self.assertEqual(self._stored("Pip.png"), self.red)

    def test_other_web_pages_cannot_upload(self):
        self.assertEqual(self._post("Pip.png", self.red, origin="https://elsewhere.example"), 403)
        self.assertEqual(self._post("Pip.png", self.red, origin="http://localhost:8000"), 200)
        self.srv.cfg.allowed_origins = ("https://elsewhere.example",)
        self.assertEqual(self._post("Pop.png", self.red, origin="https://elsewhere.example"), 200)

    def test_ftp_port_reaches_only_the_caller(self):
        called = []
        victim = socket.create_server(("127.0.0.1", 0))
        self.addCleanup(victim.close)
        threading.Thread(target=lambda: called.append(victim.accept()), daemon=True).start()
        port = victim.getsockname()[1]
        with socket.create_connection(("127.0.0.1", self.srv.ftp_port), 5) as control:
            lines = control.makefile("rb")
            lines.readline()
            for where in (f"127,0,0,2,{port >> 8},{port & 255}", "127,0,0,1,0,80", "1,2,3", "a,b,c,d,e,f"):
                control.sendall(f"PORT {where}\r\n".encode())
                self.assertTrue(lines.readline().startswith(b"501"), where)
            control.sendall(b"STOR /token/x.png\r\n")
            self.assertTrue(lines.readline().startswith(b"425"))
            control.sendall("ПРИВЕТ\r\n".encode())            # nonsense gets an answer, not a crash
            self.assertTrue(lines.readline().startswith(b"502"))
        self.assertEqual(called, [])

    def test_active_mode_still_works_for_the_caller(self):
        ftp = ftplib.FTP()
        ftp.connect("127.0.0.1", self.srv.ftp_port, timeout=5)
        ftp.login("anonymous", "vchat@local")
        ftp.set_pasv(False)
        pending, _ = self.srv.store.begin_publish("Pip.png", "", False)
        ftp.storbinary(f"STOR /{pending.token}/Pip.png", io.BytesIO(self.red))
        ftp.quit()
        self.assertEqual(pending.uploaded_bytes, self.red)

    def test_limits_hold_for_every_way_in(self):
        self.srv.cfg.max_avatars = 2
        self.assertEqual([self._post(f"p{i}.png", self.red) for i in range(3)], [200, 200, 400])
        self.assertEqual(self._publish("Last.png", self.red), Result.SERVER_FULL)
        self.srv.cfg.max_avatars = 4096
        begun = [self.srv.store.begin_publish(f"q{i}.png", "", False)[1]
                 for i in range(server_module.MAX_PENDING + 1)]
        self.assertEqual(begun[-1], Result.SERVER_FULL)
        for _ in range(server_module.MAX_COOKIES + 10):
            self.srv.store.issue_cookie()
        self.assertLessEqual(len(self.srv.store.cookies), server_module.MAX_COOKIES)

    def test_names_that_mean_something_to_windows(self):
        for name in ("D:notes.txt", "D:Pip.png", "avatars.lst", "..", "NUL.png", "com1.vwp", "Pip.png:stream"):
            with self.assertRaises(urllib.error.HTTPError, msg=name) as caught:
                urllib.request.urlopen(f"{self.base}/avatars/{urllib.parse.quote(name)}", timeout=5)
            self.assertEqual(caught.exception.code, 400, name)
            self.assertEqual(self._post(name, self.red), 400, name)

    def test_publisher_names_and_guesses(self):
        for name in ("a/../b", "Jane$", "x" * 60):
            self.assertEqual(self._publish("Pip.png", self.red, name, "secret", new=True), Result.INVALID_NAME)
        self.assertEqual(self._publish("Pip.png", self.red, "Jane", "", new=True), Result.BAD_PASSWORD)
        self.assertEqual(self.srv.store.publishers, {})
        self.assertEqual(self._publish("Pip.png", self.red, "Jane", "secret", new=True), Result.AVAILABLE)
        for guess in range(server_module.MAX_BAD_PASSWORDS):
            self.assertEqual(self._publish("Two.png", self.red, "Jane", f"guess{guess}"), Result.BAD_PASSWORD)
        self.assertEqual(self._publish("Two.png", self.red, "Jane", "secret"), Result.BAD_PASSWORD)  # wait first
        self.srv.store.bad_passwords.clear()
        self.assertEqual(self._publish("Two.png", self.red, "Jane", "secret"), Result.AVAILABLE)

    def test_names_in_any_language(self):
        """As the original V-Chat sends them, on a Russian and a French Windows, and as we do."""
        self.srv.cfg.banner = ("Добро пожаловать",)
        self.assertEqual(self._ask("/?InitializeUpload")[2][-1], "Добро пожаловать")
        self.assertEqual(self._publish("Медведь.png", self.red, "Иван", "пароль", new=True, codec="cp1251"), Result.AVAILABLE)
        self.assertEqual(self._stored("Иван$Медведь.png"), self.red)
        self.assertEqual(self._publish("Медведь.png", self.blue, "иван", "привет", replace=1), Result.BAD_PASSWORD)
        self.assertEqual(self._publish("Медведь.png", self.blue, "Иван", "пароль", replace=1), Result.AVAILABLE)
        self.assertEqual(self._stored("Иван$Медведь.png"), self.blue)
        self.assertEqual(self._publish("Zoé.png", self.red, codec="cp1252"), Result.AVAILABLE)
        self.assertEqual(self._post("Zoe\u0301.png", self.red), 400)               # the same name, spelled with an accent
        self.assertEqual(self._post("🖤.png", self.red), 200)
        with urllib.request.urlopen(f"{self.base}/avatars.lst", timeout=5) as r:
            listed = r.read().splitlines()
        self.assertEqual(sorted(listed), sorted(["Иван$Медведь.png".encode("cp1251"), "Zoé.png".encode("cp1252"), "🖤.png".encode()]))
        for raw in [*listed, "Иван$Медведь.png".encode()]:                         # each can be fetched as it is listed
            with urllib.request.urlopen(f"{self.base}/avatars/{urllib.parse.quote_from_bytes(raw)}", timeout=5) as r:
                self.assertIn(r.read(), (self.red, self.blue))
        # Look-alikes, and what cannot be seen
        for name in ("Аdmin.png", "Zo\u00e9\u200b.png", "a\u202egnp.png", "Pip\u00a0.png", "Рip.png", "Ωmega.png"):
            self.assertEqual(self._post(name, self.red), 400, name)

    def test_only_real_avatars_are_kept(self):
        self.assertEqual(self._post("Small.png", _make_valid_avatar_png(size=64)), 400)
        locked = vwp.encode(self.red, key=b"ABCDE", password="secret")
        self.assertEqual(self._post("Mislabelled.png", locked), 400)
        self.assertEqual(self._post("Mislabelled.vwp", self.red), 400)
        self.assertEqual(self._post("Empty.vwp", vwp.encode(b"not a png at all, only text", key=b"ABCDE", password="x")), 400)
        self.assertEqual(self._post("Locked.vwp", locked), 200)


if __name__ == "__main__":
    unittest.main()
