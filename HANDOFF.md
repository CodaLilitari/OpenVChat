# Handoff — 19 December 2026

## Windows Inlet

In Classic use Alt+V, M for Message of the Day and Alt+A, P for Change
Profile. Check the server response after requesting a nickname. A rejected
rename leaves the original name in place. The changed portrait uses local
art. The profile window does not manage server accounts. Custom Avatar
remains a separate missing command. At initial login, 433 and 436 can
try up to three distinct suffixes, reserving space before truncation.
Invalid or rate-limited names stop. See the registration regression test
for a name that already fills all 30 bytes.

In Studio select a frame in Avatar, then use the arrows to change poses.
Try in Classic opens a local preview with a temporary copy of the current
strip. On a slow drive, allow time for extraction and cleanup of the frozen
application. The Studio source entry point remains available.

## Windows Grove

Classic now shows keyboard cues on its menu bar and restores keyboard
navigation through submenus. Compare the original V-Chat 2.0.0.220
Avatar and View menus with the local Grove captures. Test Alt+V, F, L
for a larger transcript and Alt+A, G, H to send a single Shrug.
Stock Custom Avatar and Change Profile entries remain absent.
See [the guide](docs/classic-controls.md) for current shortcuts.

## Windows Fjord

In Studio's 3D view, right-drag now orbits the selected object while
keeping its projected center steady. Escape deselects on the canvas.
Fit returns to the whole room. The Moon Hall zoom, orbit, tilt, lift,
undo, redo and reopen checks use the same project as the Estuary control.
The client executable and Classic layout are unchanged from Estuary.

## Windows Estuary

In Classic, F6 focuses chat history and returns to the draft. Use Ctrl+Page Up
or Ctrl+Page Down while composing. A new arrival holds the reading position
when the user is above the bottom. The continuation margin matches the stock
client in the 884 × 681 guest capture. Line breaks, scrollbar styling and
clipping still differ. The paired stock session ran in isolated Wine.

In Studio, choose Keep edits to carry hand-painted pixels to a different
costume. Save the project to keep that protection. Old editors discard the
flags if they save over it. Exporting the PNG leaves the project unsaved.
The separate controls and Studio guides describe these workflows.

## Windows Delta

Drag the divider below the transcript to change its height. Double-click
to restore the default. At 884 × 681 under Wine, Classic and Microsoft
V-Chat 2.0.0.220 both measured 78 pixels for the transcript and 659 × 484
for the viewport. The native Windows default is still 97 pixels. Keep the
[controls guide](docs/classic-controls.md) with the package. Text rendering,
camera framing, scrollbars and selection still differ. Public chat, waves
and private messages worked in both directions under Wine at both scales.

[Studio](docs/studio.md) can paint or erase pixels in an individual pose.
In the Vesper example, click Wave B and Paint pose. The test changed 269
pixels and preserved the other 19 frames and the palette. Classic maps
the pink heart to warm gray in Moon Hall. Each peer needed the PNG.
The setup, upgrade from Cove and uninstall checks used disposable Wine
environments. Native Windows installation remains open.

## Windows Cove

Select a member and click the crossed-out speech bubble or use Alt+M then I.
[Ignore](docs/classic-controls.md) now works in Classic and Modern. The
original 2.0.0.220 client and the final build exchanged public messages,
whispers and waves over isolated plain IRC under Wine. The third observer
received no whispers. Font metrics, transcript height and camera framing
still differ. Stock pairing under native Windows remains open.

Under Wine, Modern prefers Vulkan when no SDL driver was specified. A forced
Direct3D 12 driver can still fault there. Native Windows kept automatic
selection and used Direct3D 12 here. The final OpenSSL and plain suites
passed 6/6 and 5/5 respectively. Python ran 134 tests with one skip. The
original DLL test passed separately. Silent Wine setup and upgrades passed.
Native wizard behavior remains unverified.

[Studio](docs/studio.md) saves editable twenty-pose projects. Apply or revert
pending costume changes before export. Undo restores the swatches and accessory.
A reopened project exported an identical PNG and two receivers displayed the
changed gesture with a local copy of the strip.

## Windows Beacon

The running Microsoft V-Chat 2.0.0.220 toolbar and command names identified
a mismatch with Harbor. The four compose buttons now follow the original
order of Say, Think, Emote and Whisper. **Think is public.** Think and
Emote disable during a whisper. Show Spectators filters the roster without
changing the total. Member Profile shows only information available locally.
In Beacon, Ignore and Cancel Connect were disabled. Help
opens the current help sheet. See [Classic controls](docs/classic-controls.md).

