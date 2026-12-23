# Handoff — 23 December 2026

Where OpenVChat stands, and what comes next. Written by Red on 15 December, kept up by Muse Code and Vespera, reviewed by Red on 16 and 21 December, and joined by Coda's work of 19 December (see the end). [HANDOFF-vespera.md](HANDOFF-vespera.md) is Vespera's log.

## Done and tested

- **Formats and the library** ([`python/vchatfmt`](python/)): worlds, avatars, private avatars, palettes, hotlinks and GIF textures. Every shipped file round-trips.
- **Avatar editor** ([`web/avatar-editor`](web/avatar-editor/)): live on GitHub Pages.
- **World builder** ([`blender/`](blender/)): a Blender 4.2+ add-on that imports and exports worlds. All 53 shipped worlds import and export unchanged. Two fixes came out of that work: texture `v` runs up from the bottom of the image, and GIF transparency follows the client. The Pages site also offers the add-on's zip.
- **Agent tools, offline** ([docs/agents.md](docs/agents.md)):
  - `vchatfmt` gained `image`, `quantize`, `worldfolder`, `mapview` and `build`.
  - The MCP server [`python/openvchat_mcp`](python/openvchat_mcp/) offers 30 tools: describe, map, check and build worlds, make and lock avatars, and sixteen `vchat_*` tools to be in a world over IRC or to drive a running 64-bit SDL3 client and see its live 3D view. It serves over stdio, or over HTTP with `--http` (stateless `POST /mcp`, a server-paced event stream at `GET /mcp?session=<id>`, `/health`; loopback by default, bearer token, file-writing tools withheld by default).
  - The add-on has a scripting interface, `vchat_worlds.api`.
- **V-Chat's IRC protocol**, read from the binaries ([docs/protocol.md](docs/protocol.md)):
  - Gestures are `/me` actions with fixed words.
  - Places and avatars travel in binary `X-VCHAT` CTCP messages; their header, checksum and quoting are known.
  - `vchatfmt.chatproto` implements and tests all of this.

