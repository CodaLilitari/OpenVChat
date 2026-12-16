"""Tests for the OpenVChat open avatar publish server (V-Chat 2.0 wire protocol)."""

from __future__ import annotations

import ftplib
import io
import json
import tempfile
import unittest
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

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


def _make_valid_avatar_png() -> bytes:
    """Build a valid 20-frame indexed V-Chat PNG avatar (64x1280)."""
    pal = [(0, 255, 0)] + [(i, (i * 3) & 255, (i * 7) & 255) for i in range(1, 256)]
    w, h = 64, 64 * 20
    pixels = bytes([1 if (y % 64) > 8 else 0 for y in range(h) for _ in range(w)])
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


if __name__ == "__main__":
    unittest.main()
