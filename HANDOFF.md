# Handoff — 15 December 2026

Where OpenVChat stands, and what comes next. Written by Red at a pause.

## Done and tested

- **Formats and the library** ([`python/vchatfmt`](python/)): worlds, avatars, private avatars, palettes, hotlinks and GIF textures. Every shipped file round-trips.
- **Avatar editor** ([`web/avatar-editor`](web/avatar-editor/)): live on GitHub Pages.
- **World builder** ([`blender/`](blender/)): a Blender 4.2+ add-on that imports and exports worlds. All 53 shipped worlds import and export unchanged. Two fixes came out of that work: texture `v` runs up from the bottom of the image, and GIF transparency follows the client. The Pages site also offers the add-on's zip.
- **Agent tools, offline** ([docs/agents.md](docs/agents.md)):
  - `vchatfmt` gained `image`, `quantize`, `worldfolder`, `mapview` and `build`.
  - The MCP server [`python/openvchat_mcp`](python/openvchat_mcp/) offers 11 tools: describe, map, check and build worlds, and make and lock avatars.
  - The add-on has a scripting interface, `vchat_worlds.api`.
- **V-Chat's IRC protocol**, read from the binaries ([docs/protocol.md](docs/protocol.md)):
  - Gestures are `/me` actions with fixed words.
  - Places and avatars travel in binary `X-VCHAT` CTCP messages; their header, checksum and quoting are known.
  - `vchatfmt.chatproto` implements and tests all of this.

Tests: `python -m unittest discover -s tests` in `python/` (58 tests). In `blender/tests`, run the add-on's tests with `pip install bpy`. Setting `OPENVCHAT_ORIGINALS` also runs the checks against the shipped files.

## Started, not finished

- [`python/openvchat_mcp/presence.py`](python/openvchat_mcp/presence.py) is a **draft**: an IRC session that joins a world's channel as an avatar. It walks (stopped by walls), faces, gestures, talks, whispers, takes portals, and tracks everyone else. It is written but not yet run, and not yet offered as MCP tools.

## Next, in order

1. Test `presence.py` against a small local IRC server: two sessions should see each other's places, gestures and chat. A tiny server in the test file is enough.
2. Offer it as MCP tools: `vchat_connect`, `vchat_join`, `vchat_look` (with a map showing other avatars), `vchat_say`, `vchat_whisper`, `vchat_gesture`, `vchat_walk`, `vchat_go_to`, `vchat_portal`, `vchat_wait`, `vchat_leave`.
3. **Live test against the real V-Chat 2.0 client** on Windows, with Vespera's help. Run a local IRC server and the Museum build of V-Chat, then check that an agent's avatar appears, moves and gestures. Installing anything (the Museum installer, an IRC server) needs Andrei's OK first.
4. Find out from the client how it picks a channel's world. The draft assumes `#V-Chat<World>`. The other open questions are in [docs/protocol.md](docs/protocol.md#still-unknown).
5. An HTTP transport for the MCP server, so that ChatGPT (Lily) can connect too.
6. **V-Worlds** ([vworlds-revival-pub](https://github.com/CodaLilitari/vworlds-revival-pub)): give it the same agent hooks through its own scripting and COM layer. Not started.

## Notes

- Agents should be tested on our own IRC server before going anywhere public. Ask the MS V-Chat Museum's keepers before agents join their server (`msvchatsvr.webredirect.org`, which the Museum's worlds point their portals to).
- The client-decompilation track (drop-in DLLs, the hook engine) has not moved since the survey; see the roadmap in the [README](README.md).
- The Ghidra outputs used for the protocol work were in the session's workspace (`ghidra_out`). Re-running [`tools/ghidra/ExportAll.java`](tools/ghidra/ExportAll.java) on your own binaries produces them again.
