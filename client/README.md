# OpenVChat 64-bit SDL3 Client (`openvchat-client`)

Standalone 64-bit multi-platform V-Chat 2.0 client built on `libvchat` and SDL3 (Lanes B & C).

## Classic window

Start with `openvchat-client --renderer classic` or use the Windows Classic shortcut. The layout follows the [stock V-Chat 2.0 window](../docs/images/vchat20-interop-duggan-wave.png). The 3D view resizes independently of the transcript and right column. Windows reads toolbar bitmaps from your selected V-Chat folder only when the executable matches the known 2.0.0.220 SHA-256. The client reads data without running the executable. High contrast and unmatched installations use the vector icons. See [Classic controls](../docs/classic-controls.md) for room history, gestures and private messaging. Dialogs, text, some toolbar actions and window decorations differ from Microsoft's.

## Optional TLS on Windows x64

From the source root, run the following in a Visual Studio x64 developer shell with Ninja and Python installed. Keep the output outside the checkout. Use a fresh folder for each build.

~~~powershell
$out = Join-Path $env:TEMP "OpenVChat-TLS"
python -B tools/windows_openssl.py --sdk "$out/sdk" --runtime "$out/client"
cmake -G Ninja -S . -B $out -DCMAKE_BUILD_TYPE=Release -DOPENVCHAT_BUILD_CLIENT=ON -DOPENVCHAT_REQUIRE_TLS=ON "-DOPENSSL_ROOT_DIR=$out/sdk"
cmake --build $out --parallel 3
ctest --test-dir $out --output-on-failure
~~~

The helper verifies the pinned CPython binary dependency archive and stages the runtime DLLs and OpenSSL license beside the executable. Supply --archive for a previously downloaded copy. The TLS integration test also requires the OpenSSL command-line tool on PATH when configuring. TLS verifies the peer chain and the server name or IP address. The packaged Windows build uses the Windows root store. SSL_CERT_FILE selects an explicit PEM trust file for a process. A custom OpenSSL build needs its matching license at OpenSSL-LICENSE.txt beside the client when packaging dynamic libraries. Plain IRC remains available. Select TLS explicitly for a server that supports it.

Choose **File → V-Chat files** to locate an installation and **Room → Open world** to visit a room offline. Click your picture to select an avatar and use the faces to preview gestures. **Room → Connect / join** opens the IRC settings. Enter starts a message and Enter again sends it. Click a name to whisper and use **X** to return to the room. Escape leaves the text box so movement and gesture keys work again. F2 changes renderer and interface together.

The `classic_ui` CTest uses SDL's dummy driver to check the window without accessing a desktop. To capture a reference frame with your own assets, run `test_classic_ui result.png "<V-Chat folder>" Lobby Cluck.png`.

## Architecture