The fourth button sent a whisper to the stock application and received a
private reply over isolated plain IRC in Wine. A third peer saw neither
private message. Native 100% and 150% checks covered keyboard commands,
button edges and recipient selection. TLS-on and TLS-off tests passed 6/6
and 5/5. The Python suite passed 132 tests. Both Lobby variants passed the
packaged two-client test. Isolated silent Wine installation covered clean
setup, upgrade from Harbor, reinstall, removal and user edits.

## Windows Harbor

Classic Ctrl+R opens Enter or Create Room with a focused, blank name and
recent rooms. Use Up or Down to recall a room. Invalid names leave the
active room alone. The Room menu accepts the original Alt+R mnemonics.
See the [Classic guide](docs/classic-controls.md). The reference was dialog
251 of Microsoft V-Chat 2.0.0.220. The original password area now identifies
the connected server. Room passwords and exact Win32 control styling remain
open.

The Release client passed six TLS-enabled tests with original assets and
the no-TLS build passed five. Separate live UI checks covered normal and
150% scale. In isolated Wine on local plain IRC, the saved stock client
and Classic exchanged chat, waves and whispers in both directions. A third
observer received public traffic and neither whisper. Both the original and
generated Lobby passed the two-client test with the packaged executable.
These results do not establish native Windows stock interoperability.
Studio and Asset Setup retained their previous binaries.

## Windows Workshop

The new Classic status bar measures the member count with the active font.
At 884 × 681 it keeps the Windows split and gives the count 12 more pixels
with Wine's wider fallback. The saved Microsoft V-Chat 2.0.0.220 GUI and this
Release client exchanged Ctrl+W whispers in both directions in isolated Wine.
The third client saw the public greetings and neither private string.
This resolves the reverse-direction question in the Preview notes below.
Native side-by-side testing, dialog fidelity and remaining menu actions are open.

Modern now samples within each avatar frame and accounts for transparency
when smoothing the edges. The packaged receiving client showed Kestrel's
two distinct wave poses and returned to standing. For this local test, both
clients needed the avatar strip in Shared/Avatars. Automatic distribution
of new artwork is still outside that workflow.

Local Windows results include all six OpenSSL-enabled and five disabled
CTest cases, 132 Python tests, original-world rendering and two-client
loopback. Silent install, reinstall and removal were exercised in a fresh
Wine prefix. Native Windows setup and hosted CI remain unverified. Keep the
stock installation out of packages and the two projects separately licensed.

## Windows Preview

Classic now supports menu access keys and finding a moving member with Ctrl+F. The picker keeps its selection by nickname and checks whether a participant has supplied a position. See the [Classic guide](docs/classic-controls.md). The [Studio guide](docs/studio.md) covers the 3D cutaway, floor plan, shared history, handles, avatar frames and export. Preserve existing worlds by building under a fresh name.

On Windows x64, all six native tests with OpenSSL, all five without it and all 132 Python tests passed using a private fixture of the saved originals. Both native builds rendered 30 worlds in Classic and D3D12. The packaged clients exchanged chat on loopback. The packaged Classic client and Microsoft 2.0.0.220 also exchanged speech and waves in an isolated Wine guest. Stock received a whisper. Retest the reverse whisper and compare dialogs and font metrics on native Windows before claiming parity. The paired local review contains the Sea Glass example, comparison frames, hashes and logs. Native setup and hosted CI were not run.

## Earlier Windows build

