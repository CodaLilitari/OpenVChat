#!/usr/bin/env python3
"""The browser version in a real browser: typing, emoji, pasting, opening a folder, dense screens.

    pip install playwright          (it uses the Chrome that is installed)
    python client/tests/test_web_client.py <folder with index.html, index.js and index.wasm> [unittest options]

With PICTURES set to a folder, it saves there what the page looked like.
"""
import functools
import http.server
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import test_client_network as network  # noqa: E402
from vchatfmt import image  # noqa: E402

GATEWAY = os.path.join(HERE, "..", "..", "tools", "ws_irc_gateway.py")
CHANNEL = "#тест"
BUNDLE = None           # set from the command line

# What a page may not do by itself is allowed here, so that nothing asks.
CHROME = ["--use-gl=angle", "--use-angle=swiftshader", "--enable-unsafe-swiftshader", "--no-sandbox"]


class Files(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass


class BrowserTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        try:
            from playwright.sync_api import sync_playwright
        except ImportError:
            raise unittest.SkipTest("needs playwright")
        cls.web = http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(Files, directory=BUNDLE))
        threading.Thread(target=cls.web.serve_forever, daemon=True).start()
        cls.site = "http://127.0.0.1:%d" % cls.web.server_address[1]
        cls.playwright = sync_playwright().start()
        cls.chrome = cls.playwright.chromium.launch(channel="chrome", args=CHROME)

    @classmethod
    def tearDownClass(cls):
        cls.chrome.close()
        cls.playwright.stop()
        cls.web.shutdown()

    def open(self, density=1, arguments=()):
        context = self.chrome.new_context(viewport={"width": 1280, "height": 760}, device_scale_factor=density)
        self.addCleanup(context.close)
        context.grant_permissions(["clipboard-read", "clipboard-write"], origin=self.site)
        page = context.new_page()
        self.problems = []
        page.on("pageerror", lambda error: self.problems.append(str(error)))
        # The page's own script makes Module; this adds the command line to it.
        page.add_init_script("""{
            let module;
            Object.defineProperty(window, 'Module', {
                get: () => module, set: (m) => { m.arguments = %s; module = m; }});
        }""" % json.dumps(arguments))
        page.goto(self.site + "/index.html")
        page.wait_for_function("document.getElementById('status').textContent.startsWith('Ready')", timeout=60000)
        page.wait_for_timeout(1500)
        if "classic" in arguments:                          # close the window that asks for V-Chat's files
            page.keyboard.press("Escape")
        else:
            page.mouse.click(807, 108)
        page.wait_for_timeout(500)
        return page

    def connected(self, density=1, arguments=()):
        irc = network.Irc()
        port = network.free_port()
        gateway = subprocess.Popen([sys.executable, GATEWAY, "--host", "127.0.0.1", "--port", str(port),
                                    "--irc-host", "127.0.0.1", "--irc-port", str(irc.port)],
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.addCleanup(gateway.wait)
        self.addCleanup(gateway.terminate)
        self.addCleanup(irc.listener.close)
        network_up = time.monotonic() + 15
        while True:
            try:
                network.socket.create_connection(("127.0.0.1", port), 1).close()
                break
            except OSError:
                self.assertLess(time.monotonic(), network_up, "the gateway does not start")
                time.sleep(0.1)
        page = self.open(density, ["--server", "127.0.0.1", "--port", str(port), "--nick", "Web",
                                   "--channel", CHANNEL, *arguments])
        self.wait(lambda: any(line == b"JOIN " + CHANNEL.encode() for _, line in irc.lines), page, "it does not join")
        return page, irc

    def wait(self, ready, page, problem, seconds=20):
        until = time.monotonic() + seconds
        while not ready():
            self.assertEqual(self.problems, [])
            if time.monotonic() > until:
                self.picture(page, self.id().rsplit(".", 1)[-1] + "_failed")
                self.fail(problem)
            page.wait_for_timeout(50)

    def said(self, page, words):
        """Did the page say this to screen readers? What it shows is a picture, which nobody can ask."""
        return words in page.evaluate("document.getElementById('openvchat-sr-live').innerText")

    def picture(self, page, name):
        data = page.screenshot()
        if os.environ.get("PICTURES"):
            os.makedirs(os.environ["PICTURES"], exist_ok=True)
            with open(os.path.join(os.environ["PICTURES"], name + ".png"), "wb") as f:
                f.write(data)
        return data

    def frames(self, page):
        """Lets the page draw a few times. The client takes what is typed when it draws, which can take a while here."""
        page.wait_for_timeout(200)
        page.evaluate("new Promise((done) => { let n = 8; const next = () => (n-- ? requestAnimationFrame(next) : done()); next(); })")

    def sends(self, page, irc, words):
        self.frames(page)
        page.keyboard.press("Enter")
        line = b"PRIVMSG " + CHANNEL.encode() + b" :" + words.encode()
        self.wait(lambda: any(sent == line for _, sent in irc.lines), page,
                  "%r did not arrive; what did: %r" % (words, [
                      sent.decode("utf-8", "replace") for _, sent in irc.lines if b"PRIVMSG" in sent and b"X-VCHAT" not in sent]))
        self.frames(page)

    def test_chat(self):
        page, irc = self.connected()
        wait, keys = page.wait_for_timeout, page.keyboard
        chrome = page.context.new_cdp_session(page)

        # What people write here, and what they wrote in 1998.
        channel = CHANNEL.encode()
        irc.send(b":Friend!f@h PRIVMSG " + channel + " :Съешь ещё булок 🖤".encode())
        irc.send(b":Friend!f@h PRIVMSG " + channel + b" :" + "Привет из 1998 года".encode("cp1251"))
        for words in ("Съешь ещё булок 🖤", "Привет из 1998 года"):
            self.wait(lambda: self.said(page, "Friend says: " + words), page, "%r was not shown" % words)

        keys.press("Enter")                                 # to the chat
        self.frames(page)
        keys.type("Hello :black_heart: ", delay=30)
        for letter, key in zip("Привет", ("KeyG", "KeyH", "KeyB", "KeyD", "KeyT", "KeyN")):     # a Russian keyboard
            chrome.send("Input.dispatchKeyEvent", {"type": "keyDown", "text": letter, "key": letter, "code": key})
            chrome.send("Input.dispatchKeyEvent", {"type": "keyUp", "key": letter, "code": key})
            wait(40)
        self.sends(page, irc, "Hello 🖤 Привет")

        keys.insert_text("👩‍🚀🇺🇦")                             # as the computer's emoji panel does
        self.frames(page)
        keys.type(" ok", delay=30)
        self.sends(page, irc, "👩‍🚀🇺🇦 ok")

        page.evaluate("navigator.clipboard.writeText('вставка 🖤')")
        keys.type("a ", delay=30)
        self.frames(page)
        keys.press("Control+V")
        self.sends(page, irc, "a вставка 🖤")

        chrome.send("Input.imeSetComposition", {"text": "にほん", "selectionStart": 3, "selectionEnd": 3})
        self.frames(page)
        self.picture(page, "web_input_method")
        chrome.send("Input.insertText", {"text": "日本"})
        self.sends(page, irc, "日本")

        # A letter and an emoji before the client draws again, as on a slow computer: they stay in order.
        page.evaluate("""() => {
            const field = document.activeElement;
            for (const [type, code] of [['keydown', 88], ['keypress', 120], ['keyup', 88]])
                field.dispatchEvent(new KeyboardEvent(type, {
                    key: 'x', code: 'KeyX', keyCode: code, charCode: type == 'keypress' ? code : 0, bubbles: true}));
            field.value = '🖤';
            field.dispatchEvent(new InputEvent('input'));
        }""")
        self.sends(page, irc, "x🖤")

        keys.type("copy me ", delay=30)
        keys.insert_text("🖤")
        self.frames(page)
        keys.press("Control+A")
        self.frames(page)
        keys.press("Control+X")
        copied = []

        def cut():
            copied[:] = [page.evaluate("navigator.clipboard.readText()")]
            return copied == ["copy me 🖤"]
        self.wait(cut, page, copied)                        # if it isn't, the list says what is there

        page.mouse.click(681, 705)                          # the emoji button, and the first black cat
        self.frames(page)
        self.picture(page, "web_picker")
        keys.insert_text("чёрная кошка")
        self.frames(page)
        keys.press("Enter")
        self.frames(page)
        self.sends(page, irc, "🐈‍⬛")

        page.mouse.click(640, 300)                          # to the world: letters are not typed there
        self.wait(lambda: page.evaluate("document.activeElement.tagName") != "TEXTAREA", page, "the text field stays")
        self.picture(page, "web_chat")
        self.assertEqual(self.problems, [])

    def test_the_classic_window(self):
        page, irc = self.connected(2, ["--renderer", "classic"])
        irc.send(b":Friend!f@h PRIVMSG " + CHANNEL.encode() + " :Съешь ещё булок 🖤".encode())
        self.wait(lambda: self.said(page, "Friend says: Съешь ещё булок 🖤"), page, "that was not shown")
        keys = page.keyboard
        keys.press("Enter")
        self.frames(page)
        keys.type("Hi ", delay=30)
        self.frames(page)
        keys.press("Control+.")
        self.frames(page)
        keys.insert_text("чёрная кошка")
        self.frames(page)
        self.picture(page, "web_classic_picker")
        keys.press("Enter")
        self.frames(page)
        self.sends(page, irc, "Hi 🐈‍⬛")
        keys.press("Escape")
        self.frames(page)
        keys.press("Control+1")
        self.wait(lambda: any(line.endswith(b":\x01ACTION waves\x01") for _, line in irc.lines), page, "nobody waved")
        self.picture(page, "web_classic")
        self.assertEqual(self.problems, [])

    def test_opens_a_folder(self):
        folder = tempfile.mkdtemp(prefix="openvchat-web-")
        self.addCleanup(shutil.rmtree, folder, True)
        root = os.path.join(folder, "Мой V-Chat")
        os.mkdir(root)
        network.make_worlds(root)
        page = self.open()
        page.set_input_files("#world-files", root)
        self.wait(lambda: self.said(page, "Lobby"), page, "the Lobby did not open")
        self.picture(page, "web_world")

        # One world alone, and files that are no use: the page has to live on.
        page = self.open()
        page.set_input_files("#world-files", os.path.join(root, "Worlds", "Обсерватория"))
        self.wait(lambda: self.said(page, "Обсерватория"), page, "the world did not open")
        page = self.open()
        world = os.path.join(root, "Worlds", "Den")
        with open(os.path.join(world, "Data", "world.wdb"), "wb") as f:
            f.write(b"WDBV\xff\xff\xff\xff not a world")
        page.set_input_files("#world-files", world)
        self.wait(lambda: page.evaluate("document.getElementById('status').textContent").startswith("Read "), page,
                  "the files were not read")
        page.keyboard.press("Enter")
        self.frames(page)
        page.keyboard.type("still here", delay=30)
        self.frames(page)
        page.keyboard.press("Control+A")
        self.frames(page)
        page.keyboard.press("Control+C")
        self.wait(lambda: page.evaluate("navigator.clipboard.readText()") == "still here", page, "the page has stopped")

    def test_dense_screen(self):
        # The menu bar goes all the way across, and nothing is drawn at half its size.
        page = self.open(density=2)
        picture = image.read_png(self.picture(page, "web_dense"))
        self.assertEqual((picture.width, picture.height), (2560, 1520))
        self.assertEqual(picture.pixel(2540, 90), picture.pixel(1280, 90))
        self.assertNotEqual(picture.pixel(2540, 90), picture.pixel(2540, 1000))


if __name__ == "__main__":
    if len(sys.argv) < 2 or not os.path.isfile(os.path.join(sys.argv[1], "index.wasm")):
        sys.exit(__doc__)
    BUNDLE = os.path.abspath(sys.argv.pop(1))
    unittest.main()
