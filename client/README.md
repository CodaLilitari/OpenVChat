# OpenVChat 64-bit SDL3 Client (`openvchat-client`)

Standalone 64-bit multi-platform V-Chat 2.0 client built on `libvchat` and SDL3 (Lanes B & C).

## Downloads

[Releases](https://github.com/CodaLilitari/OpenVChat/releases) have a zip for each system, and an installer for Windows. `SHA256SUMS.txt` lists their checksums. Everything the programs use is linked in, so they start on a computer with nothing else installed:

| System | Needs |
| --- | --- |
| Windows | Windows 10 or 11, 64-bit |
| Linux | x86-64 with glibc 2.35 or newer: Ubuntu 22.04, Debian 12, Fedora 36 and later |
| Mac | Apple silicon, macOS 14 or newer |

The programs are not signed. Windows SmartScreen says so once: **More info**, then **Run anyway**. macOS refuses until you allow it under **System Settings → Privacy & Security**, or run `xattr -d com.apple.quarantine openvchat-client`.

Beside the client there is:

| | On Windows | On Linux and Mac |
| --- | --- | --- |
| A first walk, in a room of our own | **Try Moon Hall** | `try-moon-hall.sh` |
| [OpenVChat Studio](../docs/studio.md), for rooms and avatars | **OpenVChat-Studio.exe** | `openvchat-studio.sh`, needs Python with Tk |
| Setup of your own V-Chat files | **OpenVChat-Assets.exe** | `openvchat-assets.sh`, needs Python with Tk |
| The Classic window from the start | **OpenVChat Classic** | `openvchat-client --renderer classic` |

The Windows installer puts the same into `%LOCALAPPDATA%\OpenVChat` and the Start menu. An update leaves your changes to Moon Hall alone, and the uninstaller removes only what is still as it was installed: your settings, your V-Chat files and whatever you changed stay.

## Two windows

`F2` changes between them, and so does `--renderer classic` or `modern`.

- **Classic** looks and works like the [window of V-Chat 2.0](../docs/images/vchat20-interop-duggan-wave.png): its menus and shortcuts, its toolbar, the conversation above the world, members and your own picture on the right. [Classic controls](../docs/classic-controls.md) describes it. If you have the original program, version 2.0.0.220, its own toolbar pictures are used: they are read from your copy, which is not started. OpenVChat brings none of Microsoft's files; without them, and in high contrast, it draws its own. Started like this, the window is as large as V-Chat's was, 884 × 681, or more on a screen with small pixels.
- **Modern** has the world all over the window, drawn by the graphics card, with panels for chat, members and portals over it.

## Architecture

- **Windowing, Input, Audio:** SDL3 (resizable High-DPI windows, keyboard, mouse look & object picking, gamepad support, and SDL3 multi-stream WAV mixing driven by each world's `Sounds/sound.htm` MediaGraph).
- **UI Toolkit — Dear ImGui over SDL3:** Chosen over heavier retained toolkits (Qt, GTK, WebView) because:
  1. It ships official, maintained backends for **both** SDL3 2D Renderer (`imgui_impl_sdlrenderer3`) and SDL3 GPU (`imgui_impl_sdlgpu3`), allowing live switching between Classic and Modern renderers in the same window.
  2. It has zero external runtime dependencies across Windows, Linux, and macOS (MIT licensed, Apache-2.0 compatible).
  3. It keeps chat, member list, whispers, gesture bar, portals/hotlinks browser, world browser, and rebindable control settings compact and responsive over the 3D viewport.
- **Renderer Interface (`IRenderer`) with two backends** (switchable live with `F2` or `--renderer classic|modern`):
  - **Classic (`ClassicRenderer`):** Software rasterizer faithful to V-Chat 2.0 (`vcgfx20.dll`): nearest-neighbor texture sampling, `world.pal` 256-colour quantization, and all four `.wdb` drawing qualities (`0` wireframe, `1` unlit, `2` flat-shaded lit, `3+` Gouraud-shaded lit).
  - **Modern (`ModernRenderer`):** **SDL3 GPU API** (`SDL_GPUDevice`, SPIR-V on Vulkan / SM 5.1 DXBC on Direct3D 12 / MSL on Metal) with linear filtering, MSAA (up to 4×), hardware depth buffer, High-DPI scaling, and optional 32-bit RGBA PNG HD texture & avatar pack overrides (`--hd-pack <dir>`) that fall back cleanly to the user's original V-Chat GIF/PNG assets.
- **Networking (`IrcSession`):** Full C++17 port of V-Chat 2.0's IRC protocol (`X-VCHAT` places, public & scrambled private `.vwp` avatars with `pwChecksum`, dual-level CTCP quoting, `/me` gesture actions, adaptive 1000–8000 ms place pacing with `PING`/`PONG` RTT, channel topic `v:{-a <url|world>}` auto-world loading including `world.adf` URLs — live-verified interoperating with real 1998 `vchat20.exe` in [../docs/live-test.md](../docs/live-test.md)), plus **IRC over TLS** and **chat in every language** (both below), and **Emscripten WebSocket transport** via [`tools/ws_irc_gateway.py`](../tools/ws_irc_gateway.py).
- **Accessibility (`AccessibilityManager`):** Cross-platform async text-to-speech (`--tts`: Windows SAPI, macOS `say`, Linux `spd-say`/`espeak-ng`, browser Web Speech API + ARIA `aria-live="polite"`), gesture narration in text (`"Alice waves."`, etc., on by default), arrival/world announcements, optional `--sr-transcript <file>` UTF-8 screen-reader feed, high-contrast theme (`--high-contrast`), UI font scaling (`--ui-scale`), and an Accessible Transcript window.
- **Agent Hooks (Lane C, `--agent-port <port>`):** Loopback-only (`127.0.0.1`) HTTP/JSON control & vision server (`GET /state`, `GET /frame.png`, `POST /cmd`) with an optional token (`OPENVCHAT_AGENT_TOKEN` or `--agent-token`). Requests from web pages and under foreign host names are refused; [../docs/agents.md](../docs/agents.md) has the rules. OpenVChat's Python MCP server (`vchat_attach_client`) attaches to a running client so AI collaborators share the exact world and **see the client's live 3D rendered view** alongside the top-down map and accessible transcript.

## Build & Run

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DOPENVCHAT_BUILD_CLIENT=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure

# Run against your own V-Chat folder:
./build/client/openvchat-client --vchat-root "/path/to/V-Chat" --world Lobby --renderer modern --tts
```

`openvchat-client --help` lists every option.

The tests beside the client:

- `client_e2e`, `client_ui` and `classic_ui`, part of `ctest`. The last two use both windows as a person would, with keys, clicks and emoji, but without a screen, and save pictures of them in `build/client/pictures`; CI keeps those from Windows, Linux and macOS.
- `client/tests/test_client_network.py <client>`: the real program against rude servers, false certificates and pushy callers.
- `client/tests/test_two_clients_miniircd.py <client>`: two of them in one room (`pip install miniircd`).
- `client/tests/test_classic_chat.py <test_classic_ui>`: the Classic window in a room with other people.
- `client/tests/test_classic_art.py <test_classic_ui> <V-Chat folder>`: the original's toolbar, for those who have it.
- `client/tests/test_package.py <zip>`: unpacks a download and uses what is in it.
- `client/tests/test_web_client.py <folder of the browser build>`: the browser version in Chrome (`pip install playwright`).

## Connecting

- **Your name** is `Guest` and four digits until you choose one.
- **TLS** (`--tls`, port 6697) checks that the server's certificate is vouched for by an authority your computer trusts and carries the server's name, before anything is sent. A server with a certificate of its own can still be used: the client shows the certificate's SHA-256, and you can trust exactly that one, with the button in the Connect window or `--tls-pin <sha256>`. It is saved as `trusted_certificate` in `openvchat.ini`.
- **Portals** take you once the other channel lets you in. If it does not, you stay where you are.
- **Worlds** named by a channel's topic or a portal are opened from your V-Chat folder by name only, and links open only web pages and mail addresses.

| In the chat box | |
| --- | --- |
| `/me waves` | an action; V-Chat's own words play gestures |
| `/w name text` or `/msg name text` | a whisper |
| `/join #channel` or `/join #channel password` | another channel |
| `/nick name` | another name |
| `/world name` | another world, on your side only |
| `/gesture wave` | a gesture |
| `:black_heart:` | 🖤, as you type |

In the modern window, a right click on a line copies it.

**Ignoring** somebody hides what they say and do from now on, until they or you leave. In the modern window, click their name under **Room & Portals → Members**.

## Languages and emoji

- **Letters** of every language are shown for which the computer has a font. They are looked for when somebody first writes in them, so for a moment there may be `�`. Hebrew and Arabic still run from left to right, which is the wrong way, and Hindi's letters are not joined.
- **Emoji** are drawn by the client itself, so they are the same on every system. The 🙂 button has all of them, with a search in English, Russian and Ukrainian (Enter takes the first), five skin tones, and the last ones used.
- **People on the original V-Chat** write one byte a letter, in the alphabet of their Windows, and nothing says which one that is. The client tells Western and Cyrillic apart by what is written. It answers in letters they can read, as far as there are any: Windows-1252 where the text fits; Windows-1251 for Cyrillic, if somebody in the room writes that and nobody writes it in UTF-8; UTF-8 otherwise. For Greek, Central European, Turkish and other alphabets, choose *Old letters* under **Network → Connect / Channel**, or start with `--code-page 1253`. If *Everyone here uses the original V-Chat* is on, emoji go out as `:)` or `:black_heart:`.
- **Names** of worlds, avatars, channels and people, and avatars' passwords, may be in any language too ([docs/formats.md](../docs/formats.md#letters)).
- **Speech** (`--tts`) says "black heart" for 🖤, and picks a voice for the language if the computer has one.

## Browser Build (Emscripten / WebAssembly) & WebSocket IRC Gateway

```bash
# Build WebAssembly bundle (index.html + index.js + index.wasm):
emcmake cmake -B build-web -DCMAKE_BUILD_TYPE=Release -DOPENVCHAT_BUILD_CLIENT=ON -DOPENVCHAT_BUILD_TESTS=OFF
cmake --build build-web --parallel

# Run local WebSocket-to-IRC gateway pointing to your IRC server:
python tools/ws_irc_gateway.py --host 127.0.0.1 --port 8081 --irc-host 127.0.0.1 --irc-port 6667
```

Serve the folder with `index.html` (`python -m http.server --directory build-web/client`), open the page, choose your V-Chat folder with the button at the top, and connect to `127.0.0.1`, port 8081. The files stay in the browser. The world is drawn by the processor there, so a small window is faster than a large one.

Browsers let any page open a WebSocket to your own computer, so the gateway answers only pages that are served from this computer. If the client is on a web site, name it: `--origin https://example.org` (repeat for more, `*` for any).

## Open Avatar Publish Server

`python/openvchat_avatar_server` implements V-Chat 2.0's exact HTTP+FTP avatar publish handshake (`?InitializeUpload`, `?Publish?`, anonymous FTP `STOR`, `?UploadComplete?`, `avatars.lst`, plus modern `POST /api/publish`) so both real V-Chat 2.0 and OpenVChat clients can publish and share custom `.png`/`.vwp` avatars:

```bash
PYTHONPATH=python python -m openvchat_avatar_server --data-dir ./avatar_store --http-port 8080 --ftp-port 2121
```

An avatar published under a publisher's name and password can be replaced only by that publisher. Anyone may add a new avatar, but nobody may replace one without a publisher unless the server runs with `--allow-open-replace`; `--staging` holds every upload for a look first. Files must open as V-Chat avatars and be at most 2 MB. Uploads from web pages elsewhere need `--allow-origin`.

## Controls (rebindable in Settings)

| Action | Default |
| --- | --- |
| Move forward / backward | `W` / `S` or Arrow Up / Down |
| Turn left / right | `A` / `D` or Arrow Left / Right |
| Strafe left / right | `Q` / `E` |
| Fly up / down (within world height limits) | `PageUp` / `PageDown` |
| Look around / click hotlink or portal | Right-drag mouse / Left-click |
| Type in the chat | `Enter` |
| Toggle Avatar ↔ Overview (`camera1`) camera | `Tab` |
| Switch Classic ↔ Modern renderer live | `F2` |
| Gestures (Wave, Happy, Flirt, Shrug, Sad, Angry, Silly) | `1`–`7` |
| Gamepad | Left stick move/strafe, Right stick turn/pitch |

After a click on a panel, the arrows, `PageUp`, `PageDown` and `Tab` move about in it, until you click on the world again; letters and `Enter` go on working as above. The window follows the screen's scaling (150 %, Retina and so on); `--ui-scale` or the slider in **Renderer → Settings & Controls** makes it larger still.

## V-Chat 2.0 Files Setup GUI (Shared Across All OpenVChat Tools)

On first interactive launch (or anytime via **World → Import / Locate V-Chat Files...**, in the Classic window **File → V-Chat files...**), `openvchat-client` opens the **V-Chat 2.0 Files Setup** window:

- **Visit Moon Hall**: a room of our own that came with the download, for a look around before you have any V-Chat files.
- **Auto-Detect Installed V-Chat**: checks Windows Registry `App Paths\vchat20.exe`, standard Program Files paths, and Wine prefixes.
- **Browse V-Chat Folder...** / **Import Installer / Archive (`.zip` / `.exe` / `.cab`)...**: uses native OS file/folder dialogs (`SDL_ShowOpenFolderDialog` / `SDL_ShowOpenFileDialog`) to link an installed V-Chat folder or extract downloaded installers (`Microsoft V-Chat 2.0 Suite Setup.zip`, `2.0.0.220 vchat2L.exe`, `Vchat releases worlds and files.zip`, etc.), SHA-256-verifying all 8 core binaries against `docs/sources.md`.
- **Shared configuration**: saves `vchat_root` and `vchat_binaries_dir` to `%LOCALAPPDATA%\OpenVChat\openvchat.ini` (Windows), `~/Library/Application Support/OpenVChat/openvchat.ini` (macOS), or `~/.config/openvchat/openvchat.ini` (Linux), automatically picked up by `vchatfmt`, `openvchat_mcp`, `tools/vchathlp_emu.py`, and the Blender add-on. The standalone setup GUI, `OpenVChat-Assets` or `python -m vchatfmt setup`, does the same.
