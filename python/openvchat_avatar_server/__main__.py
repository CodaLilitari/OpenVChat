"""CLI entry point: python -m openvchat_avatar_server."""

from __future__ import annotations

import argparse
import signal
import sys
import threading
from pathlib import Path

from vchatfmt import letters

from .server import AvatarServer, AvatarServerConfig


def main(argv=None) -> int:
    letters.print_every_letter()
    ap = argparse.ArgumentParser(
        prog="openvchat_avatar_server",
        description="OpenVChat Avatar Publish & Download Server (V-Chat 2.0 compatible)",
    )
    ap.add_argument("--data-dir", required=True, type=Path, help="Directory for avatars & publishers.json")
    ap.add_argument("--host", default="127.0.0.1", help="Bind address (default: 127.0.0.1)")
    ap.add_argument("--http-port", type=int, default=8080, help="HTTP port (default: 8080)")
    ap.add_argument("--ftp-port", type=int, default=2121, help="Anonymous FTP upload port (default: 2121)")
    ap.add_argument("--public-host", default="", help="Hostname advertised in UploadTo/AvailableURL")
    ap.add_argument("--staging", action="store_true", help="Hold uploaded avatars in staging/ for review")
    ap.add_argument("--no-validate", action="store_true", help="Skip vchatfmt PNG/.vwp format validation")
    ap.add_argument("--allow-open-replace", action="store_true",
                    help="Let anyone replace an avatar that has no publisher (off by default)")
    ap.add_argument("--allow-origin", action="append", default=[], metavar="ORIGIN",
                    help="A web page elsewhere that may upload, e.g. https://example.org; repeat, or '*' for any")
    args = ap.parse_args(argv)

    cfg = AvatarServerConfig(
        data_dir=args.data_dir,
        host=args.host,
        http_port=args.http_port,
        ftp_port=args.ftp_port,
        public_host=args.public_host,
        staging=args.staging,
        validate_avatars=not args.no_validate,
        allow_open_replace=args.allow_open_replace,
        allowed_origins=tuple(args.allow_origin),
    )
    srv = AvatarServer(cfg)
    srv.start()
    print(
        f"OpenVChat Avatar Server listening on http://{cfg.host}:{srv.http_port} "
        f"(FTP upload on {cfg.host}:{srv.ftp_port}, data={cfg.data_dir})",
        flush=True,
    )

    if cfg.host not in ("127.0.0.1", "localhost", "::1"):
        print("This server is reachable from other machines. Publishers' passwords travel in V-Chat's own "
              "scrambled form, which anyone on the path can undo"
              + ("." if cfg.staging else "; and without --staging, uploads appear at once, unreviewed."),
              flush=True)

    stop_evt = threading.Event()

    def _handle_sig(_sig, _frame):
        stop_evt.set()

    signal.signal(signal.SIGINT, _handle_sig)
    signal.signal(signal.SIGTERM, _handle_sig)
    try:
        while not stop_evt.is_set():
            stop_evt.wait(0.5)
    finally:
        srv.stop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
