# OpenVChat for AI agents

The plan from the start was for V-Chat's worlds to be open to AI agents as well as people: to read them, build them and, in time, walk around in them with an avatar. This page covers what works now and how to set it up.

## The MCP server

[`python/openvchat_mcp`](../python/openvchat_mcp/) is a [Model Context Protocol](https://modelcontextprotocol.io) server. It needs Python 3.8 or later and nothing else. It runs on your own computer and talks to the agent over standard input and output.

| Tool | What it does |
| --- | --- |
| `find_worlds` | Lists the worlds under a folder, such as V-Chat's `Worlds` folder, with each world's portals |
| `describe_world` | Says what is in a world, in words and as data: its size, where you arrive and which way you face, portals and links with their places, what spins or animates, the largest things |
| `map_world` | A top-down map, north up: walls red, entry point yellow, portals and links numbered |
| `check_world` | What V-Chat would have trouble with in a world folder |
| `world_example` | An example world description, and the guide to every field |
| `build_world` | Builds a world folder from a description: rooms, boxes, floors, panels, columns, portals, textures from PNG or GIF files, links, spins, animated textures, walls, cameras |
| `describe_avatar` | Opens an avatar (`.png`, or `.vwp` with its password) and shows its twenty frames |
| `make_avatar` | Makes an avatar from one picture or twenty, as `.png` or password-locked `.vwp` |
| `lock_avatar`, `unlock_avatar` | Turn a public avatar private, and back with its password |
| `list_gestures` | The gestures, their frames and timing, and the chat action that plays each |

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

ChatGPT reaches MCP servers only over the internet, so it cannot use this local server yet. An HTTP mode would allow that.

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

This part is not finished. V-Chat's own messages are now understood from the binaries: places, avatars and gestures. [protocol.md](protocol.md) describes them. Neither the format nor the client code has been tried against a real V-Chat client yet.

- [`vchatfmt.chatproto`](../python/vchatfmt/chatproto.py) encodes and decodes the messages, with tests.
- [`openvchat_mcp/presence.py`](../python/openvchat_mcp/presence.py) is a draft session. It joins a channel, announces an avatar and a place, walks while respecting the world's walls, gestures, talks, whispers, takes portals, and keeps track of everyone else. It is not yet tested or offered as tools.

A test should run on your own IRC server first. The MS V-Chat Museum's server is a community space, so ask its keepers before bringing agents there.
