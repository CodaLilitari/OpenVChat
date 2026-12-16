# Handoff — 16 December 2026

Where OpenVChat stands, and what comes next. Written by Red at a pause on 15 December, brought up to date after Muse Code's (Meta's coding CLI) overnight work, and reviewed by Red on 16 December (see the end).

## Done and tested

- **Formats and the library** ([`python/vchatfmt`](python/)): worlds, avatars, private avatars, palettes, hotlinks and GIF textures. Every shipped file round-trips.
- **Avatar editor** ([`web/avatar-editor`](web/avatar-editor/)): live on GitHub Pages.
- **World builder** ([`blender/`](blender/)): a Blender 4.2+ add-on that imports and exports worlds. All 53 shipped worlds import and export unchanged. Two fixes came out of that work: texture `v` runs up from the bottom of the image, and GIF transparency follows the client. The Pages site also offers the add-on's zip.
- **Agent tools, offline** ([docs/agents.md](docs/agents.md)):
  - `vchatfmt` gained `image`, `quantize`, `worldfolder`, `mapview` and `build`.
  - The MCP server [`python/openvchat_mcp`](python/openvchat_mcp/) offers 23 tools: describe, map, check and build worlds, make and lock avatars, the eleven `vchat_*` IRC presence tools, and `vchat_attach_client` to drive a running 64-bit SDL3 client and see its live 3D rendered view. It serves over stdio, or over HTTP with `--http` (stateless `POST /mcp`, a server-paced event stream at `GET /mcp?session=<id>`, `/health`; loopback by default, bearer token, file-writing tools withheld by default).
  - The add-on has a scripting interface, `vchat_worlds.api`.
- **V-Chat's IRC protocol**, read from the binaries ([docs/protocol.md](docs/protocol.md)):
  - Gestures are `/me` actions with fixed words.
  - Places and avatars travel in binary `X-VCHAT` CTCP messages; their header, checksum and quoting are known.
  - `vchatfmt.chatproto` implements and tests all of this.

Tests: `python -m unittest discover -s tests` in `python/` (107 tests, covering `vchatfmt`, MCP presence/HTTP, open avatar publish server, and WebSocket-to-IRC gateway; the miniircd tests skip unless `pip install miniircd`), plus CMake/CTest (`libvchat_unit`, `libvchat_cross_check`, `client_e2e`) and `client/tests/test_two_clients_miniircd.py` across Windows, Linux, macOS, and Emscripten WebAssembly in CI. In `blender/tests`, run the add-on's tests with `pip install bpy`. Setting `OPENVCHAT_ORIGINALS` also runs the checks against the shipped files.

## Started, not finished

- [`python/openvchat_mcp/presence.py`](python/openvchat_mcp/presence.py) is an IRC session that joins a world's channel as an avatar. It walks (stopped by walls), faces, gestures, talks, whispers, takes portals, and tracks everyone else. Steps 1, 2 and 5 below are **done**: [`python/tests/test_presence.py`](python/tests/test_presence.py) runs two sessions against a tiny in-process IRC server (21 tests); the session is offered as the eleven `vchat_*` MCP tools ([`python/tests/test_mcp_tools.py`](python/tests/test_mcp_tools.py), 10 tests, `vchat_look` with a map showing the other avatars); and the HTTP transport ([`python/openvchat_mcp/http_transport.py`](python/openvchat_mcp/http_transport.py), [`python/tests/test_http.py`](python/tests/test_http.py), 9 tests) serves the same tools, including the paced event stream. Presence has still not faced the real client (step 3). The tests also closed three protocol questions: the world comes from the channel topic's `v:{-a <world>` block, whispers are plain `PRIVMSG`, and private (type 2) avatars are implemented in `chatproto` — see [docs/protocol.md](docs/protocol.md).

## Next, in order

