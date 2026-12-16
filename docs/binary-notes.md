# Binary notes

First survey of Microsoft V-Chat's binaries, 15 December 2026. Everything here comes from static analysis: PE headers, imports and exports, resources, strings, and Ghidra 12.2's auto-analysis and decompiler. Nothing has been run yet. Each statement says whether it was read directly from the binary or inferred.

## Builds

| Version | Date (PE timestamp) | Main executable | SHA-256 of the executable | Where it comes from |
| --- | --- | --- | --- | --- |
| **2.0.0.220** | 1998-03-24 | `vchat20.exe`, 548,352 bytes | `59e0752f968716fcdfe402a2a63632dfe7b62207ad3ef4f38fdbcc6243b5d412` | MS V-Chat Museum installer; archive.org `2.0.0.220-vchat-2-l` (`2.0.0.220 vchat2L.exe`) |
| 2.0.0.217 | 1998-02-03 | `vchat20.exe`, 547,840 bytes | `5d3b7e4cc40e36a7e4aca456681a6f9385a2d25ebd1564f9b90841b26db0bf13` | archive.org `tucows_193892_Microsoft_V-Chat` (`vchat2.exe`); the same file is in archive.org `vchatreleasesworlds` |
| 2.0.0.172 beta | 1997-12-11 | `vchat20.exe`, 649,216 bytes; its version resource still says "V-Chat 1.1" | `e6958424e83471522f230835bc89d0330d7f247c15f2f8f80c319da266d78d0a` | archive.org `vchatreleasesworlds` (`vchat2b.exe`) |
| 1.1.0243 | 1997-03-06 | `VCHAT11.EXE`, 704,000 bytes, with `CHATSOCK.DLL` 5.00.7494 | `6160b7efb6145a317d9b0890a172f37bbfea80d208f96e8b3cb9d6b95f0b975c` | archive.org `vchatreleasesworlds` (`vchat1.1.exe`) |

The Museum's page lists its suite as 2.0.0217, but the `vchat20.exe` inside its installer is byte-identical to 2.0.0.220. The installer puts the DLLs in `System32`.

The companion tools are Avatar Wizard 2.0.0.108 (`AvaWiz2.exe`, 1997-06-19, LEADTOOLS 7 imaging DLLs) and V-Chat Author 1.1.0005 (`author11.exe`, 1997-06-30). Both were built with Visual C++ 4.2.

## Toolchain

- 2.0.x: Visual C++ 5.0 (linker 5.10), MFC 4.2 (`MFC42.DLL` 4.21.7303) and `MSVCRT.DLL` 5.00.7303, all read from the PE headers and version resources.
- 1.1: Visual C++ 4.2 (linker 4.20), MFC 4.2 (4.21.7022).
- `vchat20.exe` uses MFC's `CRuntimeClass` names: `CMainFrame`, `CClientDoc`, `CClientView`, `CLogWnd`, `CSayWnd`, `CSayCtrl`, `CEditRO`, `CSplitLeft`, `CSplitRight`. No RTTI type descriptors were found apart from MFC's own (`CFileException`, `type_info`).

## Modules (2.0.0.220)

Each module loads at its own preferred base, so they never collide.

| Module | Base | Functions* | Code | Exports | Notes |
| --- | --- | --- | --- | --- | --- |
| `vchat20.exe` | `0x00400000` | 2,128 | 296 KB | — | 562 imports from `MFC42.DLL` (by ordinal; Ghidra names them from `mfc42.exports`) |
| `chatwrap.dll` | `0x10000000` | 297 | 45 KB | 231, all C++-decorated | `vchat20.exe` imports 61 of them |
| `vcgfx20.dll` | `0x11000000` | 395 | 73 KB | 5 (`CreateVCGfx` plus the 4 COM entry points) | ATL COM server; type library and `.rgs` scripts in its resources |
| `vchathlp.dll` | `0x12000000` | 20 | 3.9 KB | 6, by ordinal only | MFC extension DLL |
| `vchcomp.dll` | `0x13000000` | — | 22 KB | 27 | zlib 1.0.4 (its version strings name it) |
| `vchpng.dll` | `0x14000000` | — | 48 KB | 94 | libpng 0.95; imports 9 functions from `vchcomp.dll` |

\* Ghidra functions, not counting import thunks and exception-unwind stubs.

Which module imports from which:

