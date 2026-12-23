"""The tools OpenVChat offers agents: reading, mapping, checking and building worlds,
making avatars, and being in a world as an avatar (the vchat_* tools)."""
import base64
import json
import os
import threading
import time
import uuid

from vchatfmt import avatar, build, gif, image, mapview, originals, procedural, quantize, vwp, worldfolder
from vchatfmt._binary import FormatError

from . import client_bridge, presence
from .presence import PresenceError
from .server import ToolError

WORLD = {"type": "string", "description": "A world folder, its Data folder, or its world.wdb file."}


def _result(text, data=None, images=()):
    content = [{"type": "text", "text": text}]
    if data is not None:
        content.append({"type": "text", "text": json.dumps(data, ensure_ascii=False, indent=1)})
    for png in images:
        content.append({"type": "image", "data": base64.b64encode(png).decode("ascii"), "mimeType": "image/png"})
    out = {"content": content}
    if data is not None:
        out["structuredContent"] = data if isinstance(data, dict) else {"items": data}
    return out


def _open(world):
    try:
        return worldfolder.open_world(os.path.expanduser(world))
    except (FormatError, OSError) as error:
        raise ToolError(f"Could not open the world at {world}: {error}")


def _writable(path, overwrite):
    path = os.path.abspath(os.path.expanduser(path))
    if os.path.exists(path) and not overwrite:
        raise ToolError(f"{path} already exists. Pass overwrite: true to replace it.")
    return path


# ---- worlds ----------------------------------------------------------------------------------------

def find_worlds(root=None):
    if not root:
        root = originals.get_configured_root(auto_detect=True)
        if not root:
            raise ToolError(
                "No V-Chat worlds folder is configured yet. Pass root, set OPENVCHAT_ORIGINALS, "
                "or run 'python -m vchatfmt setup' (or OpenVChat -> World -> Import / Locate V-Chat Files...)."
            )
    root = os.path.expanduser(root)
    if not os.path.isdir(root):
        raise ToolError(f"{root} is not a folder.")
    found = []
    for folder in worldfolder.find_worlds(root):
        try:
            w = worldfolder.open_world(folder)
            d = w.describe(max_objects=0)
            found.append({"name": w.name, "world": folder, "about": (d["about"] or "")[:160],
                          "portals": [p["channel"] for p in d["portals"]], "faces": d["counts"]["faces"]})
        except Exception as error:
            found.append({"name": os.path.basename(folder), "world": folder, "error": str(error)})
    text = f"{len(found)} worlds under {root}." if found else f"No worlds under {root}."
    return _result(text, {"root": root, "worlds": found})


def originals_status():
    cfg_path = str(originals.default_config_path())
    root = originals.get_configured_root(auto_detect=True)
    bdir = originals.get_configured_binaries_dir(auto_detect=True)
    if not root:
        data = {
            "configured": False,
            "config_path": cfg_path,
            "sources": list(originals.DOWNLOAD_SOURCES),
        }
        return _result(
            "No V-Chat 2.0 files are configured yet. Run 'python -m vchatfmt setup' (or open "
            "World -> Import / Locate V-Chat Files... in openvchat-client) to point OpenVChat "
            "at your installed V-Chat folder or import a downloaded archive.",
            data,
        )
    rep = originals.scan_originals(root, binaries_dir=bdir)
    data = {
        "configured": True,
        "config_path": cfg_path,
        "vchat_root": rep.root,
        "binaries_dir": rep.binaries_dir,
        "world_count": len(rep.worlds),
        "worlds": rep.worlds,
        "avatar_count": rep.avatar_count,
        "texture_count": rep.texture_count,
        "sound_count": rep.sound_count,
        "verified_binaries": rep.verified_binary_count,
        "binaries": [
            {"name": b.name, "status": b.status, "label": b.verified_label, "path": b.path}
            for b in rep.binaries
        ],
    }
    text = (
        f"V-Chat files at {rep.root}: {len(rep.worlds)} worlds, {rep.avatar_count} avatars, "
        f"{rep.texture_count} GIF textures, {rep.sound_count} WAV sounds, "
        f"{rep.verified_binary_count}/{len(rep.binaries)} SHA-256-verified binaries."
    )
    return _result(text, data)


def describe_world(world, max_objects=60):
    w = _open(world)
    d = w.describe(max_objects=int(max_objects))
    return _result(w.narrate(d), d)


def map_world(world, size=768, save_to=None):
    w = _open(world)
    size = max(128, min(2048, int(size)))
    picture, key = mapview.draw(w, size)
    png = image.to_png(picture, alpha=False)
    if save_to:
        path = os.path.abspath(os.path.expanduser(save_to))
        with open(path, "wb") as f:
            f.write(png)
        key["saved_to"] = path
    lines = [f"Map of {w.name}: north is up, {key['units_per_pixel']} units a pixel, grid every {key['grid_every']} units."]
    lines += [f"{n['number']}: {n['kind']} {n['object']}" + (f" to {n['leads_to']}" if "leads_to" in n else
                                                            f" ({n['address']})") for n in key["numbers"]]
    return _result("\n".join(lines), key, [png])


def check_world(world):
    w = _open(world)
    problems = w.check()
    text = f"{w.name}: no problems." if not problems else f"{w.name}: {len(problems)} problems.\n- " + "\n- ".join(problems)
    return _result(text, {"world": w.folder, "problems": problems})


