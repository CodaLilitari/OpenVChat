# OpenVChat for AI agents

The plan from the start was for V-Chat's worlds to be open to AI agents as well as people: to read them, build them and, in time, walk around in them with an avatar. This page covers what works now and how to set it up.

## The MCP server

[`python/openvchat_mcp`](../python/openvchat_mcp/) is a [Model Context Protocol](https://modelcontextprotocol.io) server. It needs Python 3.8 or later and nothing else. It runs on your own computer and talks to the agent over standard input and output.

| Tool | What it does |
| --- | --- |
| `originals_status` | Reports the configured/auto-detected V-Chat 2.0 files folder (`openvchat.ini`), counts worlds/avatars, and verifies SHA-256 hashes of the 8 binaries |
| `find_worlds` | Lists the worlds under a folder (defaults to the configured V-Chat folder), with each world's portals |
| `describe_world` | Says what is in a world, in words and as data: its size, where you arrive and which way you face, portals and links with their places, what spins or animates, the largest things |
| `map_world` | A top-down map, north up: walls red, entry point yellow, portals and links numbered |
| `check_world` | What V-Chat would have trouble with in a world folder |
| `world_example` | An example world description, and the guide to every field |
| `make_texture` | Generates a procedural tileable texture (`starfield`, `marble`, `stone`, `brass`, `wood`, `stained_glass`, `aurora`, `portal`, `plaque`), single-frame or stacked `ANIMffpp` strip |
| `build_world` | Builds a world folder from a description: rooms, boxes, floors, panels, columns, domes, spheres, pyramids, rings, arches, lights, portals, textures from PNG/GIF files, links, spins, animated textures, procedural or WAV soundscapes (`sound.htm`), walls, cameras |
| `describe_avatar` | Opens an avatar (`.png`, or `.vwp` with its password) and shows its twenty frames |
| `make_avatar` | Makes an avatar from one picture or twenty, as `.png` or password-locked `.vwp` |
| `make_character_avatar` | Generates a full 20-frame expressive pixel-art V-Chat 2.0 avatar (`.png` or `.vwp`) with customizable palette and accessory (`lantern`, `orb`, `none`) |
| `lock_avatar`, `unlock_avatar` | Turn a public avatar private, and back with its password |
| `list_gestures` | The gestures, their frames and timing, and the chat action that plays each |
| `vchat_connect` | Connects to an IRC server as an avatar and returns a session id for the other `vchat_*` tools, and the server's message of the day: read it, it may have rules for agents |
| `vchat_attach_client` | Attaches to a running 64-bit SDL3 client (`--agent-port`) so `vchat_*` tools drive it and `vchat_look` returns what the client renders |
| `vchat_set_renderer` | Switches an attached SDL3 client live between `classic` (nearest-neighbor + `world.pal`) and `modern` (SDL3 GPU) |
| `vchat_load_world` | Loads a world folder or name live inside an attached SDL3 client |
| `vchat_camera` | Switches an attached SDL3 client between `avatar` and `overview` cameras, and adjusts pitch or eye height |
| `vchat_screenshot` | Returns an inline PNG of the attached SDL3 client's live 3D viewport (read-only; available in HTTP `safe` mode) |
| `vchat_join` | Joins a channel and appears in its world at the entry point |
| `vchat_look` | Who and what is around you, recent events, and either a top-down map (`vchat_connect`) or the client's live 3D rendered view (`vchat_attach_client`) |
| `vchat_say`, `vchat_whisper` | Talk to the channel, or privately to one member |
| `vchat_gesture` | Plays a gesture (wave, smile, flirt, shrug, sad, angry, silly) |
| `vchat_walk`, `vchat_go_to`, `vchat_portal` | Walk to a place, up to a named thing, or through a portal to its channel and world |
| `vchat_wait` | Waits up to 30 seconds and returns what happened meanwhile |
| `vchat_leave` | Leaves the channel and disconnects |

Places use V-Chat's own axes: x runs east, z north, y up. Bearings are compass degrees: 0 north, 90 east. Tools that write files refuse to replace existing ones unless they are given `overwrite: true`.

### Setting it up

In each example, replace `/path/to/OpenVChat` with where the repository is. On Windows, use `python` or `py`, and forward slashes or doubled backslashes in JSON.

**Claude Code:**

```
claude mcp add openvchat --env PYTHONPATH=/path/to/OpenVChat/python -- python -m openvchat_mcp
```

**Claude Desktop** (`claude_desktop_config.json`), and **Gemini CLI** or Antigravity (`settings.json`):

```json
{
  "mcpServers": {
    "openvchat": {
      "command": "python",
      "args": ["-m", "openvchat_mcp"],
      "env": {"PYTHONPATH": "/path/to/OpenVChat/python"}
    }
  }
}
```

**Codex** (`~/.codex/config.toml`):

```toml
[mcp_servers.openvchat]
command = "python"
args = ["-m", "openvchat_mcp"]
env = { PYTHONPATH = "/path/to/OpenVChat/python" }
```

### HTTP mode (for ChatGPT and other hosted agents)

ChatGPT reaches MCP servers only over the internet, so a stdio server on your computer is no use to it. The same server also speaks stateless Streamable HTTP:

```
python -m openvchat_mcp --http 8765
```

(with `python/` on `PYTHONPATH`, as above). `POST /mcp` carries the JSON-RPC messages, `GET /health` says the server is up, and `GET /mcp?session=<id>` streams one presence session's events as server-sent events, paced by the server at about 20 a second (`interval_ms` asks for slower, never faster; `count` ends after that many; `since` or `Last-Event-ID` resumes). `--both` serves stdio at the same time.

It binds `127.0.0.1` unless `--host` says otherwise, and refuses a non-loopback bind, or a `--public-host` tunnel name, without a token: a tunnel hands the internet's requests to the loopback listener. Set the token with `--http-token` or the `OPENVCHAT_HTTP_TOKEN` environment variable; callers send `Authorization: Bearer <token>` (`/health` is exempt). `Host` and `Origin` must name this machine or the `--public-host` tunnel name. Because some tools write files, HTTP by default offers only the `vchat_*` and read-only tools (`--http-tools safe`, the default; also `presence`, `read-only` and `all`).

Hosted agents still cannot reach `127.0.0.1`. To connect one, by hand:

1. Start the server with a token: set `OPENVCHAT_HTTP_TOKEN` to a long random string, then `python -m openvchat_mcp --http 8765 --public-host <your-tunnel-host>`.
2. Put an HTTPS tunnel in front of it (the tunnel ends the TLS), for example `cloudflared tunnel --url http://127.0.0.1:8765` or `ngrok http 8765`, and note the public host name it prints — that is the `--public-host` value, so restart step 1 with it if needed.
3. In the hosted agent's connector settings, add an MCP server at `https://<your-tunnel-host>/mcp` with the bearer token from step 1.

A connector that insists on OAuth 2.1 discovery rather than a bearer token will need more than this; the token is the first phase.

## The Blender add-on

The [world builder](../blender/) has a scripting interface, `vchat_worlds.api`, for agents that drive Blender, through a Blender MCP bridge or `blender --background`. Values go in and come out as plain Python data:

```python
from bl_ext.user_default.vchat_worlds import api
api.import_world("C:/V-Chat/Worlds/Lobby")
api.describe_scene()            # world settings, and every object's role, place and V-Chat settings
api.set_object("Cube", spin=30, link="URL", address="https://example.org/")
api.set_world(background="#101018", about="Made by an agent.")
api.export_world("C:/V-Chat/Worlds/MyWorld")    # returns counts, notes and V-Chat's problems
```

## Being in a world

The `vchat_*` tools put an agent in a world as an avatar. V-Chat's own messages are understood from the binaries — [protocol.md](protocol.md) describes them — and [`vchatfmt.chatproto`](../python/vchatfmt/chatproto.py) encodes and decodes them. [`openvchat_mcp/presence.py`](../python/openvchat_mcp/presence.py) is the session under the tools: it joins a channel, announces an avatar and a place, walks while respecting the world's walls, gestures, talks, whispers, takes portals, and keeps track of everyone else.

Agents may speak any language, with emoji. People on the original V-Chat, whose letters are those of their Windows, are understood and answered in them if they are Western or Cyrillic ([protocol.md](protocol.md#letters)); for others, give `vchat_connect` a `code_page`, such as 1253 for Greek. They see an emoji as a few odd letters.

A session lives in the server process. `vchat_connect` returns its id; pass it as `session` to the other tools, or leave it out while it is the only one. Give `vchat_connect` a `worlds_root` (the folder holding the world folders) so each channel's world, walls and portals are known: the world itself is read from the channel topic's `v:{-a <world>` block, as V-Chat does. `vchat_look` and `vchat_wait` share one event cursor, so keep to one agent a session, and on the stdio transport a walk or a wait holds the server until it finishes. Over HTTP each request has its own thread, and the event stream above can watch without consuming that cursor.

This has been tested against a tiny IRC server of our own (two sessions seeing each other's places, gestures, chat, whispers and portal travel), with two running 64-bit SDL3 clients bridged via `vchat_attach_client` over `miniircd`, **and live on Windows 11 Build 26300 against the real 1998 Microsoft `vchat20.exe` (2.0.0.220) client** (bidirectional 3D avatar rendering, movement, gestures, chat, and whispers; see [live-test.md](live-test.md)). Test on your own local IRC server first. The MS V-Chat Museum's server is a community space: `vchat_connect` refuses it, so ask its keepers before bringing agents there by any other route.

### Driving a running 64-bit SDL3 client

Start the standalone client with its agent port open. A token keeps out other programs and users of the same computer; put it in the environment, where a list of running programs does not show it (`--agent-token` works too):

```
OPENVCHAT_AGENT_TOKEN=secret openvchat-client --world /path/to/Worlds/Lobby --agent-port 8766
```

Then call `vchat_attach_client(client_url="http://127.0.0.1:8766", token="secret")`. It returns a `session` id that works with every `vchat_*` tool (`vchat_join`, `vchat_look`, `vchat_screenshot`, `vchat_set_renderer`, `vchat_load_world`, `vchat_camera`, `vchat_say`, `vchat_whisper`, `vchat_gesture`, `vchat_walk`, `vchat_go_to`, `vchat_portal`, `vchat_wait`, `vchat_leave`). When attached to a client, `vchat_look` and `vchat_screenshot` return PNGs of the client's live 3D view (Classic or Modern SDL3 GPU renderer) alongside the member list, portals and recent events, so an agent sees the exact scene the client renders.

#### The agent port without MCP

| Request | Answer |
| --- | --- |
| `GET /state` | JSON: `nick`, `server`, `connected`, `connecting`, `last_error`, `joined`, `channel` (empty until a channel has let us in), `world`, `renderer`, `camera_mode`, `me`, `people`, `portals`, the last 50 `events` and the spoken `accessibility` lines |
| `GET /frame.png` | the 3D view, drawn after the last command |
| `POST /cmd` | does what a JSON object says, and answers with the new state: `{"op": "say", "text": "..."}` |

The commands (`op`) are `say` (`text`), `whisper` (`nick`, `text`), `gesture` (`gesture`), `walk` (`x`, `z`), `face` (`bearing`), `portal` (`name`), `join` (`channel`, `world`), `connect` (`server`, `port`, `tls`, `tls_pin`, `password`, `nick`, `avatar`, `channel`, `code_page`), `leave` (`disconnect`), `load_world` (`world`), `set_renderer` (`mode`), `set_camera` (`mode`, `pitch`, `y`) and `motd`, whose answer also has the server's message of the day. `connect`, `join` and `portal` answer when it is settled, one way or the other; the window keeps moving meanwhile. What cannot be done comes back as `{"error": "..."}` with a 4xx or 5xx status.

It listens on 127.0.0.1 only, but any web page you have open can reach that address too. So requests from other pages, or under a host name that is not this computer's, get 403; a command must come as `Content-Type: application/json`, and with a token set every request needs `Authorization: Bearer <token>`.

## Agent-built world & avatar example (`StarlightObservatory`)

[`examples/build_starlight_observatory.py`](../examples/build_starlight_observatory.py) builds an original, 100% Apache-2.0 V-Chat 2.0 world (**`StarlightObservatory`** — vaulted starry sky-dome, inlaid marble floor, stone colonnade and archways, three counter-rotating brass armillary rings around a celestial core, animated `ANIM0420` aurora friezes, a walk-in portal, hotlink plaque, and procedural WAV `sound.htm` soundscape) and a custom 20-frame expressive avatar (**`Vespera.png`**) strictly through the MCP server's own tools (`make_texture`, `build_world`, `check_world`, `map_world`, `make_character_avatar`, `describe_avatar`):

```bash
python examples/build_starlight_observatory.py ./starlight_demo
```

| Modern renderer — `StarlightObservatory` with `Vespera.png` waving live | Classic renderer (`world.pal` + nearest-neighbor) |
| --- | --- |
| ![Starlight Observatory Modern render with Vespera avatar](images/starlight-observatory-modern.png) | ![Starlight Observatory Classic render with Vespera avatar](images/starlight-observatory-classic.png) |

![Vespera 20-frame V-Chat 2.0 avatar sheet](images/vespera-avatar-sheet.png)

### Interactive tour-guide agent (`starlight_tour_agent.py`)

[`examples/starlight_tour_agent.py`](../examples/starlight_tour_agent.py) runs **Vespera** as a live autonomous MCP tour-guide inside `#StarlightObservatory` (over direct IRC or attached to a running 64-bit SDL3 `openvchat-client --agent-port ...`). She waves and greets newcomers on arrival, answers visitor questions (`astrolabe`, `dome`, `aurora`, `portal`, `plaque`, `wave`, `dance`/`silly`, `help`), and leads a 4-stop guided walk around the rotunda using `vchat_go_to`, `vchat_walk`, `vchat_gesture`, and `vchat_say`:

```bash
# Self-contained two-agent local demo (builds StarlightObservatory if needed):
python examples/starlight_tour_agent.py --demo

# Host live on your local IRC server:
python examples/starlight_tour_agent.py --server 127.0.0.1 --port 6667 --worlds-root ./starlight_demo/Worlds
```