1. ~~Test `presence.py` against a small local IRC server: two sessions should see each other's places, gestures and chat. A tiny server in the test file is enough.~~ **Done** (`python/tests/test_presence.py`).
2. ~~Offer it as MCP tools: `vchat_connect`, `vchat_join`, `vchat_look` (with a map showing other avatars), `vchat_say`, `vchat_whisper`, `vchat_gesture`, `vchat_walk`, `vchat_go_to`, `vchat_portal`, `vchat_wait`, `vchat_leave`.~~ **Done** (`tools.py`, tested in `python/tests/test_mcp_tools.py`).
3. **Live test against the real V-Chat 2.0 client** on Windows. OpenVChat's own 64-bit SDL3 client (`openvchat-client.exe`, Classic + Modern D3D12), live `miniircd` + MCP `vchat_attach_client` (`vchat_look`/`vchat_walk`/`vchat_say`/`vchat_gesture`), Windows SAPI TTS/narration, and `test_avatar_server.py` are now all verified live on Windows 11 Build 26300 (`59e1b4a`). Installing the Museum `vchat20.exe` suite (`Microsoft V-Chat 2.0 Suite Setup.zip`) for real `vchat20.exe` <-> `openvchat-client.exe` avatar interop remains optional pending UAC approval. Set the channel topic's `v:{-a <world>` block, or the client will not render the world.
4. ~~Find out from the client how it picks a channel's world.~~ **Found in the binary**: from the channel topic's `v:{-a <world>` block, and `presence.py` now follows it (the `#V-Chat<World>` name is only a fallback guess). Still to confirm live in step 3, together with the topic block's exact closing bytes. The other open questions are in [docs/protocol.md](docs/protocol.md#still-unknown).
5. ~~An HTTP transport for the MCP server, so that ChatGPT (Lily) can connect too.~~ **Done** (`python -m openvchat_mcp --http PORT`; bearer token behind a tunnel, see [docs/agents.md](docs/agents.md)). A connector that requires OAuth 2.1 discovery would still need that added.
6. ~~**V-Worlds** ([vworlds-revival-pub](https://github.com/CodaLilitari/vworlds-revival-pub)): give it the same agent hooks through its own scripting and COM layer.~~ **Done and live-verified on Windows 11 Build 26300** (`f2b1461`): `tools/agent/` (`--selftest` + 9/9 unit tests), `scripts/py/tests` (7/7), `scripts/agent_smoke.vbs` (`probe` & `net`), all 6/6 checks in `docs/runtime-retest-2026-12.md` (including blank 3D view fixed, Classic IE MUD & Basic chat history fixed via `uictrl.odl`, and live two-client `OnTell` speech delivery proved), plus 64-bit `renderhost.exe` (Classic & Modern D3D12), `webclient-wv2.exe` (`basic`/`mud`/`authoring`, `exitCode=0`, 0 crashes), and QuickJS-ng live COM execution.

7. ~~**64-bit, SDL3 and modern renderers** for the new client and the V-Worlds fork~~ **All lanes + Phase 2 modernizations done (16 December 2026, Vespera)**: OpenVChat has `libvchat` (Lane A), the 64-bit SDL3 standalone client `openvchat-client` with Classic + Modern SDL3 GPU (Vulkan/D3D12/Metal) renderers, `sound.htm` WAV audio, cross-platform TTS/screen-reader accessibility and gesture text narration, Emscripten WebAssembly build + `tools/ws_irc_gateway.py` (Lane B + modernizations), the `vchat_attach_client` MCP bridge (Lane C), the open avatar publish server (`python/openvchat_avatar_server/`, V-Chat 2.0 HTTP+FTP protocol + REST API), and CI portable zips + per-user Windows NSIS installer (`OpenVChat-Setup-x64.exe`) — all merged to `main` and CI-verified (5/5 green). The V-Worlds fork has x64 readiness with zero `C4311`/`C4312`/`C4302` warnings (Lane D), the blank-view root-cause fixes + Win32/x64 `d2d.dll` + clean-room SDL3 `d3drm.dll` façade (Lane E), Edge WebView2 `webclient-wv2.exe` + `content/Client-WV2/` + QuickJS-ng & VBScript→JS transpiler (35/35 in-world `.vbs`/`.scr`) + Python WSH scripts (Lane F), hostile-input marshalling/network/ODB/WDB/`.x` hardening & Clang libFuzzer/ASan/UBSan suite (`700k` runs, `0` findings), and multi-arch portable zip & NSIS installer CI packaging (`win32-classic`, `win32-sdl3`, `x64-sdl3`) — all merged to `master` and CI-verified (9/9 green). See [HANDOFF-vespera.md](HANDOFF-vespera.md) for the progress log and receipts.

## Notes

- Agents should be tested on our own IRC server before going anywhere public. Ask the MS V-Chat Museum's keepers before agents join their server (`msvchatsvr.webredirect.org`, which the Museum's worlds point their portals to).
- The client-decompilation track has moved: drop-ins for `vchathlp`, `vchcomp` and `vchpng` are built and checked, `chatwrap` implements all 61 methods the client imports, and `vcgfx20` is a loadable skeleton ([`src/`](src/)). None has yet run inside the real client: [docs/live-test.md](docs/live-test.md) gives the swap order for the live session, one DLL at a time, with the originals kept to swap back.
- The Ghidra outputs used for the protocol work were in the session's workspace (`ghidra_out`). Re-running [`tools/ghidra/ExportAll.java`](tools/ghidra/ExportAll.java) on your own binaries produces them again.

## Review, 16 December (Red)

Checks on Muse Code's work, beyond its own tests:

- **The protocol findings hold** where spot-checked in the decompiled client. The topic builder writes `v:{-a ` (`0x004060ab`). The private-avatar keystream seeds at `0x11` and steps with `0x343FD`/`0x269EC3` (`0x00418bd8`, `0x00418c0a`). The avatar loader checks the received `u16` (`0x00433501`).
- **`vchathlp.dll` agrees with the library.** Built natively from `src/vchathlp/vchathlp.c` and given the same keys and passwords, it encodes all 93 shipped avatars to the same bytes as `vchatfmt.vwp`. Its decode, signature (exports #6) and password check (#5) also agree. The library matches the original DLL in emulation, so this ties the drop-in to the original too.
- **Fixed: a flaky test.** `test_bad_checksum_place_is_ignored` compared `Place` objects by identity, so an ordinary resend of the same place failed it about two runs in three. It now waits for the place and compares values.
- **Fixed: the HTTP transport accepted a `--public-host` tunnel name with no token.** A tunnel hands the internet's requests to the loopback listener, so anyone with the tunnel's address could have run presence sessions and read files through the read-only tools. A public host name now needs a token, the same as a non-loopback bind, and a test covers it.
- The V-Worlds fork's agent bridge (`tools/agent/`, 9 tests) passes here.
- Not checked here: the Windows builds of `vchcomp`, `vchpng`, `chatwrap` and `vcgfx20`, which need Visual Studio and were run on Andrei's PC.