def build_world(spec, folder, base_dir=None, overwrite=False):
    if isinstance(spec, str):
        try:
            spec = json.loads(spec)
        except ValueError as error:
            raise ToolError(f"spec is not valid JSON: {error}")
    folder = _writable(folder, overwrite)
    base = os.path.abspath(os.path.expanduser(base_dir)) if base_dir else os.getcwd()
    try:
        report = build.build_world(spec, folder, base)
    except (FormatError, OSError, ValueError, TypeError, KeyError) as error:
        raise ToolError(f"The world was not built: {error}")
    w = worldfolder.open_world(folder)
    report["problems"] = w.check()
    text = (f"Built {w.name} in {folder}: {report['things']} things, {report['faces']} faces, "
            f"{report['walls']} walls, {report['hotlinks']} hotlinks.")
    if report["notes"]:
        text += "\nNotes:\n- " + "\n- ".join(report["notes"])
    text += "\n\n" + w.narrate()
    return _result(text, report)


def world_example():
    doc = build.__doc__
    start = doc.index("    {")
    end = doc.index("\n\n", doc.index("    }\n", start))
    example = json.loads("\n".join(line[4:] for line in doc[start:end].splitlines()))
    return _result("A world description for build_world. The guide below says what every field means.\n\n" + doc,
                   {"example": example})


# ---- avatars ---------------------------------------------------------------------------------------

def _avatar(path, password=None):
    try:
        return avatar.load(os.path.expanduser(path), password)
    except (FormatError, OSError) as error:
        raise ToolError(f"Could not open the avatar {path}: {error}")


def _sheet_png(av):
    sheet = av.contact_sheet()
    return image.to_png(image.from_indexed(sheet), alpha=False)


def describe_avatar(path, password=None, sheet=True):
    av = _avatar(path, password)
    with open(os.path.expanduser(path), "rb") as f:
        data = f.read()
    private = vwp.is_private_avatar(data)
    info = {"path": os.path.abspath(path), "private": private, "size": [av.image.width, av.image.height],
            "colours": len(av.image.palette), "problems": av.problems(),
            "frames": list(avatar.FRAMES)}
    text = (f"{'Private' if private else 'Public'} avatar, {len(av.image.palette)} colours. "
            + ("V-Chat will take it." if not info["problems"] else "Problems: " + "; ".join(info["problems"])))
    if sheet:
        text += " The picture shows its twenty frames, five to a row, in file order."
    return _result(text, info, [_sheet_png(av)] if sheet else [])


