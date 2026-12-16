"""Drives the avatar editor in headless Chrome and checks what it saves with python/vchatfmt.

Needs: pip install playwright, and Chrome or Chromium installed.
Usage: python web/avatar-editor/tests/ui_check.py <avatar.png> [chrome executable]
The avatar is one of your own V-Chat avatars; OpenVChat ships none.
"""
import functools
import http.server
import os
import sys
import tempfile
import threading
import zlib
import struct

HERE = os.path.dirname(os.path.abspath(__file__))
EDITOR = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(EDITOR, "..", "..", "python"))

from playwright.sync_api import sync_playwright  # noqa: E402
from vchatfmt import avatar  # noqa: E402


def colours(av):
    pal = av.image.palette
    return [tuple(pal[i]) for i in av.image.pixels]


def test_png(path, w, h):
    """A plain RGB PNG with a white background and a red square, to test cropping and keying."""
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        for x in range(w):
            inside = w // 3 < x < 2 * w // 3 and h // 4 < y < 3 * h // 4
            raw += bytes((220, 30, 40) if inside else (255, 255, 255))

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
    data = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(raw))) + chunk(b"IEND", b""))
    with open(path, "wb") as f:
        f.write(data)


def main(argv):
    if not argv:
        print(__doc__.strip())
        return 1
    source = argv[0]
    chrome = argv[1] if len(argv) > 1 else None
    original = avatar.load(source)
    class Quiet(http.server.SimpleHTTPRequestHandler):
        def log_message(self, *args):
            pass
    handler = functools.partial(Quiet, directory=EDITOR)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    url = f"http://127.0.0.1:{server.server_address[1]}/index.html"
    tmp = tempfile.mkdtemp()
    results = {}
    errors = []

    def check(name, ok):
        results[name] = bool(ok)
        print(("ok    " if ok else "FAIL  ") + name)

    with sync_playwright() as p:
        browser = p.chromium.launch(executable_path=chrome) if chrome else p.chromium.launch()
        page = browser.new_page(viewport={"width": 1280, "height": 900}, accept_downloads=True)
        page.on("pageerror", lambda e: errors.append(str(e)))
        page.on("console", lambda m: errors.append(m.text) if m.type == "error" else None)
        page.goto(url)
        page.wait_for_selector("#tile19")
        page.wait_for_timeout(300)
        check("the sample avatar fills all twenty frames", page.locator(".tile.empty").count() == 0)
        page.screenshot(path=os.path.join(tmp, "editor.png"))

        before = page.evaluate("document.getElementById('prev').toDataURL()")
        page.click("#gestures button:has-text('Happy')")
        page.wait_for_timeout(250)
        check("a gesture changes the preview", page.evaluate("document.getElementById('prev').toDataURL()") != before)

        page.set_input_files("#picker", source)
        page.wait_for_function("document.getElementById('status').textContent.startsWith('Opened')")
        check("opening an avatar loads it", True)

        page.click("#save")
        with page.expect_download() as dl:
            page.click("#saveGo")
        out_png = os.path.join(tmp, "saved.png")
        dl.value.save_as(out_png)
        saved = avatar.load(out_png)
        check("the saved PNG has no problems", saved.problems() == [])
        check("the saved PNG keeps every pixel's colour", colours(saved) == colours(original))

        page.click("#save")
        page.check("input[name=kind][value=vwp]")
        page.fill("#pwNew", "has space")
        page.click("#saveGo")
        check("a password with a space is refused", "no spaces" in page.text_content("#saveErr"))
        page.fill("#pwNew", "Secret-42")
        with page.expect_download() as dl:
            page.click("#saveGo")
        out_vwp = os.path.join(tmp, "saved.vwp")
        dl.value.save_as(out_vwp)
        private = avatar.load(out_vwp, "Secret-42")
        check("the private avatar opens with its password", colours(private) == colours(original))

        page.click("#new")
        check("New empties every frame", page.locator(".tile.empty").count() == 20)
        page.set_input_files("#picker", out_vwp)
        page.fill("#pwIn", "wrong")
        page.click("#pwForm button[type=submit]")
        check("a wrong password is refused", "password" in page.text_content("#pwErr"))
        page.fill("#pwIn", "Secret-42")
        page.click("#pwForm button[type=submit]")
        page.wait_for_function("document.getElementById('status').textContent.startsWith('Opened')")
        check("the private avatar reopens in the editor", page.locator(".tile.empty").count() == 0)

        picture = os.path.join(tmp, "picture.png")
        test_png(picture, 300, 200)
        page.click("#tile7")
        page.click("#clear")
        page.set_input_files("#picker", picture)
        page.wait_for_selector("#cropDlg[open]")
        page.click("#cropFit")
        page.click("#cropOk")
        check("a cropped picture lands in the chosen frame", "Sad" in page.text_content("#status")
              and page.locator("#tile7.empty").count() == 0)
        page.click("#tool-key")
        box = page.locator("#big").bounding_box()
        page.mouse.click(box["x"] + 5, box["y"] + box["height"] / 2)
        check("keying out the white background", "transparent now" in page.text_content("#status"))
        page.click("#undo")
        check("undo", page.text_content("#status") == "Undone.")

        page.reload()
        page.wait_for_selector("#tile19")
        page.wait_for_timeout(300)
        check("work survives a reload", page.locator(".tile.empty").count() == 0
              and page.is_hidden("#sampleNote"))
        page.set_viewport_size({"width": 400, "height": 860})
        page.screenshot(path=os.path.join(tmp, "phone.png"), full_page=True)
        check("no horizontal scrolling at 400 px",
              page.evaluate("document.documentElement.scrollWidth <= window.innerWidth"))
        browser.close()
    server.shutdown()
    check("no script errors", not errors)
    for e in errors:
        print("   ", e)
    print("screenshots in", tmp)
    return 0 if all(results.values()) else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
