"""Lane C: Adapter letting OpenVChat's MCP vchat_* tools drive a running SDL3 client
and receive its live 3D rendered viewport (/frame.png) alongside world metadata."""
import json
import urllib.error
import urllib.request

from vchatfmt import worldfolder
from .presence import PresenceError


class ClientSession:
    """Drop-in session adapter over a running openvchat-client --agent-port bridge."""

    def __init__(self, client_url, token=None, worlds_root=None, timeout=15.0):
        self.base_url = client_url.rstrip("/")
        self.token = token
        self.worlds_root = worlds_root
        self.timeout = float(timeout)
        self.closed = False
        self.error = None
        self.world = None
        self._last_state = {}
        self._read_upto = 0
        self.refresh()

    def _headers(self, extra=None):
        h = dict(extra or {})
        if self.token:
            h["Authorization"] = f"Bearer {self.token}"
        return h

    def _get(self, path):
        req = urllib.request.Request(self.base_url + path, headers=self._headers(), method="GET")
        try:
            with urllib.request.urlopen(req, timeout=self.timeout) as resp:
                return resp.read()
        except urllib.error.HTTPError as err:
            raise PresenceError(f"client bridge error {err.code}: {err.read().decode('utf-8', 'replace')}")
        except OSError as err:
            self.closed = True
            self.error = str(err)
            raise PresenceError(f"cannot reach client bridge at {self.base_url}: {err}")

    def _post_cmd(self, payload):
        raw = json.dumps(payload).encode("utf-8")
        req = urllib.request.Request(
            self.base_url + "/cmd",
            data=raw,
            headers=self._headers({"Content-Type": "application/json"}),
            method="POST",
        )
        try:
            with urllib.request.urlopen(req, timeout=self.timeout) as resp:
                data = json.loads(resp.read().decode("utf-8"))
                self._sync_state(data)
                return data
        except urllib.error.HTTPError as err:
            body = err.read().decode("utf-8", "replace")
            try:
                msg = json.loads(body).get("error", body)
            except Exception:
                msg = body
            raise PresenceError(f"client command failed: {msg}")
        except OSError as err:
            self.closed = True
            self.error = str(err)
            raise PresenceError(f"cannot reach client bridge at {self.base_url}: {err}")

    def _sync_state(self, state):
        self._last_state = state or {}
        wname = self._last_state.get("world")
        if wname and self.worlds_root and (self.world is None or self.world.name.lower() != wname.lower()):
            for folder in worldfolder.find_worlds(self.worlds_root):
                base = folder.rstrip("\\/").replace("\\", "/").split("/")[-1]
                if base.lower() == wname.lower():
                    try:
                        self.world = worldfolder.open_world(folder)
                    except Exception:
                        pass
                    break

    def refresh(self):
        data = json.loads(self._get("/state").decode("utf-8"))
        self._sync_state(data)
        return data

    def frame_png(self):
        """Returns the latest rendered 3D viewport PNG bytes from the running client, or None."""
        try:
            return self._get("/frame.png")
        except PresenceError:
            return None

    @property
    def nick(self):
        return self._last_state.get("nick", "agent")

    @property
    def server(self):
        return self._last_state.get("server", self.base_url)

    @property
    def channel(self):
        return self._last_state.get("channel") or None

    @property
    def joined(self):
        return bool(self._last_state.get("joined", self.channel))

    @property
    def me(self):
        class _Me:
            def __init__(self, bearing):
                self.bearing = bearing
        return _Me(float(self._last_state.get("me", {}).get("bearing", 0.0)))

    def _new_events(self, events):
        out = [e for e in events if e.get("n", 0) > self._read_upto]
        if out:
            self._read_upto = max(e.get("n", 0) for e in out)
        return out

    def status(self):
        st = self.refresh()
        return {
            "nick": st.get("nick", ""),
            "server": st.get("server", ""),
            "connected": bool(st.get("connected", False)),
            "channel": st.get("channel") or None,
            "world": st.get("world") or None,
            "renderer": st.get("renderer", ""),
            "me": st.get("me", {"at": [0, 0, 0], "facing": "north", "bearing": 0.0, "avatar": ""}),
        }

    def join(self, channel, world=None):
        payload = {"op": "join", "channel": channel}
        if world:
            payload["world"] = world
        self._post_cmd(payload)
        return self.status()

    def say(self, words):
        self._post_cmd({"op": "say", "text": words})

    def whisper(self, nick, words):
        self._post_cmd({"op": "whisper", "nick": nick, "text": words})

    def gesture(self, name):
        self._post_cmd({"op": "gesture", "gesture": name})
        return name

    def walk_to(self, x, z):
        self._post_cmd({"op": "walk", "x": float(x), "z": float(z)})
        return self.status()

    def face(self, bearing):
        self._post_cmd({"op": "face", "bearing": float(bearing)})
        return self.status()

    def go_to(self, name):
        if self.world is None:
            raise PresenceError("world folder unknown; pass worlds_root to use go_to by object name")
        found = self.world.place(name)
        if not found:
            raise PresenceError(f"{self.world.name} has nothing called {name}")
        _, centre, _ = found
        return self.walk_to(centre[0], centre[2])

    def use_portal(self, name):
        self._post_cmd({"op": "portal", "name": name})
        return self.status()

    def set_renderer(self, mode):
        self._post_cmd({"op": "set_renderer", "mode": mode})
        return self.status()

    def load_world(self, world):
        self._post_cmd({"op": "load_world", "world": str(world)})
        return self.status()

    def set_camera(self, mode=None, pitch=None, y=None):
        payload = {"op": "set_camera"}
        if mode is not None:
            payload["mode"] = str(mode)
        if pitch is not None:
            payload["pitch"] = float(pitch)
        if y is not None:
            payload["y"] = float(y)
        self._post_cmd(payload)
        return self.status()

    def look(self, radius=20.0):
        st = self.refresh()
        out = self.status()
        out["people"] = []
        for p in st.get("people", []):
            item = dict(p)
            if "at" in item and "direction" not in item:
                item["direction"] = "nearby"
            out["people"].append(item)
        out["portals"] = st.get("portals", [])
        out["events"] = self._new_events(st.get("events", []))
        return out

    def wait(self, seconds):
        import time
        deadline = time.time() + max(0.0, float(seconds))
        while True:
            st = self.refresh()
            ev = self._new_events(st.get("events", []))
            if ev or time.time() >= deadline:
                return ev
            time.sleep(0.15)

    def leave(self):
        self._post_cmd({"op": "leave", "disconnect": False})

    def close(self):
        self.closed = True