def make_texture(pattern, out, width=128, height=128, colors=None, frames=1, seed=42, overwrite=False):
    out = _writable(out, overwrite)
    os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    try:
        pic = procedural.generate_texture(
            pattern, width=int(width), height=int(height), colors=colors, frames=int(frames), seed=int(seed)
        )
    except (ValueError, TypeError) as error:
        raise ToolError(f"Could not generate texture: {error}")
    png_bytes = image.to_png(pic, alpha=False)
    if out.lower().endswith(".gif"):
        gif.save(quantize.to_indexed(pic), out)
    else:
        with open(out, "wb") as f:
            f.write(png_bytes)
    preview = pic.crop(0, 0, pic.width, pic.height // max(1, int(frames))) if int(frames) > 1 else pic
    return _result(
        f"Generated {pattern} texture ({pic.width}x{pic.height}, {int(frames)} frame(s)) at {out}.",
        {"path": out, "pattern": pattern, "width": pic.width, "height": pic.height, "frames": int(frames)},
        [image.to_png(preview, alpha=False)],
    )


def make_character_avatar(out, colors=None, accessory="lantern", password=None, overwrite=False):
    out = _writable(out, overwrite)
    os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    try:
        pics = procedural.render_character_frames(colors=colors, accessory=str(accessory or "lantern"))
        av = avatar.from_pictures(pics)
    except (FormatError, OSError, ValueError) as error:
        raise ToolError(f"Could not generate character avatar: {error}")
    if out.lower().endswith(".vwp"):
        if not password:
            raise ToolError("A private avatar (.vwp) needs a password.")
        try:
            avatar.save_vwp(av, out, password)
        except (FormatError, OSError) as error:
            raise ToolError(f"Could not lock the avatar: {error}")
    else:
        avatar.save_png(av, out)
    problems = av.problems()
    text = f"Generated 20-frame character avatar at {out} ({len(av.image.palette)} colours)."
    if problems:
        text += " Problems: " + "; ".join(problems)
    return _result(text, {"path": out, "colours": len(av.image.palette), "problems": problems}, [_sheet_png(av)])


def make_avatar(pictures, out, password=None, overwrite=False):
    if isinstance(pictures, str):
        pictures = [pictures]
    try:
        pics = [image.load(os.path.expanduser(p), key_green=True) for p in pictures]
        av = avatar.from_pictures(pics)
    except (FormatError, OSError) as error:
        raise ToolError(f"Could not make the avatar: {error}")
    out = _writable(out, overwrite)
    if out.lower().endswith(".vwp"):
        if not password:
            raise ToolError("A private avatar (.vwp) needs a password.")
        try:
            avatar.save_vwp(av, out, password)
        except FormatError as error:
            raise ToolError(str(error))
    else:
        avatar.save_png(av, out)
    info = {"saved_to": out, "colours": len(av.image.palette), "problems": av.problems()}
    how = ("one picture for every frame, so it stands still" if len(pictures) == 1 else "one picture a frame")
    return _result(f"Saved {out} ({how}, {len(av.image.palette)} colours).", info, [_sheet_png(av)])


def lock_avatar(path, out, password, overwrite=False):
    av = _avatar(path)
    out = _writable(out, overwrite)
    try:
        avatar.save_vwp(av, out, password)
    except FormatError as error:
        raise ToolError(str(error))
    return _result(f"Saved the private avatar {out}. It opens only with its password.", {"saved_to": out})


def unlock_avatar(path, out, password, overwrite=False):
    av = _avatar(path, password)
    out = _writable(out, overwrite)
    avatar.save_png(av, out)
    return _result(f"Saved the public avatar {out}.", {"saved_to": out})


def list_gestures():
    actions = {"Wave": "waves", "Happy": "smiles", "Flirt": "flirts", "Shrug": "shrugs", "Sad": "looks sad",
               "Angry": "is angry", "Silly": "does something silly"}
    out = []
    for g in avatar.GESTURES:
        item = {"name": g.name, "lasts_ms": g.length_ms,
                "frames": [avatar.FRAMES[f] for _, f in g.steps]}
        for key, action in actions.items():
            if g.name.lower().startswith(key.lower()):
                item["chat_action"] = action
        out.append(item)
    return _result("V-Chat's gestures. Others see one when its chat action is sent as a /me action, "
                   "such as \"/me waves\".", {"gestures": out})


# ---- being in a world ------------------------------------------------------------------------------
#
# The vchat_* tools wrap presence.Session. Sessions live in this process, keyed by
# the id vchat_connect returns, so they survive between tool calls (and between
# stateless HTTP requests). One agent per session: vchat_look and vchat_wait share
# the session's event cursor, and a walk in progress refuses a second walk.

MUSEUM_SERVER = "msvchatsvr.webredirect.org"     # a community space: never send agents there unasked


class _PresenceManager:
    def __init__(self):
        self._lock = threading.Lock()
        self._sessions = {}          # id -> {"session", "move" (Lock), "used"}

    def add(self, session):
        sid = uuid.uuid4().hex[:12]
        with self._lock:
            self._sessions[sid] = {"session": session, "move": threading.Lock(), "used": time.time()}
        return sid

    def _describe(self):
        return ", ".join(f"{sid} ({e['session'].nick} on {e['session'].server})"
                         for sid, e in self._sessions.items()) or "none"

    def entry(self, session_id=None):
        with self._lock:
            if session_id is None:
                if len(self._sessions) == 1:
                    sid, found = next(iter(self._sessions.items()))
                    found["used"] = time.time()
                    return sid, found
                if not self._sessions:
                    raise ToolError("Not connected anywhere yet. Call vchat_connect first.")
                raise ToolError(f"More than one session is open; say which with session. Open: {self._describe()}.")
            found = self._sessions.get(session_id)
            if found is None:
                raise ToolError(f"There is no session {session_id}. Open sessions: {self._describe()}.")
            found["used"] = time.time()
            return session_id, found

    def drop(self, sid):
        with self._lock:
            self._sessions.pop(sid, None)

    def count(self):
        with self._lock:
            return len(self._sessions)

    def close_all(self):
        with self._lock:
            entries = list(self._sessions.values())
            self._sessions.clear()
        for e in entries:
            try:
                e["session"].close()
            except Exception:
                pass


MANAGER = _PresenceManager()


def _live(session_id=None):
    """(id, entry, Session) for a tool argument, refusing a disconnected session."""
    sid, entry = MANAGER.entry(session_id)
    session = entry["session"]
    if session.closed:
        why = session.error or "the server closed the connection"
        raise ToolError(f"Session {sid} disconnected: {why}. Call vchat_connect again.")
    return sid, entry, session


class _Move:
    """One walk, join or portal trip at a time on a session; a second is refused, not queued."""

    def __init__(self, entry):
        self._lock = entry["move"]

    def __enter__(self):
        if not self._lock.acquire(blocking=False):
            raise ToolError("That session is already walking or changing channel. "
                            "Wait for it to finish (vchat_look shows where it is).")
        return self

    def __exit__(self, *exc):
        self._lock.release()
        return False


def _presence_call(fn, *args, **kwargs):
    try:
        return fn(*args, **kwargs)
    except PresenceError as error:
        raise ToolError(str(error))


def _number(value, what):
    try:
        return float(value)
    except (TypeError, ValueError):
        raise ToolError(f"{what} must be a number, not {value!r}.")


def _event_lines(events):
    lines = []
    for e in events:
        who, kind = e.get("who", ""), e.get("kind", "")
        if kind == "said":
            lines.append(f"{who} said: {e.get('text', '')}")
        elif kind == "whisper":
            lines.append(f"{who} whispered: {e.get('text', '')}")
        elif kind == "gesture":
            lines.append(f"{who} {e.get('gesture', '')}")
        elif kind == "action":
            lines.append(f"{who} {e.get('text', '')}")
        elif kind in ("arrived", "appeared"):
            lines.append(f"{who} arrived")
        elif kind == "left":
            lines.append(f"{who or 'you'} left")
        elif kind == "renamed":
            lines.append(f"{who} is now {e.get('now', '')}")
        elif kind == "joined":
            lines.append(f"joined {e.get('channel', '')}")
        elif kind in ("notice", "refused", "error", "disconnected", "portal", "world"):
            lines.append(e.get("text", kind))
    return lines


def vchat_connect(server, port=6667, nick=None, avatar=None, password=None, tls=False,
                  worlds_root=None, timeout=20, code_page=0):
    host = str(server).strip().lower().rstrip(".").split(":")[0]
    if host == MUSEUM_SERVER:
        raise ToolError("That is the MS V-Chat Museum's public server, a community space. "
                        "Agents do not join it unasked; test on your own IRC server.")
    port = int(_number(port, "port"))
    if avatar:
        avatar = os.path.basename(str(avatar).replace("\\", "/"))   # other clients get a file name
    resolved_root = os.path.expanduser(worlds_root) if worlds_root else originals.get_configured_root(auto_detect=True)
    try:
        session = presence.Session(str(server), port=port, nick=nick or "agent", avatar=avatar or None,
                                   password=password, tls=bool(tls),
                                   worlds_root=resolved_root, code_page=int(_number(code_page, "code_page")))
    except PresenceError as error:
        raise ToolError(str(error))
    try:
        session.connect(timeout=_number(timeout, "timeout"))
    except PresenceError as error:
        session.close()
        raise ToolError(str(error))
    except OSError as error:
        session.close()
        raise ToolError(f"Could not connect to {server}:{port}: {error}")
    sid = MANAGER.add(session)
    data = {"session": sid, **session.status(), "motd": session.motd()}
    text = (f"Connected to {server}:{port} as {data['nick']}. Session {sid}: pass it as session to the vchat_* "
            f"tools, or leave it out while it is the only session. Next, vchat_join a channel.")
    if data["motd"]:
        text += f" The server tells everyone who connects, and may have rules for agents in it:\n{data['motd']}"
    return _result(text, data)


def vchat_attach_client(client_url, token=None, worlds_root=None, timeout=15):
    from urllib.parse import urlparse
    parsed = urlparse(str(client_url))
    host = (parsed.hostname or "").lower()
    if host not in ("127.0.0.1", "localhost", "::1") and not token:
        raise ToolError("Connecting to a non-loopback client bridge requires a bearer token.")
    resolved_root = os.path.expanduser(worlds_root) if worlds_root else originals.get_configured_root(auto_detect=True)
    try:
        session = client_bridge.ClientSession(
            str(client_url),
            token=token or None,
            worlds_root=resolved_root,
            timeout=_number(timeout, "timeout"),
        )
    except PresenceError as error:
        raise ToolError(str(error))
    sid = MANAGER.add(session)
    data = {"session": sid, "attached_client": str(client_url), **session.status()}
    return _result(
        f"Attached to OpenVChat SDL3 client at {client_url} ({data.get('renderer', 'unknown')}, "
        f"world={data.get('world') or 'none'}). Session {sid}: vchat_look now includes the client's "
        f"live 3D rendered view.",
        data,
    )


def vchat_join(channel, session=None, world=None):
    sid, entry, live = _live(session)
    folder = os.path.expanduser(world) if world else None
    with _Move(entry):
        try:
            data = live.join(str(channel), world=folder)
        except PresenceError as error:
            raise ToolError(str(error))
        except (FormatError, OSError) as error:
            raise ToolError(f"Could not open the world for {channel}: {error}")
    data = {"session": sid, **data}
    where = f" in {data['world']}" if data.get("world") else " (the channel's world is unknown here)"
    at = data["me"]["at"]
    return _result(f"Joined {data['channel']}{where}, at x {at[0]}, z {at[2]}, facing {data['me']['facing']}.",
                   data)


def vchat_say(text, session=None):
    sid, entry, live = _live(session)
    _presence_call(live.say, str(text))
    return _result(f"You said: {text}", {"session": sid, "channel": live.channel, "said": str(text)})


def vchat_whisper(nick, text, session=None):
    sid, entry, live = _live(session)
    _presence_call(live.whisper, str(nick), str(text))
    return _result(f"You whispered to {nick}: {text}",
                   {"session": sid, "to": str(nick), "whispered": str(text)})


def vchat_gesture(gesture, session=None):
    sid, entry, live = _live(session)
    action = _presence_call(live.gesture, str(gesture))
    return _result(f"You {action}. Everyone with a V-Chat client sees the gesture.",
                   {"session": sid, "gesture": str(gesture), "action": action})


def vchat_walk(x, z, session=None):
    sid, entry, live = _live(session)
    with _Move(entry):
        data = _presence_call(live.walk_to, _number(x, "x"), _number(z, "z"))
    data = {"session": sid, **data}
    at = data["me"]["at"]
    text = f"Walked to x {at[0]}, z {at[2]}, facing {data['me']['facing']}"
    text += f" (stopped by {data['stopped_by']})." if data.get("stopped_by") else "."
    return _result(text, data)


def vchat_go_to(name, session=None):
    sid, entry, live = _live(session)
    with _Move(entry):
        data = _presence_call(live.go_to, str(name))
    data = {"session": sid, **data}
    at = data["me"]["at"]
    return _result(f"You are by {name}, at x {at[0]}, z {at[2]}, facing {data['me']['facing']}.", data)


def vchat_portal(name, session=None):
    sid, entry, live = _live(session)
    with _Move(entry):
        data = _presence_call(live.use_portal, str(name))
    data = {"session": sid, **data}
    if "note" in data:
        text = f"{name} leads to {data['leads_to']} on {data['server']}. {data['note']}"
    else:
        text = f"Through {name}: now in {data.get('channel')}" + \
               (f" ({data['world']})" if data.get("world") else "") + "."
    return _result(text, data)


def vchat_wait(session=None, seconds=10):
    sid, entry, live = _live(session)
    seconds = max(0.0, min(30.0, _number(seconds, "seconds")))
    events = live.wait(seconds)
    lines = _event_lines(events)
    text = "\n".join(lines) if lines else f"Nothing happened in {seconds:g} seconds."
    return _result(text, {"session": sid, "events": events})


def vchat_look(session=None, radius=20, map=True, map_size=768):
    sid, entry, live = _live(session)
    data = _presence_call(live.look, _number(radius, "radius"))
    data = {"session": sid, **data}
    images = []
    if hasattr(live, "frame_png"):
        rendered = live.frame_png()
        if rendered:
            images.append(rendered)
            data["rendered_view"] = True
    if map:
        if live.world is not None:
            people = [{"at": p["at"], "nick": p["nick"]} for p in data.get("people", []) if "at" in p]
            people.append({"at": data["me"]["at"], "nick": data["nick"], "me": True,
                           "bearing": live.me.bearing})
            size = max(128, min(2048, int(_number(map_size, "map_size"))))
            picture, key = mapview.draw(live.world, size, people=people)
            images.append(image.to_png(picture, alpha=False))
            by_nick = {p["nick"]: p for p in data.get("people", [])}
            data["markers"] = [{**m, **{k: by_nick[m["nick"]][k]
                                         for k in ("distance", "direction")
                                         if m.get("nick") in by_nick and k in by_nick[m["nick"]]}}
                               for m in key["people"]]
            data["map"] = key
        else:
            data["map"] = None
            data["map_note"] = ("No map: this channel's world is not known here. Connect with "
                                "worlds_root (or join with world) so its folder can be found.")
    at = data["me"]["at"]
    lines = [f"You are {data['nick']}" + (f" in {data['world']}" if data.get("world") else "") +
             f" ({data.get('channel') or 'not in a channel'}), at x {at[0]}, z {at[2]}, "
             f"facing {data['me']['facing']}."]
    for p in data.get("people", []):
        if "at" in p:
            lines.append(f"{p['nick']} is {p['distance']} units {p['direction']}, facing {p['facing']}" +
                         (f", avatar {p['avatar']}" if p.get("avatar") else "") + ".")
        else:
            lines.append(f"{p['nick']} is in the channel" +
                         ("" if p.get("uses_vchat") else " (plain IRC, no avatar place)") + ".")
    for item in data.get("nearby", [])[:10]:
        lines.append(f"{item['name']}: {item['distance']} units {item['direction']}" +
                     (f", a portal to {item['portal']}" if item.get("portal") else "") + ".")
    lines += _event_lines(data.get("events", []))
    if data.get("map_note"):
        lines.append(data["map_note"])
    if images:
        if data.get("rendered_view"):
            lines.append("Includes the live 3D rendered view from the attached SDL3 client.")
        if data.get("map"):
            lines.append("On the map you are the white mark; other avatars are the coloured numbers (see markers).")
    return _result("\n".join(lines), data, images)


def vchat_set_renderer(mode, session=None):
    sid, _, live = _live(session)
    if not hasattr(live, "set_renderer"):
        raise ToolError("vchat_set_renderer requires a session attached via vchat_attach_client.")
    data = _presence_call(live.set_renderer, str(mode))
    return _result(f"Switched renderer to {data.get('renderer', mode)}.", {"session": sid, **data})


def vchat_load_world(world, session=None):
    sid, _, live = _live(session)
    if not hasattr(live, "load_world"):
        raise ToolError("vchat_load_world requires a session attached via vchat_attach_client.")
    data = _presence_call(live.load_world, str(world))
    return _result(f"Loaded world {data.get('world', world)}.", {"session": sid, **data})


def vchat_camera(mode=None, pitch=None, y=None, session=None):
    sid, _, live = _live(session)
    if not hasattr(live, "set_camera"):
        raise ToolError("vchat_camera requires a session attached via vchat_attach_client.")
    data = _presence_call(live.set_camera, mode=mode, pitch=pitch, y=y)
    return _result(f"Camera updated (mode={mode or 'unchanged'}).", {"session": sid, **data})


def vchat_screenshot(session=None):
    sid, _, live = _live(session)
    if not hasattr(live, "frame_png"):
        raise ToolError("vchat_screenshot requires a session attached via vchat_attach_client.")
    png = live.frame_png()
    if not png:
        raise ToolError("Client did not return a rendered frame.")
    st = live.status()
    return _result(
        f"Captured live 3D frame ({len(png)} bytes, renderer={st.get('renderer', '?')}, world={st.get('world') or 'none'}).",
        {"session": sid, "bytes": len(png), "renderer": st.get("renderer"), "world": st.get("world")},
        [png],
    )


def vchat_leave(session=None, disconnect=True):
    sid, entry = MANAGER.entry(session)
    live = entry["session"]
    channel = live.channel if live.joined else None
    try:
        live.leave()
    except Exception:
        pass                                    # leaving a dead session still tidies it away
    if disconnect:
        live.close()
        MANAGER.drop(sid)
        return _result(f"Left {channel or 'the channel'} and disconnected. Session {sid} is closed.",
                       {"session": sid, "left": channel, "disconnected": True})
    data = {"session": sid, "left": channel, "disconnected": False, **live.status()}
    return _result(f"Left {channel or 'the channel'}; still connected as {live.nick}.", data)


# ---- the tool table --------------------------------------------------------------------------------

def _tool(name, title, description, properties, required, run, read_only=True, destructive=False,
          open_world=False, idempotent=True):
    return {"name": name, "title": title, "description": description,
            "inputSchema": {"type": "object", "properties": properties, "required": required,
                            "additionalProperties": False},
            "annotations": {"title": title, "readOnlyHint": read_only, "destructiveHint": destructive,
                            "idempotentHint": idempotent, "openWorldHint": open_world},
            "run": run}


OVERWRITE = {"type": "boolean", "description": "Replace the file or folder if it is already there.", "default": False}
SESSION = {"type": "string", "description": "Which connection, as vchat_connect returned it. "
                                            "May be left out while there is only one."}

TOOLS = [
    _tool("find_worlds", "Find V-Chat worlds",
          "Lists the V-Chat worlds under a folder (a V-Chat install, its Worlds folder, or anywhere), "
          "with each world's portals. If root is omitted, uses the shared OpenVChat V-Chat folder.",
          {"root": {"type": "string", "description": "Optional folder to search (defaults to configured V-Chat folder)."}},
          [], find_worlds),
    _tool("originals_status", "Check V-Chat files setup",
          "Reports the configured V-Chat 2.0 files folder (shared with openvchat-client, vchatfmt, and Blender), "
          "how many worlds, avatars, textures, and sounds are available, and SHA-256 verification status of binaries.",
          {}, [], originals_status),
    _tool("describe_world", "Describe a world",
          "Says what is in a V-Chat world, in words and as data: its size, where you arrive and which way you "
          "face, its portals and web links with where they are, what spins or animates, and its largest things. "
          "Places use V-Chat's axes: x east, z north, y up; bearings are compass degrees.",
          {"world": WORLD, "max_objects": {"type": "integer", "description": "How many things to list (60).", "default": 60}},
          ["world"], describe_world),
    _tool("map_world", "Map a world",
          "Draws a top-down map of a V-Chat world, north up: walls red, the entry point a yellow arrow, "
          "portals magenta and web links cyan, numbered. Returns the picture and what the numbers mean.",
          {"world": WORLD, "size": {"type": "integer", "description": "Longest side in pixels (768).", "default": 768},
           "save_to": {"type": "string", "description": "Also save the PNG here."}},
          ["world"], map_world),
    _tool("check_world", "Check a world",
          "Lists what V-Chat would have trouble with in a world folder: unreadable hotlinks, missing or badly "
          "sized textures, a missing or rejected palette, missing cameras, portals that cannot be walked into.",
          {"world": WORLD}, ["world"], check_world),
    _tool("world_example", "World description guide",
          "Returns an example world description for build_world and the guide to every field.",
          {}, [], world_example),
    _tool("build_world", "Build a world",
          "Builds a V-Chat world folder from a description: rooms, boxes, floors, panels, columns and portals, "
          "with colours or textures from PNG or GIF files, web links, spins, animated textures, collision walls, "
          "an entry point and an overview camera. Call world_example first for the format.",
          {"spec": {"type": "object", "description": "The world's description (see world_example)."},
           "folder": {"type": "string", "description": "The world folder to write, such as .../Worlds/MyWorld."},
           "base_dir": {"type": "string", "description": "Where texture paths in spec start from."},
           "overwrite": OVERWRITE},
          ["spec", "folder"], build_world, read_only=False),
    _tool("describe_avatar", "Describe an avatar",
          "Opens a V-Chat avatar (.png, or .vwp with its password), says whether V-Chat will take it, and shows "
          "its twenty frames.",
          {"path": {"type": "string"}, "password": {"type": "string", "description": "For a private .vwp avatar."},
           "sheet": {"type": "boolean", "description": "Include the picture of its frames.", "default": True}},
          ["path"], describe_avatar),
    _tool("make_texture", "Generate a procedural texture",
          "Generates a seamlessly tileable procedural PNG or GIF texture (or stacked multi-frame ANIM strip) "
          "for V-Chat worlds: starfield, marble, stone, brass, wood, stained_glass, aurora, portal, plaque.",
          {"pattern": {"type": "string", "enum": list(procedural.TEXTURE_PATTERNS)},
           "out": {"type": "string", "description": "Output .png or .gif path."},
           "width": {"type": "integer", "default": 128},
           "height": {"type": "integer", "default": 128},
           "colors": {"type": "object", "description": "Optional {primary, secondary, accent} hex colours."},
           "frames": {"type": "integer", "description": "Stack this many animation frames top-to-bottom (1-16).", "default": 1},
           "seed": {"type": "integer", "default": 42},
           "overwrite": OVERWRITE},
          ["pattern", "out"], make_texture, read_only=False),
    _tool("make_character_avatar", "Generate a 20-frame expressive avatar",
          "Generates an original 20-frame 128x128 V-Chat 2.0 character avatar covering every V-Chat pose "
          "(Front, Back, Idle, Happy, Wave, Sad, Angry, Shrug, Flirt, Silly 1-4) with clean green transparency. "
          "Saves .png, or .vwp with a password.",
          {"out": {"type": "string", "description": "Output .png or .vwp path."},
           "colors": {"type": "object", "description": "Optional {cloak, tunic, trim, hair, skin, glow, eyes} hex colours."},
           "accessory": {"type": "string", "enum": ["lantern", "orb", "none"], "default": "lantern"},
           "password": {"type": "string", "description": "Required when saving a private .vwp avatar."},
           "overwrite": OVERWRITE},
          ["out"], make_character_avatar, read_only=False),
    _tool("make_avatar", "Make an avatar",
          "Makes a V-Chat avatar from ordinary PNG or GIF pictures: one picture for all twenty frames, or twenty "
          "pictures in V-Chat's frame order (see list_gestures and describe_avatar for the order). See-through "
          "pixels become V-Chat's transparent green. Saves .png, or .vwp with a password.",
          {"pictures": {"type": "array", "items": {"type": "string"}, "description": "One or twenty picture files."},
           "out": {"type": "string", "description": "Where to save: name.png, or name.vwp for a private avatar."},
           "password": {"type": "string", "description": "Needed for .vwp; no spaces, at most 64 characters."},
           "overwrite": OVERWRITE},
          ["pictures", "out"], make_avatar, read_only=False),
    _tool("lock_avatar", "Make an avatar private",
          "Saves a public .png avatar as a private .vwp avatar that opens only with its password.",
          {"path": {"type": "string"}, "out": {"type": "string"}, "password": {"type": "string"}, "overwrite": OVERWRITE},
          ["path", "out", "password"], lock_avatar, read_only=False),
    _tool("unlock_avatar", "Open a private avatar",
          "Saves a private .vwp avatar as a public .png, given its password.",
          {"path": {"type": "string"}, "out": {"type": "string"}, "password": {"type": "string"}, "overwrite": OVERWRITE},
          ["path", "out", "password"], unlock_avatar, read_only=False),
    _tool("list_gestures", "List gestures",
          "Lists V-Chat's gestures: their frames, how long they last, and the chat action that plays each one.",
          {}, [], list_gestures),
    _tool("vchat_connect", "Connect to a V-Chat server",
          "Connects to an IRC server as a V-Chat avatar and returns a session id for the other vchat_* "
          "tools. The avatar is announced by file name (for example Cat.png, or a .vwp for a private one); "
          "other clients show that file from their own install. Give worlds_root (the folder holding the "
          "world folders, such as a V-Chat Worlds folder) so channels' worlds, walls and portals are known. "
          "Names and chat can have any letters and emoji. "
          "The Museum's public server is refused: test on your own server.",
          {"server": {"type": "string", "description": "The IRC server's host name or address."},
           "port": {"type": "integer", "description": "Its port (6667).", "default": 6667},
           "nick": {"type": "string", "description": "Your name in the world (agent)."},
           "avatar": {"type": "string", "description": "Avatar file to announce, such as Duggan.png."},
           "password": {"type": "string", "description": "The server password, if it has one."},
           "tls": {"type": "boolean", "description": "Wrap the connection in TLS.", "default": False},
           "worlds_root": {"type": "string", "description": "Folder holding the world folders."},
           "timeout": {"type": "number", "description": "Seconds to wait for the welcome (20).", "default": 20},
           "code_page": {"type": "integer", "description": "The alphabet of people there on the original V-Chat, if it "
                         "is neither Western nor Cyrillic, which are told apart by themselves: 1250 Central European, "
                         "1253 Greek, 1254 Turkish, 1255 Hebrew, 1256 Arabic, 1257 Baltic, 1258 Vietnamese, 874 Thai.",
                         "default": 0}},
          ["server"], vchat_connect, read_only=False, open_world=True, idempotent=False),
    _tool("vchat_join", "Join a world channel",
          "Joins a channel and appears in its world at the entry point, announcing your avatar and place. "
          "The world is read from the channel topic's v:{-a <world> block, as V-Chat does, falling back "
          "to the #V-Chat<World> name; world names its folder outright.",
          {"session": SESSION, "channel": {"type": "string", "description": "Such as #V-ChatLobby."},
           "world": {"type": "string", "description": "The world folder to use for this channel."}},
          ["channel"], vchat_join, read_only=False, open_world=True, idempotent=False),
    _tool("vchat_look", "Look around",
          "Who and what is around you: everyone in the channel (with avatar places, distances and "
          "directions when they use V-Chat), the world's things and portals nearby, anything said or "
          "done since you last looked, and a map with you in white and the other avatars numbered. "
          "Places use V-Chat's axes: x east, z north.",
          {"session": SESSION, "radius": {"type": "number", "description": "How far to list things (20).", "default": 20},
           "map": {"type": "boolean", "description": "Include the map picture.", "default": True},
           "map_size": {"type": "integer", "description": "Longest side in pixels (768).", "default": 768}},
          [], vchat_look, read_only=True, open_world=True, idempotent=False),
    _tool("vchat_say", "Say something",
          "Says something to everyone in the channel.",
          {"session": SESSION, "text": {"type": "string"}}, ["text"], vchat_say,
          read_only=False, open_world=True, idempotent=False),
    _tool("vchat_whisper", "Whisper to someone",
          "Sends a private message to one member, as V-Chat's whisper does.",
          {"session": SESSION, "nick": {"type": "string"}, "text": {"type": "string"}},
          ["nick", "text"], vchat_whisper, read_only=False, open_world=True, idempotent=False),
    _tool("vchat_gesture", "Make a gesture",
          "Plays one of V-Chat's gestures on your avatar.",
          {"session": SESSION,
           "gesture": {"type": "string", "enum": ["wave", "smile", "happy", "flirt", "shrug", "sad",
                                                  "angry", "silly", "waves", "smiles", "flirts",
                                                  "shrugs", "looks sad", "is angry", "does something silly"]}},
          ["gesture"], vchat_gesture, read_only=False, open_world=True, idempotent=False),
    _tool("vchat_walk", "Walk somewhere",
          "Walks in a straight line to x, z in the world (x east, z north), stopped by its walls. "
          "Takes about a third of a second a unit, as places go out once a second.",
          {"session": SESSION, "x": {"type": "number"}, "z": {"type": "number"}},
          ["x", "z"], vchat_walk, read_only=False, open_world=True, idempotent=False),
    _tool("vchat_go_to", "Go to a thing",
          "Walks up to a named thing in the world and faces it.",
          {"session": SESSION, "name": {"type": "string", "description": "A thing's name, as describe_world or vchat_look lists it."}},
          ["name"], vchat_go_to, read_only=False, open_world=True, idempotent=False),
    _tool("vchat_portal", "Take a portal",
          "Walks to a portal and follows it to its channel and world. A portal to another server is "
          "reported, not followed: vchat_connect there to continue.",
          {"session": SESSION, "name": {"type": "string", "description": "The portal object's name."}},
          ["name"], vchat_portal, read_only=False, open_world=True, idempotent=False),
    _tool("vchat_wait", "Wait and listen",
          "Waits up to seconds (at most 30) for something to happen — speech, whispers, gestures, "
          "arrivals — and returns what happened. An empty result just means it was quiet.",
          {"session": SESSION, "seconds": {"type": "number", "default": 10}},
          [], vchat_wait, read_only=True, open_world=True, idempotent=False),
    _tool("vchat_attach_client", "Attach to a running SDL3 client",
          "Attaches the vchat_* tools to a running OpenVChat 64-bit SDL3 client started with "
          "--agent-port <port>, so an agent can drive the client and see its live 3D rendered view "
          "in vchat_look.",
          {"client_url": {"type": "string", "description": "Loopback bridge URL, e.g. http://127.0.0.1:9123."},
           "token": {"type": "string", "description": "Bearer token if the client was started with --agent-token."},
           "worlds_root": {"type": "string", "description": "Optional V-Chat worlds folder for top-down map overlays."},
           "timeout": {"type": "number", "description": "Request timeout in seconds (15).", "default": 15}},
          ["client_url"], vchat_attach_client, read_only=False, open_world=True, idempotent=False),
    _tool("vchat_set_renderer", "Switch SDL3 client renderer",
          "Switches an attached SDL3 client live between 'classic' (world.pal nearest-neighbor) and 'modern' (SDL3 GPU).",
          {"session": SESSION, "mode": {"type": "string", "enum": ["classic", "modern"]}},
          ["mode"], vchat_set_renderer, read_only=False, open_world=True, idempotent=True),
    _tool("vchat_load_world", "Load a world in the SDL3 client",
          "Loads a world folder path or world name into an attached OpenVChat SDL3 client.",
          {"session": SESSION, "world": {"type": "string", "description": "World folder path or name."}},
          ["world"], vchat_load_world, read_only=False, open_world=True, idempotent=True),
    _tool("vchat_camera", "Adjust SDL3 client camera",
          "Switches an attached SDL3 client between 'avatar' and 'overview' camera, and optionally adjusts pitch/height.",
          {"session": SESSION,
           "mode": {"type": "string", "enum": ["avatar", "overview"]},
           "pitch": {"type": "number", "description": "Camera pitch in degrees (-80 to 80)."},
           "y": {"type": "number", "description": "Avatar eye height when in avatar mode."}},
          [], vchat_camera, read_only=False, open_world=True, idempotent=True),
    _tool("vchat_screenshot", "Capture live 3D viewport frame",
          "Returns the attached SDL3 client's latest rendered 3D viewport as an inline PNG image.",
          {"session": SESSION},
          [], vchat_screenshot, read_only=True, open_world=True, idempotent=True),
    _tool("vchat_leave", "Leave",
          "Leaves the channel and, unless disconnect is false, disconnects and closes the session.",
          {"session": SESSION, "disconnect": {"type": "boolean", "default": True}},
          [], vchat_leave, read_only=False, open_world=True, idempotent=True),
]