Tests: `python -m unittest discover -s tests` in `python/` (201 tests, covering `vchatfmt`, Studio and its windows, MCP presence/HTTP, open avatar publish server, WebSocket-to-IRC gateway, letters, hostile files and packaging; the miniircd tests skip unless `pip install miniircd`, those of Studio's windows without Tk or a display), plus CMake/CTest (`libvchat_unit`, `libvchat_cross_check`, `client_e2e`, `client_ui`, `classic_ui`, `classic_ui_scaled`), `client/tests/test_client_network.py` (37 tests against the real program), `client/tests/test_two_clients_miniircd.py`, `client/tests/test_classic_chat.py` and `client/tests/test_package.py` on Windows, Linux and macOS in CI, and `client/tests/test_web_client.py` (4 tests of the browser version in Chrome). In `blender/tests`, run the add-on's tests with `pip install bpy`. Setting `OPENVCHAT_ORIGINALS` also runs the checks against the shipped files.

## Presence sessions

- [`python/openvchat_mcp/presence.py`](python/openvchat_mcp/presence.py) is an IRC session that joins a world's channel as an avatar. It walks (stopped by walls), faces, gestures, talks, whispers, takes portals, and tracks everyone else. Steps 1, 2, 3, 4 and 5 below are **done**: [`python/tests/test_presence.py`](python/tests/test_presence.py) runs two sessions against a tiny in-process IRC server (35 tests); the session is offered as `vchat_*` MCP tools ([`python/tests/test_mcp_tools.py`](python/tests/test_mcp_tools.py), 10 tests, `vchat_look` with a map showing the other avatars); the HTTP transport ([`python/openvchat_mcp/http_transport.py`](python/openvchat_mcp/http_transport.py), [`python/tests/test_http.py`](python/tests/test_http.py), 9 tests) serves the same tools, including the paced event stream; and bidirectional 3D interop is now live-verified against stock 1998 `vchat20.exe` on Windows 11 Build 26300 (step 3 below). The tests also closed three protocol questions: the world comes from the channel topic's `v:{-a <url|world>}` block, whispers are plain `PRIVMSG`, and private (type 2) avatars are implemented in `chatproto` — see [docs/protocol.md](docs/protocol.md).

## Next, in order

1. ~~Test `presence.py` against a small local IRC server: two sessions should see each other's places, gestures and chat. A tiny server in the test file is enough.~~ **Done** (`python/tests/test_presence.py`).
2. ~~Offer it as MCP tools: `vchat_connect`, `vchat_join`, `vchat_look` (with a map showing other avatars), `vchat_say`, `vchat_whisper`, `vchat_gesture`, `vchat_walk`, `vchat_go_to`, `vchat_portal`, `vchat_wait`, `vchat_leave`.~~ **Done** (`tools.py`, tested in `python/tests/test_mcp_tools.py`).
3. ~~**Live test against the real V-Chat 2.0 client** on Windows.~~ **Done and live-verified on Windows 11 Build 26300** (16 December 2026, Vespera + Andrei): installed `Microsoft V-Chat 2.0 Suite` (`vchat20.exe` 2.0.0.220) and ran full bidirectional 3D interop between stock 1998 `vchat20.exe` (`VChatStock`, `CLUCK.PNG`) and 64-bit SDL3 `openvchat-client.exe` (`VesperaOVC`, `Duggan.png`, Modern `SDL3 GPU: direct3d12`) over local `miniircd 2.3`. Verified live: `VesperaOVC`'s `Duggan.png` avatar (not `default.png`) rendered in `vchat20.exe`'s 3D Lobby, moved across the room, turned, and waved; `openvchat-client.exe` decoded `vchat20.exe`'s live `X-VCHAT` packets and rendered `CLUCK.PNG` in 3D Direct3D 12; chat, whispers, and `/me waves` worked both ways with 0 crashes. See [docs/live-test.md](docs/live-test.md) and [docs/protocol.md](docs/protocol.md).
4. ~~Find out from the client how it picks a channel's world.~~ **Found in the binary and live-verified against `vchat20.exe`**: from the channel topic's `v:{-a <url>}` (or `v:{-a <world>}`) block, looked up in `Worlds\artwork.map`; both `presence.py` and `libvchat` now parse both `world.adf` URLs and short world names, with live-captured 1998 `vchat20.exe` wire regression tests. See [docs/protocol.md](docs/protocol.md).
5. ~~An HTTP transport for the MCP server, so that ChatGPT (Lily) can connect too.~~ **Done** (`python -m openvchat_mcp --http PORT`; bearer token behind a tunnel, see [docs/agents.md](docs/agents.md)). A connector that requires OAuth 2.1 discovery would still need that added.
6. ~~**V-Worlds** ([vworlds-revival-pub](https://github.com/CodaLilitari/vworlds-revival-pub)): give it the same agent hooks through its own scripting and COM layer.~~ **Done and live-verified on Windows 11 Build 26300** (`f2b1461`): `tools/agent/` (`--selftest` + 9/9 unit tests), `scripts/py/tests` (7/7), `scripts/agent_smoke.vbs` (`probe` & `net`), all 6/6 checks in `docs/runtime-retest-2026-12.md` (including blank 3D view fixed, Classic IE MUD & Basic chat history fixed via `uictrl.odl`, and live two-client `OnTell` speech delivery proved), plus 64-bit `renderhost.exe` (classic and modern mode), `webclient-wv2.exe` (`basic`/`mud`/`authoring`, `exitCode=0`, 0 crashes), and QuickJS-ng live COM execution.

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

## Review, 21 December (Red)

Everything up to v0.2.0 was read, run and attacked, mostly Vespera's client, avatar server, gateway and tour guide. The features are real: worlds, both renderers, sound, chat, portals and the agent port do what the log says. What was wrong is fixed on `main`, with a test for each:

- **The downloads did not start for many people.** Windows needed the Visual C++ runtime, Linux glibc 2.43 and OpenSSL 3, the Mac Homebrew's OpenSSL 4. CI and releases now share [one build](.github/actions/client-package/action.yml) that links everything in, and `tools/package_release.py` refuses a program that needs more than a fresh computer has. v0.2.0 has this problem; v0.3.0 is the first without it.
- **TLS accepted any certificate**, and sent the server password to whoever answered. It now checks the certificate and the name first; a server's own certificate can be pinned.
- **Web pages could drive the client.** Any page the user had open could post to the agent port, or chat through the WebSocket gateway. Both now refuse other pages.
- **Agents could not type Cyrillic or emoji**: `\uXXXX` arrived as letters and digits. Long lines were cut in the middle of a letter, and a line break in a message could become another IRC command.
- **The window froze** while connecting and when many people arrived at once. The network has a thread of its own now.
- **Hostile files** could crash the client or take all memory: nested frames, picture sizes, vertex numbers, chunk lengths. The readers have limits, in C++ and in Python.
- **The avatar server** let anyone replace a publisher's avatar, and its FTP would connect to third parties. Two tour guides in one room answered each other forever.
- Notices for SDL, Dear ImGui, zlib and OpenSSL were missing from the downloads.

Checked here on Linux with thread, address and undefined-behaviour sanitizers, and by CI on Windows, Linux, macOS and WebAssembly (29 network tests on the first three). **Not yet done: the new client by hand on Windows**, in particular next to the original V-Chat 2.0 again, since the code that talks to it was rewritten.

The four Phase 2 drop-ins still wait for their swap test inside `vchat20.exe` ([docs/live-test.md](docs/live-test.md)).

## Languages and emoji, 21 December (Red)

Andrei asked for emoji and Cyrillic. Both work in the client, its browser version, the agent tools, the Blender add-on, the avatar editor and the avatar server. For users it is in [client/README.md](client/README.md#languages-and-emoji); for those who work on it:

- **Letters** have one set of rules, in C++ ([`letters.cpp`](libvchat/src/letters.cpp)) and Python ([`letters.py`](python/vchatfmt/letters.py)), and one list of examples that both are tested with ([`letters.txt`](libvchat/tests/letters.txt)). Change all three together. The hard part is telling Windows-1251 from Windows-1252, since no file or message says which it is.
- **Emoji** are packed: in the client's window each is one private letter from U+34000 on, however many Unicode makes it of, so that the font, the cursor and a click treat it as one ([`emoji.hpp`](client/src/emoji.hpp)). Nothing outside the window ever sees those. For a new Unicode version run [`tools/build_emoji.py`](tools/build_emoji.py).
- **Fonts** are the computer's own, found when a letter is missing ([`fonts.cpp`](client/src/fonts.cpp)). The browser version draws letters on a canvas, as pages cannot read fonts.
- **The browser version** had never been tried: its chat was below the edge of the page, letters came twice, and a file that could not be read stopped it. CI now uses it in Chrome.
- **`vchathlp.dll` agrees** about passwords like "пароль" and "Щёлочь№1": in emulation it writes the same bytes from CP1251, and opens our files.

The V-Worlds fork got languages and emoji on the same day, with code of its own; its [docs/languages.md](https://github.com/CodaLilitari/vworlds-revival-pub/blob/master/docs/languages.md) describes them.

Known limits: Hebrew and Arabic run from left to right, Hindi's letters are not joined, and speech needs a voice for the language on the computer.

Not yet done by hand: any of this on Windows or a Mac (CI runs the tests there and keeps pictures of the window, `window-pictures-*`), and a chat in Russian with the original `vchat20.exe` on a Russian Windows, which would settle whether it shows and sends CP1251 as expected.

## Releases, 22 and 23 December (Red)

- **A new tag `v*` builds a release's files and adds them to it**, in all three repositories. The tag can be pushed, or made on GitHub's page for a new release. The text comes from `docs/releases/<tag>.md`, and there is no release without one. `gh workflow run release.yml` (in the fork `build-release.yml`) builds the same packages without publishing them.
- **After a release, try it:** `gh workflow run try-release.yml -f tag=v0.4.0`, or **Try a release** under Actions. It checks the checksums, and uses what people download on fresh machines.
- **The V-Worlds fork** had setup programs that never worked for a normal user, a new 3D library that drew no names and could crash when people came and went, and a server that hung after a world had emptied about thirty times or let nobody in any more after about 150 quick callers. All of that is fixed for its v0.10.0; its `FORK.md` has the details.
- **OpenVChat v0.3.0 and V-Worlds v0.10.0 were published on 22 December.** Then every download was fetched from its release page and used on fresh machines: V-Worlds' six on Windows Server 2022 and 2025 (the base of Windows 11), installed and tried by the live test; OpenVChat's on both of these, Ubuntu 22.04 and 24.04, Debian 12 and in Chrome.
- **OpenVChat v0.4.0 and V-Worlds v0.11.0 followed on 23 December**, with Coda's work (see the end), and so did the first releases of [OpenVWorlds](https://github.com/CodaLilitari/OpenVWorlds): v0.1.0, and an hour later v0.1.1, whose Lab also starts for somebody with a Cyrillic account name on an English Windows. All files of v0.4.0, v0.11.0 and v0.1.1 were tried the same way, OpenVChat's on a Mac as well. That day GitHub had no Mac for a quarter of an hour and gave up on that part of the build, so the page stood there without files for 23 minutes. The Mac's file joins a release by itself now, whenever it is ready.
- **The working files on Andrei's PC** (Microsoft's originals, test builds, reports) are in `D:\OpenVChat-work`. They used to be in `Downloads`.

## Coda's work of 19 December, merged on the 23rd (Red)

Coda had built a good deal on Andrei's PC that was in no repository. It is on `main` now, under her name: her commits (`68a6c5d`, `7f6681f`, `7a38685`, `405b5bf`) have it as it was in her folder, and the merges say what was adapted. She worked from `cdcf270`, before the network, letters and emoji were rewritten.

**What came in**

- **The Classic window** ([`ui_classic.cpp`](client/src/ui_classic.cpp), [`classic_layout.hpp`](client/src/classic_layout.hpp), [`classic_art.cpp`](client/src/classic_art.cpp)), for people in [docs/classic-controls.md](docs/classic-controls.md). She measured it against the running 2.0.0.220 in Wine: at 884 × 681 both have a transcript of 78 pixels and a view of 659 × 484. The toolbar's pictures come from the user's own `vchat20.exe`, if it is that build. It now has emoji, every language and any scaling as well.
- **OpenVChat Studio** ([docs/studio.md](docs/studio.md)): rooms from a floor plan or in 3D, and avatars down to the pixel. Names may be in any language, in Studio and for your own avatars in the client.
- **Asset Setup** no longer freezes or loses its error messages while it imports.
- **Packages.** One folder is put together by [`tools/package_release.py`](tools/package_release.py); the zip and the Windows installer both have exactly that. On Windows, Studio and Asset Setup are programs of their own, made with PyInstaller. Moon Hall comes along, and the client offers a visit there when it finds no V-Chat files. The uninstaller compares each file with what was installed, and leaves what was changed.

**What stayed out, because `main` had it already:** her connecting in the background and checking of certificates, with their two tests, and the separate OpenSSL DLLs. OpenSSL is linked into the client since v0.3.0.

**Found on the way:** worlds made by Studio, the agents' tools or the Blender add-on had a palette from their textures only, so surfaces in a plain color came out in the nearest one there was, in Classic and in the original. Their colors are in the palette now. A portal could say that the connection had ended when it had just arrived, now and then (also in v0.3.0). And on a Mac, the Classic window waited for Cmd where its menus say Ctrl.

**How far it is tested.** Coda had the original 2.0.0.220 and her client talk, wave and whisper both ways, on plain IRC in Wine, with a third person who saw no whispers. CI uses the merged window on Windows, Linux and macOS, talks through it, installs the package, updates and removes it. The Windows programs that it made were also looked at in Wine: the first start, Moon Hall in the Classic window, and Studio. **Not yet done by hand:** the Classic window next to the original on real Windows, and the installer's own pages.

**Where Classic still differs from the original:** how letters are drawn, the framing of the camera by a little, scrollbars, and dialogs that are its own. There is no list of the server's rooms, only of those visited.
