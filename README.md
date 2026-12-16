# OpenVChat

A reverse-engineering and reimplementation project for **Microsoft V-Chat 2.0** (Virtual Worlds Group, Microsoft Research, 1995–2001), in the spirit of [OpenJKDF2](https://github.com/shinyquagsire23/OpenJKDF2) and [OpenOutwars](https://github.com/CodaLilitari/OpenOutwars). It covers the client and its two content tools, Avatar Wizard and V-Chat Author, and documents the file formats they share.

## Project status

**Phase 1 (survey) started on 15 December 2026. Phase 2 has begun: drop-ins for `vchathlp.dll`, `vchcomp.dll` and `vchpng.dll` are in [`src/`](src/), `chatwrap.dll` implements every method the client imports, and `vcgfx20.dll` is a loadable skeleton. None has run inside the real client yet; [docs/live-test.md](docs/live-test.md) is the plan for that session.**

- **Target build:** V-Chat **2.0.0.220** (24 March 1998). The MS V-Chat Museum installer and archive.org item `2.0.0.220-vchat-2-l` both ship it.
- **Reference builds:** 2.0.0.217 (3 February 1998), 2.0.0.172 beta (11 December 1997) and 1.1.0243 (6 March 1997). They are used to tell code from data and to follow functions across versions.
- **Compiler:** Visual C++ 5.0 (linker 5.10), with MFC 4.2 (`MFC42.DLL`) and `MSVCRT.DLL`.
- **Analysis:** Ghidra 12.2 has analyzed the four V-Chat-specific modules: 2,840 functions, not counting import thunks and exception-unwind stubs. It has also analyzed Avatar Wizard 2.0 (301 functions) and V-Chat Author 1.1 (596). The symbol maps are in [`symbols/`](symbols/).
- **Formats:** avatars, private avatars, gestures and worlds are written up in [docs/formats.md](docs/formats.md). The `.wdb` description reads all 53 world files we have to their last byte.
- **Format libraries:** [`python/vchatfmt`](python/) (pure Python) and [`libvchat`](libvchat/) (portable 64-bit C++17) read and write those formats. Every shipped world, avatar, hotlink file and palette round-trips byte for byte through both. Private-avatar `.vwp` encoding matches the original `vchathlp.dll` in emulation.
- **Standalone 64-bit client (`openvchat-client`):** [`client/`](client/) is a 64-bit SDL3 client (Windows, Linux, macOS, and browser WebAssembly via Emscripten) that reads your own V-Chat files, plays `Sounds/sound.htm` WAV graphs, speaks V-Chat's IRC protocol (including optional TLS on port 6697, UTF-8/cp1252 chat, and a zero-dependency WebSocket-to-IRC gateway in [`tools/ws_irc_gateway.py`](tools/ws_irc_gateway.py)), offers cross-platform TTS, screen-reader transcript, high-contrast/scaling UI and text gesture narration, and renders worlds with either a **Classic** backend (nearest sampling, `world.pal`, `.wdb` drawing qualities) or a **Modern** SDL3 GPU backend (Vulkan, Direct3D 12, Metal, MSAA, linear filtering, High-DPI, optional 32-bit HD PNG texture/avatar packs). CI builds portable zips for Windows, Linux, macOS, and WebAssembly plus a per-user Windows NSIS installer (`OpenVChat-Setup-x64.exe`).
- **Open avatar publish server:** [`python/openvchat_avatar_server/`](python/openvchat_avatar_server/) speaks V-Chat 2.0's exact HTTP+FTP avatar publishing handshake (`Result=0..12`, LCG cookie/signature, E-hex encoding, `avatars.lst` catalog, staging/moderation, and `.png`/`.vwp` validation) alongside a modern `POST /api/publish` REST endpoint, replacing Microsoft's retired publish servers.
- **World builder:** a [Blender add-on](blender/) opens V-Chat worlds and makes new ones. All 53 shipped worlds come back unchanged when imported and exported again.
- **For AI agents:** an [MCP server](docs/agents.md) (23 tools) lets agents describe, map, check and build worlds, make avatars, join worlds over IRC, and attach directly to a running 64-bit SDL3 client (`vchat_attach_client`) to drive it and see what it renders in 3D. V-Chat's own IRC messages for places, avatars and gestures are decoded ([docs/protocol.md](docs/protocol.md)). [HANDOFF.md](HANDOFF.md) says where things stand.

Nobody else has published a V-Chat decompilation, reimplementation or symbol map as of 15 December 2026. GitHub and the web were searched; see [docs/sources.md](docs/sources.md).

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
| 5. Standalone | 64-bit, multi-platform client on SDL3 that reads your own V-Chat files, with a classic and a modern renderer | `libvchat`, `openvchat-client` (Classic + Modern GPU, TTS/accessibility, Emscripten WebAssembly + WS-IRC gateway), open avatar publish server, and CI portable zips / Windows NSIS installer are built and CI-tested on Windows, Linux, macOS and WebAssembly ([`libvchat/`](libvchat/), [`client/`](client/), [`python/openvchat_avatar_server/`](python/openvchat_avatar_server/), [HANDOFF-vespera.md](HANDOFF-vespera.md)); live interop test against the real V-Chat 2.0 client still to run |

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
| 2. Protocol | V-Chat's IRC messages for places, avatars and gestures | read from the binaries, not yet tested against the client ([docs/protocol.md](docs/protocol.md)) |
| 3. Presence | Agents join worlds as avatars that V-Chat users see | done against test IRC servers and running 64-bit SDL3 clients, offered as twelve `vchat_*` tools (including `vchat_attach_client` with live 3D rendered views), also over HTTP |
| 4. Live test | An agent and the real V-Chat 2.0 client in one channel | next |
| 5. V-Worlds | The same hooks for the V-Worlds fork | prototype in the fork (`tools/agent/`), tested against a fake world |

## Your own files

OpenVChat contains none of V-Chat's files. [`tools/extract_originals.sh`](tools/extract_originals.sh) pulls the binaries out of an installer you supply, including Avatar Wizard and V-Chat Author, and checks them against the hashes in [docs/sources.md](docs/sources.md).

## Repository layout

```
include/chatwrap.h           chatwrap.dll's interface, rebuilt from its 231 export names
symbols/                     symbol maps for the four modules of 2.0.0.220 and the two tools (CSV, tool-neutral)
docs/binary-notes.md         build inventory and findings
docs/formats.md              avatar, private-avatar, gesture and world formats
docs/tools.md                survey of Avatar Wizard, V-Chat Author and the SDK
docs/sources.md              where each original file comes from, with SHA-256 hashes
tools/ghidra/ExportAll.java  headless Ghidra script that produced the symbol maps
tools/extract_originals.sh   extracts and checks the V-Chat binaries from your installer
tools/wdb_walk.py            walks your world.wdb files end to end, as a check on docs/formats.md
tools/vchathlp_emu.py        runs your vchathlp.dll in a CPU emulator, to test codecs against it
python/vchatfmt/             format library: worlds, avatars, private avatars, palettes, hotlinks
python/tests/                its tests, with optional checks against your own V-Chat files
web/avatar-editor/           browser avatar editor: open, crop, key, preview gestures, save .png or .vwp
python/openvchat_mcp/        MCP server that gives AI agents the worlds and avatars (docs/agents.md)
python/openvchat_avatar_server/ Open avatar publish server speaking V-Chat 2.0's HTTP+FTP protocol + REST API
docs/agents.md               setting up the MCP server and the add-on's scripting interface
docs/protocol.md             V-Chat's IRC messages for places, avatars, gestures, and avatar publishing
blender/vchat_worlds/        Blender add-on: import V-Chat worlds and export Blender scenes as worlds
blender/tests/               its tests, including a round trip of every world you have
tools/build_blender_addon.py builds the add-on's installable zip
tools/ws_irc_gateway.py      zero-dependency RFC 6455 WebSocket-to-IRC/TLS gateway for the WebAssembly client
tools/package_release.py     builds portable release zips for Windows, Linux, macOS, and WebAssembly
tools/installer/openvchat.nsi per-user Windows x64 NSIS installer script (OpenVChat-Setup-x64.exe)
src/vchathlp/                Phase 2 drop-in for vchathlp.dll (plain C, six ordinal exports)
src/vchcomp/                 Phase 2 drop-in for vchcomp.dll (era-correct zlib 1.0.4 rebuild)
src/vchpng/                  Phase 2 drop-in for vchpng.dll (era-correct libpng 0.95 rebuild)
src/chatwrap/                Phase 2 chatwrap.dll: the client's 61 imports, exact mangling, plain IRC and IRCX
src/vcgfx20/                 Phase 2 vcgfx20.dll skeleton: the original's five exports; renders nothing yet
libvchat/                    Portable 64-bit C++17 format and IRC protocol library (CMake, Windows/Linux/macOS/Wasm)
client/                      64-bit SDL3 standalone client (openvchat-client: Classic + Modern SDL3 GPU renderers, sound.htm WAV audio, Dear ImGui UI, TTS/accessibility, Emscripten web build, loopback agent bridge)
```

## Related: V-Worlds

V-Worlds, the Virtual Worlds Group's later platform, does not need a decompilation. Microsoft released its 1.5 source in February 2000 under the Microsoft Research Source License. cmoski's [VWorlds Revival](https://github.com/cmoski/vworlds-revival-pub) builds that source on Visual Studio 2022. That license requires changes to the V-Worlds code to stay under its own non-commercial terms. None of that code is part of OpenVChat.

One part of the V-Worlds source does concern V-Chat: `vwgcache/readwdb.cpp` reads V-Chat's `.wdb` world files (same `WDBV` stamp, version 4). OpenVChat's description of the format was written from V-Chat's own binaries and only compared with that reader; see [docs/formats.md](docs/formats.md#worldwdb).

## Credits

OpenVChat is developed by Andrei Kiralv with AI collaborators, credited by name in [NOTICE](NOTICE).

Microsoft V-Chat was developed by the Virtual Worlds Group at Microsoft Research and distributed by Microsoft from 1995 to 2001. This project is not affiliated with or endorsed by Microsoft. All trademarks belong to their owners.

## License

[Apache License 2.0](LICENSE) with the [OpenVChat AI Attribution Addendum](LICENSE-ADDENDUM.md). Redistributions, modified or not, must keep the credits in [NOTICE](NOTICE), including those for the project's AI collaborators.