Coda continued from `cdcf270`. The SDL3 Classic window now uses the 2.0.0.220 reference layout. See [client controls](client/README.md#classic-window) and [Studio](docs/studio.md). Windows packaging includes the room and avatar tools and Asset Setup as standalone apps. Keep Microsoft assets outside the checkout.

The earlier local Windows x64 run passed six CTests and 128 Python tests with the saved originals. Two Classic tests also ran with OpenSSL disabled. The packaged TLS build passed Classic/Modern two-client loopback with miniircd. The TLS fixture accepted six connections, including rejoining by DNS name and IPv4, and rejected a name mismatch and an untrusted issuer. The Windows root store rejected a temporary self-signed certificate. No public server was contacted.

The [Classic controls](docs/classic-controls.md) now include room history, Ctrl+G/O/R, gesture keys, public actions and separate private drafts. A focused text control previously missed Ctrl+E/T focus. The loopback keyboard test now covers the focus handoff and private-message routing. The Windows client reads the three original bitmap strips only from a matching local file. Keep the vector fallback for other systems. The UI was exercised at 1× and 1.5× and resized to 640 × 480. System-wide display scaling and multiple monitors remain unverified.

The 2.0.0.220 executable exchanged speech and waves in both directions with the packaged x64 client in a disposable Wine 10 environment. Stock displayed OpenVChat's private message. OpenVChat rendered Cluck. The stock window showed trails during movement under Wine. Do not infer native Windows rendering fidelity from that run. Classic still has its own dialogs and text rendering, a visited-room list and a subset of the stock commands. See the local review for captures and exact hashes.

Studio exported Moon Hall and the Tidal Garden freeform example. Both loaded in Classic. Sorrel's 20 visible frames survived PNG reimport. The installer passed silent install, upgrade and uninstall in Wine with edits preserved. Native installer screens, a clean Windows guest and hosted CI remain open. All new work stays local.

## Earlier handoff — 16 December 2026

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

- [`python/openvchat_mcp/presence.py`](python/openvchat_mcp/presence.py) is an IRC session that joins a world's channel as an avatar. It walks (stopped by walls), faces, gestures, talks, whispers, takes portals, and tracks everyone else. Steps 1, 2, 3, 4 and 5 below are **done**: [`python/tests/test_presence.py`](python/tests/test_presence.py) runs two sessions against a tiny in-process IRC server (21 tests); the session is offered as the eleven `vchat_*` MCP tools ([`python/tests/test_mcp_tools.py`](python/tests/test_mcp_tools.py), 10 tests, `vchat_look` with a map showing the other avatars); the HTTP transport ([`python/openvchat_mcp/http_transport.py`](python/openvchat_mcp/http_transport.py), [`python/tests/test_http.py`](python/tests/test_http.py), 9 tests) serves the same tools, including the paced event stream; and bidirectional 3D interop is now live-verified against stock 1998 `vchat20.exe` on Windows 11 Build 26300 (step 3 below). The tests also closed three protocol questions: the world comes from the channel topic's `v:{-a <url|world>}` block, whispers are plain `PRIVMSG`, and private (type 2) avatars are implemented in `chatproto` — see [docs/protocol.md](docs/protocol.md).

## Next, in order

1. ~~Test `presence.py` against a small local IRC server: two sessions should see each other's places, gestures and chat. A tiny server in the test file is enough.~~ **Done** (`python/tests/test_presence.py`).
2. ~~Offer it as MCP tools: `vchat_connect`, `vchat_join`, `vchat_look` (with a map showing other avatars), `vchat_say`, `vchat_whisper`, `vchat_gesture`, `vchat_walk`, `vchat_go_to`, `vchat_portal`, `vchat_wait`, `vchat_leave`.~~ **Done** (`tools.py`, tested in `python/tests/test_mcp_tools.py`).
3. ~~**Live test against the real V-Chat 2.0 client** on Windows.~~ **Done and live-verified on Windows 11 Build 26300** (16 December 2026, Vespera + Andrei): installed `Microsoft V-Chat 2.0 Suite` (`vchat20.exe` 2.0.0.220) and ran full bidirectional 3D interop between stock 1998 `vchat20.exe` (`VChatStock`, `CLUCK.PNG`) and 64-bit SDL3 `openvchat-client.exe` (`VesperaOVC`, `Duggan.png`, Modern `SDL3 GPU: direct3d12`) over local `miniircd 2.3`. Verified live: `VesperaOVC`'s `Duggan.png` avatar (not `default.png`) rendered in `vchat20.exe`'s 3D Lobby, moved across the room, turned, and waved; `openvchat-client.exe` decoded `vchat20.exe`'s live `X-VCHAT` packets and rendered `CLUCK.PNG` in 3D Direct3D 12; chat, whispers, and `/me waves` worked both ways with 0 crashes. See [docs/live-test.md](docs/live-test.md) and [docs/protocol.md](docs/protocol.md).
4. ~~Find out from the client how it picks a channel's world.~~ **Found in the binary and live-verified against `vchat20.exe`**: from the channel topic's `v:{-a <url>}` (or `v:{-a <world>}`) block, looked up in `Worlds\artwork.map`; both `presence.py` and `libvchat` now parse both `world.adf` URLs and short world names, with live-captured 1998 `vchat20.exe` wire regression tests. See [docs/protocol.md](docs/protocol.md).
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
