# `libvchat`

Portable 64-bit C++17 library implementing Microsoft V-Chat 2.0's file formats and IRC protocol (`vchatfmt` core port, Lane A).

## Modules

- `vchat/wdb.hpp` — `world.wdb` (WDBV v4) reader, writer, validator, frame tree walker. Preserves exact IEEE-754 float bit patterns (including NaN payloads) and Author light padding bytes so every shipped world round-trips byte-for-byte.
- `vchat/avatar.hpp` — 20-frame 128×128 avatar strips, transparency checks, Avatar Wizard slot map, and all 12 V-Chat 2.0 gesture timelines (`timeline_bytes()` matches `vchat20.exe` at `0x6EA60` and `AvaWiz2.exe` at `0x11B88` byte-for-byte).
- `vchat/vwp.hpp` — Private avatar (`.vwp`) LCG keystream codec, password reader, and 16-bit signature matching `vchathlp.dll`.
- `vchat/palette.hpp` — Microsoft RIFF `PAL ` v0x300 world palettes (`world.pal`), preserving extra/trailing chunks and RIFF size.
- `vchat/hotlinks.hpp` — `hotlinks.txt` (`URL` and `VCHAT` portal) strict parser and writer.
- `vchat/gif.hpp` — GIF87a/GIF89a LZW reader (including interlacing and GCE transparency) and writer for world textures.
- `vchat/png8.hpp` — 8-bit indexed PNG reader/writer (all 5 filters, CRC32, `pHYs`, `tRNS`) plus a general RGBA PNG decoder for optional 32-bit HD packs.
- `vchat/chatproto.hpp` — `X-VCHAT` binary CTCP messages (Place, Public Avatar, Private Avatar keystream), double-level CTCP quoting, gesture `/me` actions, and `v:{-a <world>}` topic parser.
- `vchat/letters.hpp` — Text in UTF-8 and in Windows' code pages (874, 1250–1258): which one some bytes are in, and which one to write so that an original V-Chat can show it.
- `vchat/worldfolder.hpp` — Case-insensitive world/avatar/texture folder discovery, world-space frame transforms, viewpoints (`avatar`/`camera1`), `ANIMffpp` parser, and 2D collision wall clipping.

## Build & test

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

To also verify byte-for-byte round-trips against your own V-Chat installation or extracted Museum suite:

```bash
OPENVCHAT_ORIGINALS=/path/to/V-Chat ctest --test-dir build -C Release --output-on-failure -V
```