- **Windowing, Input, Audio:** SDL3 (resizable High-DPI windows, keyboard, mouse look & object picking, gamepad support, and SDL3 multi-stream WAV mixing driven by each world's `Sounds/sound.htm` MediaGraph).
- **UI Toolkit — Dear ImGui over SDL3:** Chosen over heavier retained toolkits (Qt, GTK, WebView) because:
  1. It ships official, maintained backends for **both** SDL3 2D Renderer (`imgui_impl_sdlrenderer3`) and SDL3 GPU (`imgui_impl_sdlgpu3`), allowing live switching between Classic and Modern renderers in the same window.
  2. It has zero external runtime dependencies across Windows, Linux, and macOS (MIT licensed, Apache-2.0 compatible).
  3. It keeps chat, member list, whispers, gesture bar, portals/hotlinks browser, world browser, and rebindable control settings compact and responsive over the 3D viewport.
- **Renderer Interface (`IRenderer`) with two backends** (switchable live with `F2` or `--renderer classic|modern`):
  - **Classic (`ClassicRenderer`):** Software rasterizer faithful to V-Chat 2.0 (`vcgfx20.dll`): nearest-neighbor texture sampling, `world.pal` 256-colour quantization, and all four `.wdb` drawing qualities (`0` wireframe, `1` unlit, `2` flat-shaded lit, `3+` Gouraud-shaded lit).
  - **Modern (`ModernRenderer`):** **SDL3 GPU API** (`SDL_GPUDevice`, SPIR-V on Vulkan / SM 5.1 DXBC on Direct3D 12 / MSL on Metal) with linear filtering, MSAA (up to 4×), hardware depth buffer, High-DPI scaling, and optional 32-bit RGBA PNG HD texture & avatar pack overrides (`--hd-pack <dir>`) that fall back cleanly to the user's original V-Chat GIF/PNG assets.
- **Networking (`IrcSession`):** Full C++17 port of V-Chat 2.0's IRC protocol (`X-VCHAT` places, public & scrambled private `.vwp` avatars with `pwChecksum`, dual-level CTCP quoting, `/me` gesture actions, adaptive 1000–8000 ms place pacing with `PING`/`PONG` RTT, channel topic `v:{-a <url|world>}` auto-world loading including `world.adf` URLs — live-verified interoperating with real 1998 `vchat20.exe` in [../docs/live-test.md](../docs/live-test.md)), plus optional **IRC over TLS** (port 6697 via OpenSSL), **UTF-8 / CP1252 dual-compatible chat**, and **Emscripten WebSocket transport** via [`tools/ws_irc_gateway.py`](../tools/ws_irc_gateway.py).
- **Accessibility (`AccessibilityManager`):** Cross-platform async text-to-speech (`--tts`: Windows SAPI, macOS `say`, Linux `spd-say`/`espeak-ng`, browser Web Speech API + ARIA `aria-live="polite"`), gesture narration in text (`"Alice waves."`, etc., on by default), arrival/world announcements, optional `--sr-transcript <file>` UTF-8 screen-reader feed, high-contrast theme (`--high-contrast`), UI font scaling (`--ui-scale`), and an Accessible Transcript window.
- **Agent Hooks (Lane C, `--agent-port <port>`):** Loopback-only (`127.0.0.1`) HTTP/JSON control & vision server (`GET /state`, `GET /frame.png`, `POST /cmd`) with optional `--agent-token`. OpenVChat's Python MCP server (`vchat_attach_client`) attaches to a running client so AI collaborators share the exact world and **see the client's live 3D rendered view** alongside the top-down map and accessible transcript.

## Build & Run

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DOPENVCHAT_BUILD_CLIENT=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure

# Run against your own V-Chat folder:
./build/client/openvchat-client --vchat-root "/path/to/V-Chat" --world Lobby --renderer modern --tts
```

## Browser Build (Emscripten / WebAssembly) & WebSocket IRC Gateway

```bash
# Build WebAssembly bundle (index.html + index.js + index.wasm):
emcmake cmake -B build-web -DCMAKE_BUILD_TYPE=Release -DOPENVCHAT_BUILD_CLIENT=ON -DOPENVCHAT_BUILD_TESTS=OFF
cmake --build build-web --parallel

# Run local WebSocket-to-IRC gateway pointing to your IRC server:
python tools/ws_irc_gateway.py --host 127.0.0.1 --port 8081 --irc-host 127.0.0.1 --irc-port 6667
```

## Open Avatar Publish Server

`python/openvchat_avatar_server` implements V-Chat 2.0's exact HTTP+FTP avatar publish handshake (`?InitializeUpload`, `?Publish?`, anonymous FTP `STOR`, `?UploadComplete?`, `avatars.lst`, plus modern `POST /api/publish`) so both real V-Chat 2.0 and OpenVChat clients can publish and share custom `.png`/`.vwp` avatars:

```bash
PYTHONPATH=python python -m openvchat_avatar_server --data-dir ./avatar_store --http-port 8080 --ftp-port 2121
```

## Controls (rebindable in Settings)

| Action | Default |
| --- | --- |
| Move forward / backward | `W` / `S` or Arrow Up / Down |
| Turn left / right | `A` / `D` or Arrow Left / Right |
| Strafe left / right | `Q` / `E` |
| Fly up / down (within world height limits) | `PageUp` / `PageDown` |
| Look around / click hotlink or portal | Right-drag mouse / Left-click |
| Toggle Avatar ↔ Overview (`camera1`) camera | `Tab` |
| Switch Classic ↔ Modern renderer live | `F2` |
| Gestures (Wave, Happy, Flirt, Shrug, Sad, Angry, Silly) | `1`–`7` |
| Gamepad | Left stick move/strafe, Right stick turn/pitch |

## V-Chat 2.0 Files Setup GUI (Shared Across All OpenVChat Tools)

On first interactive launch (or anytime via **World → Import / Locate V-Chat Files...**), `openvchat-client` opens the **V-Chat 2.0 Files Setup** window:

- **Auto-Detect Installed V-Chat**: checks Windows Registry `App Paths\vchat20.exe`, standard Program Files paths, and Wine prefixes.
- **Browse V-Chat Folder...** / **Import Installer / Archive (`.zip` / `.exe` / `.cab`)...**: uses native OS file/folder dialogs (`SDL_ShowOpenFolderDialog` / `SDL_ShowOpenFileDialog`) to link an installed V-Chat folder or extract downloaded installers (`Microsoft V-Chat 2.0 Suite Setup.zip`, `2.0.0.220 vchat2L.exe`, `Vchat releases worlds and files.zip`, etc.), SHA-256-verifying all 8 core binaries against `docs/sources.md`.
- **Shared configuration**: saves `vchat_root` and `vchat_binaries_dir` to `%LOCALAPPDATA%\OpenVChat\openvchat.ini` (Windows), `~/Library/Application Support/OpenVChat/openvchat.ini` (macOS), or `~/.config/openvchat/openvchat.ini` (Linux), automatically picked up by `vchatfmt`, `openvchat_mcp`, `tools/vchathlp_emu.py`, and the Blender add-on. You can also launch the standalone setup GUI via `OpenVChat-Setup-Assets.cmd` or `python -m vchatfmt setup`.