- `vchat20.exe` imports from `chatwrap.dll` (61), `vchathlp.dll` (#4, #5) and `vcgfx20.dll` (#5, `CreateVCGfx`), so it creates the graphics object directly rather than through COM registration. It also uses `WSOCK32` (only `gethostbyname`, `gethostname`, `htonl`), `WININET` (URL cache and HTTP), `WINMM` and `MSACM32` (wave output and audio conversion), `LZ32`, `ole32`/`OLEAUT32` (`CoCreateInstance`, `LoadTypeLib`), `COMCTL32` image lists and `SHELL32`.
- `vcgfx20.dll` imports from `vchpng.dll` (12 PNG-reading functions) and `vchathlp.dll` (#6).
- `vchpng.dll` imports from `vchcomp.dll` (9 zlib functions).
- `vchat20.exe` does not link DirectDraw or Direct3D directly. The Museum installer ships dgVoodoo 2's `DDraw.dll` and `D3DImm.dll` and an app-local `d3drm.dll` (5.2.3790) next to it. Which module loads them, and when, is still to be traced.

## chatwrap.dll: the IRC layer

Its exports name three classes: `CChatSocket` (135 exports), `CChatChannel` (63) and `CChatMember` (30), plus `ChatInitialize` and `ChatTerminate`. The decorations give every method's parameter and return types (for example `long CChatSocket::SendPrivMessage(char const *, char const *)`). [`include/chatwrap.h`](../include/chatwrap.h) lists all 231 with their addresses. Method names include `Connect`, `Close`, `ChangeNick`, `ListChannels`, `ListXChannelsPICS`, `IsIRCX`, `SendCTCP`, `SendPrivMessage`, `SendPrivMessageList`, `SendMOTDRequest`, `BecomeOperator`, `SetTopic`, `SetMode`, `SetKey`, `SetUserLimit`, `SetSecurity`, `AddBan` and `GetMessageA` (messages are `struct tagCWMSG`, layout not known yet).

Strings and the functions that use them in `vchat20.exe` (addresses are 2.0.0.220):

| String | Function | Inferred meaning |
| --- | --- | --- |
| `v:{-a ` | `0x004060ab` | Finds the world token in a channel topic |
| `PING %s\r\n` | `0x004186d0` | Keep-alive |
| `VERSION Microsoft V-Chat, Version %s` | `0x0040fa4e` | CTCP VERSION reply |
| `CLIENTINFO ACTION CLIENTINFO FINGER PING TIME VERSION` | `0x0040fb04` | CTCP CLIENTINFO reply |
| `VERSION`, `CLIENTINFO` | `0x0040eeac` | CTCP request dispatch |
| `CHANSERV` | `0x0040ee2c` | Recognizes the channel service |
| `Initializing connection: %s`, `&Cookie=` | `0x00427adf` | Connection start-up |
| `Cookie=%d`, `ServerType=%d`, `IsStaging=%d`, `UploadSignature=%d` | `0x004285e3` | Connection settings |
| `\urlava.lst` | `0x004122f7` | List of avatars fetched by URL |

Avatar gesture strings in `vchat20.exe`: "smiles", "waves", "looks sad", "is angry", "shrugs", "flirts", "does something silly". They are the words of the CTCP `ACTION`s that carry gestures between clients; [protocol.md](protocol.md) has the details.

Settings live under `HKCU\Software\Microsoft\V-Chat\2.0`. Files are looked up in `%s\Worlds\%s\{Data,Images,Sounds,Avatars}`, then in `%s\Shared\...` and `%s\Cache`.

## vcgfx20.dll: the graphics library

Its resources hold a 14,440-byte type library (`VCGFX20Lib`) and ATL registry scripts. The type library names four interfaces and their methods. They are read here from its strings; a proper parse of the type library will give the exact signatures and DISPIDs.

- `IVCGfx`: `Initialize`, `CreateScene`, `CreateAvatar`, `CreateRender`, `EnableGraphics`, `GetPalette`
- `IVCScene`: `LoadScene`, `AddAvatar`, `RemoveAvatar`, `GetAvatarByName`, `GetObjectNameAtXY`, `GetLinkInfo`, `SetLinkInfo`, `SaveHotlinks`, `EnableCollisions`
- `IVCAvatar`: `SetPosition`, `GetPosition`, `SetDirection`, `GetDirection`, `PlayGesture`, `SetGestures`, `SetIdleGestures`, `MoveToTarget`, `AnimateToTarget`, `MoveToEntry`, `InFlight`, `SetName`, `ShowAvatar`, `LoadImage`, `ChangeImage`, `HasNamedImage`, `SetAppData`, `GetAppData`
- `IVCRender`: `SetScene`, `SetWindow`, `Render`, `Draw`, `SetFastMode`, `SetTransitionMode`, `AttachAvatarCamera`, `SelectAvatarCamera`, `SelectOverviewCamera`, `SelectCameraView`, `SetCameraTilt`, `GetCameraTilt`, `HandleWindowPaint`, `HandleWindowResize`, `HandleWindowMove`, `HandleWindowActivate`, `HandleWindowPaletteChanged`, `HandleWindowQueryNewPalette`, `HandleDisplayChange`

Parameter names in the type library include `flPosX`/`flPosY`/`flPosZ`, `flDirX`/`flDirY`/`flDirZ`, `flDegrees`, `dwCamera`, `cGestures`, `dwMinPeriod` and `dwMaxPeriod` (idle gestures), and `pwChecksum`.

## vchathlp.dll: the private-avatar codec

These details come from the decompiled code. Exact offsets will be confirmed when the replacement is tested against the original. Avatar Wizard contains the same codec, which settles what it is for: it scrambles and password-locks private avatars (`.vwp`). The full layout is in [formats.md](formats.md#private-avatars-vwp).

- **Keystream:** one 32-bit state. To seed it from a string, start at `0x45A353BA`, and for each character (sign-extended) set the state to `rotl32(state + c, 7)`. Then advance once. Each step is `state = state * 0x41C64E6D + 0x3039` (the classic C `rand()` constants); the keystream byte is the low byte of the new state.
- **Format:** encoded buffers start with the byte `0x01`. A key block sits at one fifth of the buffer's length. It holds a random 5-byte key (each byte 1–254, from `srand(GetTickCount())`), then a 16-bit length and a name of at most 64 characters, both XORed. The payload is XORed with a keystream seeded from the name and one key byte.
- **Exports:** #4 encodes a buffer with a name. #3 decodes into a new buffer and #6 decodes in place (`vcgfx20.dll` imports #6). #5 opens a file and compares the name inside it with a given one. #1 and #2 read a 16-bit value derived from the key, from a buffer and from a file respectively.
- **Errors:** `0x80070057` (`E_INVALIDARG`) and four of its own, `0x83E90001` to `0x83E90004` (buffer too small, file not opened, bad header, bad key block).
- **Use:** the "name" is the avatar's password. Avatar Wizard writes `.vwp` files with it. `vcgfx20.dll` decodes them while loading images, and `vchat20.exe` checks passwords with #5. The 16-bit value from #1 and #2 is a signature derived from the key.
- **Checked:** [`tools/vchathlp_emu.py`](../tools/vchathlp_emu.py) runs this DLL in a CPU emulator. Its exports #1 to #6 agree with OpenVChat's own codec on every shipped avatar. The same harness will test the drop-in replacement.

## The `.wdb` world format

All 53 `world.wdb` files we have start with the stamp `WDBV` and the version `4`: 30 in the Museum installer and 23 in the original release archives. [formats.md](formats.md#worldwdb) now describes the whole format. It was written from V-Chat's own code: `vcgfx20.dll`'s reader (`0x1100e596`, frames at `0x1100ea0d`, meshes at `0x1100f03d`) and Author 1.1's writer (`0x0040a700`). A walker that follows it reads all 53 files to their last byte.

The V-Worlds 1.5 source, which Microsoft published in 2000, has its own reader for the same stamp and version: `vwgcache/readwdb.cpp`. Its layout agrees. That source is under the Microsoft Research Source License, whose terms OpenVChat's Apache-2.0 license cannot take on, so OpenVChat does not use its code.

## Open questions

1. Where DirectDraw, Direct3D and `d3drm.dll` are loaded. `vcgfx20.dll` imports none of them, yet it builds its scenes through Direct3D Retained Mode interfaces, so it must load them at run time.
2. Partly answered in [protocol.md](protocol.md): gestures travel as CTCP `ACTION`s, and places and avatar names as binary `X-VCHAT` CTCP messages. Still open: how the client picks a channel's world, how custom avatar files travel, the private-avatar scrambling, and the layout of `tagCWMSG`.
3. Who calls `vchcomp.dll` other than `vchpng.dll`. Avatar transfers may be compressed.
4. Why `vchat20.exe` imports `WriteProcessMemory`.
