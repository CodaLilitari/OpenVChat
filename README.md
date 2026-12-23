# OpenVChat

A reverse-engineering and reimplementation project for **Microsoft V-Chat 2.0** (Virtual Worlds Group, Microsoft Research, 1995–2001), in the spirit of [OpenJKDF2](https://github.com/shinyquagsire23/OpenJKDF2) and [OpenOutwars](https://github.com/CodaLilitari/OpenOutwars). It covers the client and its two content tools, Avatar Wizard and V-Chat Author, and documents the file formats they share.

## Download

[Releases](https://github.com/CodaLilitari/OpenVChat/releases) have the client for Windows 10 and newer (a zip, or an installer that needs no administrator), Linux (Ubuntu 22.04, Debian 12 and anything newer) and Macs with Apple silicon (macOS 14 and newer), and a version for browsers. You need your own V-Chat files; the client asks for them the first time. The programs need nothing else installed since v0.3.0. Those of v0.1.0 and v0.2.0 do, and don't start on many computers.

The programs are not signed, so Windows and macOS warn you the first time; [client/README.md](client/README.md#downloads) says what to do.

![OpenVChat's Classic window: menus, toolbar, a conversation in English and Russian above the world, three avatars in an observatory, the members and one's own picture on the right](docs/images/openvchat-classic-window.png)

*The Classic window. The room is our own Starlight Observatory, and the characters are made with Studio.*

## What there is

- **The client** has [two windows](client/README.md#two-windows), and `F2` changes between them. **Classic** looks and works like V-Chat 2.0's own ([its menus and keys](docs/classic-controls.md)). **Modern** has the world all over the window, drawn by the graphics card.
- **[OpenVChat Studio](docs/studio.md)** builds rooms from a floor plan or in 3D, looks into existing worlds, and makes avatars pose by pose. It needs neither Blender nor V-Chat.
- **Moon Hall** is a room made with Studio, for a first walk without any V-Chat files: **Try Moon Hall** in the folder or in the Start menu.
- **Asset Setup** finds and checks your own V-Chat files for all of these.
- For more: a [Blender add-on](blender/) for whole worlds, an [avatar editor in the browser](https://codalilitari.github.io/OpenVChat/avatar-editor/), and [tools for AI agents](docs/agents.md) who want to visit.

The Classic window, Studio and Moon Hall came after v0.3.0 and will be in the next release. Until then: [build the client](client/README.md#build--run), and run `python tools/vchat_studio.pyw`.

## Project status

**The standalone 64-bit SDL3 client (`openvchat-client`), `libvchat`, open avatar publish server, MCP agent hooks, and Blender/web content tools are built, CI-tested across Windows, Linux, macOS, and WebAssembly, and live-verified on Windows 11 Build 26300 — including full bidirectional 3D avatar, movement, gesture, chat, and whisper interoperability with the real 1998 Microsoft `vchat20.exe` (2.0.0.220) client ([docs/live-test.md](docs/live-test.md)). Phase 2 drop-in DLLs for the original 32-bit client (`vchathlp.dll`, `vchcomp.dll`, `vchpng.dll`, `chatwrap.dll`, and the `vcgfx20.dll` skeleton) are in [`src/`](src/) and await drop-in swap testing inside `vchat20.exe`.**

- **Target build:** V-Chat **2.0.0.220** (24 March 1998). The MS V-Chat Museum installer and archive.org item `2.0.0.220-vchat-2-l` both ship it.
- **Reference builds:** 2.0.0.217 (3 February 1998), 2.0.0.172 beta (11 December 1997) and 1.1.0243 (6 March 1997). They are used to tell code from data and to follow functions across versions.
- **Compiler:** Visual C++ 5.0 (linker 5.10), with MFC 4.2 (`MFC42.DLL`) and `MSVCRT.DLL`.
- **Analysis:** Ghidra 12.2 has analyzed the four V-Chat-specific modules: 2,840 functions, not counting import thunks and exception-unwind stubs. It has also analyzed Avatar Wizard 2.0 (301 functions) and V-Chat Author 1.1 (596). The symbol maps are in [`symbols/`](symbols/).
- **Formats:** avatars, private avatars, gestures and worlds are written up in [docs/formats.md](docs/formats.md). The `.wdb` description reads all 53 world files we have to their last byte.
- **Format libraries:** [`python/vchatfmt`](python/) (pure Python) and [`libvchat`](libvchat/) (portable 64-bit C++17) read and write those formats. Every shipped world, avatar, hotlink file and palette round-trips byte for byte through both. Private-avatar `.vwp` encoding matches the original `vchathlp.dll` in emulation.
- **Standalone 64-bit client (`openvchat-client`):** [`client/`](client/) is a 64-bit SDL3 client (Windows, Linux, macOS, and browser WebAssembly via Emscripten) that reads your own V-Chat files, plays `Sounds/sound.htm` WAV graphs, speaks V-Chat's IRC protocol (including TLS with checked certificates on port 6697, and a zero-dependency WebSocket-to-IRC gateway in [`tools/ws_irc_gateway.py`](tools/ws_irc_gateway.py)), chats [in every language, with emoji in colour](client/README.md#languages-and-emoji), also with people whose original V-Chat writes in Windows-1252 or Windows-1251, offers cross-platform TTS, screen-reader transcript, high-contrast/scaling UI and text gesture narration, and renders worlds with either a **Classic** backend (nearest sampling, `world.pal`, `.wdb` drawing qualities) or a **Modern** SDL3 GPU backend (Vulkan, Direct3D 12, Metal, MSAA, linear filtering, High-DPI, optional 32-bit HD PNG texture/avatar packs). CI builds portable zips for Windows, Linux, macOS, and WebAssembly plus a per-user Windows NSIS installer (`OpenVChat-Setup-x64.exe`).
- **Open avatar publish server:** [`python/openvchat_avatar_server/`](python/openvchat_avatar_server/) speaks V-Chat 2.0's exact HTTP+FTP avatar publishing handshake (`Result=0..12`, LCG cookie/signature, E-hex encoding, `avatars.lst` catalog, staging/moderation, and `.png`/`.vwp` validation) alongside a modern `POST /api/publish` REST endpoint, replacing Microsoft's retired publish servers.
- **World builders:** a [Blender add-on](blender/) opens V-Chat worlds and makes new ones. All 53 shipped worlds come back unchanged when imported and exported again. [Studio](docs/studio.md) makes rooms out of simple shapes, without Blender.
- **For AI agents:** an [MCP server](docs/agents.md) (30 tools) lets agents describe, map, check and build worlds (including domes, spheres, pyramids, rings, arches, lights, procedural textures and WAV soundscapes), generate 20-frame expressive avatars (`make_character_avatar`), join worlds over IRC, and attach directly to a running 64-bit SDL3 client (`vchat_attach_client`, `vchat_set_renderer`, `vchat_load_world`, `vchat_camera`, `vchat_screenshot`) to drive it and see what it renders in 3D. See [`examples/build_starlight_observatory.py`](examples/build_starlight_observatory.py) for an end-to-end agent-built world and avatar. V-Chat's own IRC messages for places, avatars and gestures are decoded ([docs/protocol.md](docs/protocol.md)). [HANDOFF.md](HANDOFF.md) says where things stand.

Nobody else has published a V-Chat decompilation, reimplementation or symbol map as of 15 December 2026. GitHub and the web were searched; see [docs/sources.md](docs/sources.md).

## Screenshots

Captured live on Windows 11 Build `26300` against the MS V-Chat Museum `Lobby` world over local `miniircd`:

| 64-bit `openvchat-client` — Modern (`SDL3 GPU: direct3d12`) | 64-bit `openvchat-client` — Classic (nearest-neighbor + `world.pal`) |
| --- | --- |
| ![OpenVChat Modern Direct3D 12 renderer in Lobby](docs/images/openvchat-lobby-modern-d3d12.png) | ![OpenVChat Classic renderer in Lobby](docs/images/openvchat-lobby-classic.png) |

| Stock 1998 `vchat20.exe` seeing OpenVChat's `Duggan.png` walk & wave | 64-bit `openvchat-client` (D3D12) seeing 1998 `vchat20.exe`'s `CLUCK.PNG` |
| --- | --- |
| ![Stock 1998 Microsoft V-Chat 2.0 seeing OpenVChat's Duggan avatar waving with live chat and whisper](docs/images/vchat20-interop-duggan-wave.png) | ![64-bit OpenVChat Direct3D 12 client seeing stock 1998 vchat20.exe Cluck avatar in Lobby](docs/images/openvchat-interop-sees-vchat20.png) |

| Agent-built `StarlightObservatory` + `Vespera.png` (Modern renderer) | Agent-built `StarlightObservatory` + `Vespera.png` (Classic renderer) |
| --- | --- |
| ![Agent-built Starlight Observatory Modern render with Vespera avatar waving](docs/images/starlight-observatory-modern.png) | ![Agent-built Starlight Observatory Classic render with Vespera avatar waving](docs/images/starlight-observatory-classic.png) |

> *Note: The Lobby and `vchat20.exe` screenshots above depict Microsoft V-Chat 2.0 (1998) artwork and UI solely for documentation and interoperability verification; they are excluded from the repository's Apache-2.0 source license. OpenVChat ships none of Microsoft's binaries or world/avatar data files. `StarlightObservatory` and `Vespera.png` are 100% original procedural Apache-2.0 assets generated by [`examples/build_starlight_observatory.py`](examples/build_starlight_observatory.py).*

## Module map (2.0.0.220)

| Module | What it is | Size | Plan |
| --- | --- | --- | --- |
| `vchat20.exe` | The MFC client: windows, chat log, world and avatar downloads over WinINet, sound (waveOut and ACM), and the IRC session logic | 2,128 functions, 296 KB of code | Hook and replace functions in batches |
| `chatwrap.dll` | "IRC Chat Wrapper DLL": C++ classes `CChatSocket`, `CChatChannel` and `CChatMember`. Its 231 exports carry full C++ names and parameter types | 297 functions, 45 KB | Full drop-in replacement |
| `vcgfx20.dll` | "V-Chat Graphics Library": an ATL COM server with a type library (`IVCGfx`, `IVCScene`, `IVCAvatar`, `IVCRender`) | 395 functions, 73 KB | Drop-in COM server; a modern renderer later |
| `vchathlp.dll` | The codec for private avatars (`.vwp`): it XORs them with an LCG keystream keyed by a 5-byte key and the avatar's password. 6 exports, by ordinal only | 20 functions, 3.9 KB | Exact drop-in; it will also host the hook engine |
| `vchcomp.dll` | zlib **1.0.4**, 27 exports | — | Build zlib with the same exports |
| `vchpng.dll` | libpng **0.95**, 94 exports | — | Build libpng with the same exports |

More detail is in [docs/binary-notes.md](docs/binary-notes.md).

## Companion tools

| Tool | File | What it does | Plan |
| --- | --- | --- | --- |
| Avatar Wizard 2.0 | `AvaWiz2.exe` 2.0.0.108 | Builds avatars from ordinary images; saves public `.png` and password-locked `.vwp` avatars | Replaced by the browser [avatar editor](web/avatar-editor/) |
| V-Chat Author 1.1 | `author11.exe` 1.10.0005 | Imports 3D Studio models, sets cameras, walls and height limits, and saves `.wdb` worlds | Replaced by the [Blender add-on](blender/), which Blender's own importers (glTF, OBJ, FBX, 3DS) feed |

Both are separate programs, so they will be replaced by new tools rather than hooked. The avatar editor is live at **https://codalilitari.github.io/OpenVChat/avatar-editor/**. The V-Chat SDK 1.0 beta documentation (1995) survives and is used as a reference. [docs/tools.md](docs/tools.md) has the survey.

## Approach

The idea is the same as OpenOutwars Phase 2: run C replacements inside the original program and compare each one with the code it replaces.

V-Chat already splits itself into five DLLs of its own, so most of it can be replaced one module at a time with drop-in DLLs that export the same names and ordinals. The replacement `vchathlp.dll` will also carry the hook engine that swaps `vchat20.exe`'s functions for C versions, the way OpenOutwars' `dinput.dll` does for `outwars.exe`. `vchathlp.dll` is the smallest module, and both `vchat20.exe` and `vcgfx20.dll` load it.

Two constraints are already known:

- `chatwrap.dll` passes MFC `CString` objects across its interface. Its replacement must use `MFC42.DLL`'s `CString` (imported by ordinal), not a string type of its own, so that memory allocated on one side is freed on the same heap.
- The program and its DLLs are 32-bit. As with OpenOutwars, the 64-bit, multi-platform client is a later phase.

## Roadmap

| Phase | Goal | Status |
| --- | --- | --- |
| 1. Survey | Build inventory, module map, symbol maps, interface headers | in progress |
| 2. Drop-ins | `vchcomp`, `vchpng` and `vchathlp` first, each matching the original byte for byte in tests. Then `chatwrap`, then `vcgfx20` | first three done; `chatwrap` complete but untried in the client; `vcgfx20` a skeleton ([`src/`](src/)) |
| 3. Hook | Replace `vchat20.exe` functions in batches, with a replacement ledger | — |
| 4. Modernize | TLS and today's IRC servers in `chatwrap`, renderer, sound | — |
| 5. Standalone | 64-bit, multi-platform client on SDL3 that reads your own V-Chat files, with a classic and a modern renderer | **done & live-verified** — `libvchat`, `openvchat-client` (Classic + Modern SDL3 GPU, TTS/accessibility, Emscripten WebAssembly + WS-IRC gateway), open avatar publish server, and CI portable zips / Windows NSIS installer are built and CI-tested on Windows, Linux, macOS and WebAssembly ([`libvchat/`](libvchat/), [`client/`](client/), [`python/openvchat_avatar_server/`](python/openvchat_avatar_server/), [HANDOFF-vespera.md](HANDOFF-vespera.md)), and live-verified interoperating with real 1998 `vchat20.exe` on Windows 11 ([docs/live-test.md](docs/live-test.md)) |

Alongside the client phases, a second track covers content:

| Step | Goal | Status |
| --- | --- | --- |
| A. Formats | Describe avatars, `.vwp`, gestures, `.wdb`, `hotlinks.txt` and the world folder | done |
| B. Format library | Read and write those files, tested against the shipped files and the original code | done ([`python/`](python/)) |
| C. Avatar editor | Open replacement for Avatar Wizard | done ([`web/avatar-editor/`](web/avatar-editor/)) |
| D. World builder | Open replacement for V-Chat Author, as a Blender add-on | done ([`blender/`](blender/)) |

A third track opens the worlds to AI agents ([docs/agents.md](docs/agents.md)):

| Step | Goal | Status |
| --- | --- | --- |
| 1. Agent tools | An MCP server to describe, map, check and build worlds and make avatars, and a scripting interface for the Blender add-on | done ([`python/openvchat_mcp/`](python/openvchat_mcp/)) |
| 2. Protocol | V-Chat's IRC messages for places, avatars and gestures | **done & live-verified** against real 1998 `vchat20.exe`, including `world.adf` URL topics and live-captured wire regression tests ([docs/protocol.md](docs/protocol.md)) |
| 3. Presence | Agents join worlds as avatars that V-Chat users see | **done** — works against real IRC servers (`miniircd`), stock 1998 `vchat20.exe`, and running 64-bit SDL3 clients; offered as sixteen `vchat_*` tools (including `vchat_attach_client` with live 3D rendered views), over stdio or HTTP |
| 4. Live test | An agent / OpenVChat client and the real V-Chat 2.0 client in one channel | **done** — live-verified on Windows 11 Build 26300: bidirectional 3D avatar visibility, movement, wave gesture, chat, and whispers with 0 crashes ([docs/live-test.md](docs/live-test.md)) |
| 5. V-Worlds | The same hooks for the V-Worlds fork | **done & live-verified** in [vworlds-revival-pub](https://github.com/CodaLilitari/vworlds-revival-pub) (`tools/agent/`, `scripts/agent_smoke.vbs`, live two-client `OnTell` speech delivery, plus 64-bit SDL3, Edge WebView2, and QuickJS-ng) |

## Your own files

OpenVChat ships none of V-Chat's binaries or world/avatar data files (only documentation screenshots of live interoperability live in `docs/images/`). To point OpenVChat and all its companion tools at your own Microsoft V-Chat 2.0 installation or downloaded archives (from the MS V-Chat Museum or `archive.org`, listed in [docs/sources.md](docs/sources.md)):

- **Inside `openvchat-client`**: open **World → Import / Locate V-Chat Files...** (opens automatically on first launch if no V-Chat folder is configured). Click **Auto-Detect Installed V-Chat**, **Browse V-Chat Folder...**, or **Import Installer / Archive (`.zip` / `.exe` / `.cab`)...** to extract worlds, avatars, art, sounds, and SHA-256-verified binaries into `%LOCALAPPDATA%\OpenVChat\vchat-files` (Linux: `~/.local/share/openvchat/vchat-files`; macOS: `~/Library/Application Support/OpenVChat/vchat-files`) and save the shared `openvchat.ini`.
- **Standalone Asset Setup GUI & CLI** (bundled in releases and Start Menu as `OpenVChat Asset Setup`): start `OpenVChat-Assets`, or run `python -m vchatfmt setup` (or `tools/vchat_setup_gui.py`), to auto-detect, browse, or extract downloaded installers, SHA-256-verify all 8 binaries, optionally set `OPENVCHAT_ORIGINALS` on Windows, and save the shared `openvchat.ini` automatically read by `openvchat-client`, `vchatfmt`, `openvchat_mcp`, `tools/vchathlp_emu.py`, and the Blender add-on (`Edit → Preferences → Add-ons → V-Chat worlds`).
- **Bash binary extractor**: [`tools/extract_originals.sh`](tools/extract_originals.sh) also pulls and verifies the 8 binaries on Linux/macOS.

## Repository layout

```
include/chatwrap.h           chatwrap.dll's interface, rebuilt from its 231 export names
symbols/                     symbol maps for the four modules of 2.0.0.220 and the two tools (CSV, tool-neutral)
docs/binary-notes.md         build inventory and findings
docs/formats.md              avatar, private-avatar, gesture and world formats
docs/tools.md                survey of Avatar Wizard, V-Chat Author and the SDK
docs/sources.md              where each original file comes from, with SHA-256 hashes
docs/classic-controls.md     the Classic window's menus and keys
docs/studio.md               OpenVChat Studio, from a first room to a painted avatar
tools/ghidra/ExportAll.java  headless Ghidra script that produced the symbol maps
tools/extract_originals.sh   extracts and checks the V-Chat binaries from your installer
tools/vchat_setup_gui.py     cross-platform GUI & CLI to locate/import V-Chat binaries & art into shared config
tools/vchat_studio.pyw       OpenVChat Studio's window (its work is done by python/vchatfmt/studio.py and studio_view.py)
tools/wdb_walk.py            walks your world.wdb files end to end, as a check on docs/formats.md
tools/vchathlp_emu.py        runs your vchathlp.dll in a CPU emulator, to test codecs against it
python/vchatfmt/             format library: worlds, avatars, private avatars, palettes, hotlinks
python/tests/                its tests, with optional checks against your own V-Chat files
web/avatar-editor/           browser avatar editor: open, crop, key, preview gestures, save .png or .vwp
python/openvchat_mcp/        MCP server that gives AI agents the worlds and avatars (docs/agents.md)
python/openvchat_avatar_server/ Open avatar publish server speaking V-Chat 2.0's HTTP+FTP protocol + REST API
examples/                    Agentic world/avatar authoring (build_starlight_observatory.py) & interactive tour guide (starlight_tour_agent.py)
docs/agents.md               setting up the MCP server and the add-on's scripting interface
docs/protocol.md             V-Chat's IRC messages for places, avatars, gestures, and avatar publishing
docs/images/                 Live Windows 11 screenshots (Classic/Modern D3D12 & 1998 vchat20.exe interop)
blender/vchat_worlds/        Blender add-on: import V-Chat worlds and export Blender scenes as worlds
blender/tests/               its tests, including a round trip of every world you have
tools/build_blender_addon.py builds the add-on's installable zip
tools/ws_irc_gateway.py      zero-dependency RFC 6455 WebSocket-to-IRC/TLS gateway for the WebAssembly client
tools/build_emoji.py         makes client/assets/emoji.bin from Twemoji and Emojibase, for new Unicode versions
tools/package_release.py     puts the packages together, and refuses programs that need more than a fresh computer has
tools/installer/openvchat.nsi per-user Windows x64 NSIS installer (OpenVChat-Setup-x64.exe), which installs what is in the zip
src/vchathlp/                Phase 2 drop-in for vchathlp.dll (plain C, six ordinal exports)
src/vchcomp/                 Phase 2 drop-in for vchcomp.dll (era-correct zlib 1.0.4 rebuild)
src/vchpng/                  Phase 2 drop-in for vchpng.dll (era-correct libpng 0.95 rebuild)
src/chatwrap/                Phase 2 chatwrap.dll: the client's 61 imports, exact mangling, plain IRC and IRCX
src/vcgfx20/                 Phase 2 vcgfx20.dll skeleton: the original's five exports; renders nothing yet
THIRD-PARTY-NOTICES.txt      licenses of what else is inside the downloads (SDL, Dear ImGui, Twemoji, Emojibase, zlib, OpenSSL, Python)
libvchat/                    Portable 64-bit C++17 format and IRC protocol library (CMake, Windows/Linux/macOS/Wasm)
client/                      64-bit SDL3 standalone client (openvchat-client: Classic + Modern SDL3 GPU renderers, sound.htm WAV audio, Dear ImGui UI, TTS/accessibility, Emscripten web build, loopback agent bridge)
```

## Related: V-Worlds

V-Worlds, the Virtual Worlds Group's later platform, does not need a decompilation. Microsoft released its 1.5 source in February 2000 under the Microsoft Research Source License. cmoski's [VWorlds Revival](https://github.com/cmoski/vworlds-revival-pub) builds that source on Visual Studio 2022. That license requires changes to the V-Worlds code to stay under its own non-commercial terms. None of that code is part of OpenVChat. Two sibling projects work on it: [our fork](https://github.com/CodaLilitari/vworlds-revival-pub) of the revival, and [OpenVWorlds](https://github.com/CodaLilitari/OpenVWorlds), which begins again in Rust.

One part of the V-Worlds source does concern V-Chat: `vwgcache/readwdb.cpp` reads V-Chat's `.wdb` world files (same `WDBV` stamp, version 4). OpenVChat's description of the format was written from V-Chat's own binaries and only compared with that reader; see [docs/formats.md](docs/formats.md#worldwdb).

## Credits

OpenVChat is developed by Andrei Kiralv with AI collaborators, credited by name in [NOTICE](NOTICE).

The client's emoji are [Twemoji](https://github.com/jdecked/twemoji)'s drawings, by Twitter and its contributors, under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). Their names come from [Emojibase](https://emojibase.dev) and Unicode's CLDR.

Microsoft V-Chat was developed by the Virtual Worlds Group at Microsoft Research and distributed by Microsoft from 1995 to 2001. This project is not affiliated with or endorsed by Microsoft. All trademarks belong to their owners.

## License

[Apache License 2.0](LICENSE) with the [OpenVChat AI Attribution Addendum](LICENSE-ADDENDUM.md). Redistributions, modified or not, must keep the credits in [NOTICE](NOTICE), including those for the project's AI collaborators.
