# vchpng.dll drop-in (Phase 2)

V-Chat ships libpng 0.95 renamed to `vchpng.dll` (94 stdcall exports),
linked against `vchcomp.dll` for zlib. This folder rebuilds it from the
era-correct upstream source so the export surface matches exactly.

## Build

```powershell
src\vchpng\build.ps1
```

The script first builds the sibling [`vchcomp`](../vchcomp/) drop-in if
needed (this DLL imports it, as in 1998), downloads `libpng-0.95.tar.gz`
from the libpng archive mirror at OSUOSL (SHA-256 pinned; delete
`build\cache` to refetch), then compiles with `/Gz` and
`_USE_32BIT_TIME_T` — the latter because `png_convert_from_time_t`'s
`@8` decoration encodes the era's 4-byte `time_t`. It then:

- diffs `dumpbin /exports` against `expected-exports.txt`, transcribed
  from the original `vchpng.dll` 2.0.0.220 — any drift fails the build;
- runs `check.exe` against the new DLLs: signature checks, reading a
  known 2×2 paletted PNG through the same calls `vcgfx20.dll` makes
  (`create_read_struct` → `set_read_fn` → `read_info` → `get_IHDR` /
  `get_PLTE` → `read_image`), and a write/re-read round trip.

libpng is © Guy Eric Schalnat, Andreas Dilger and Glenn Randers-Pehrson
under the libpng license (see the tarball); no libpng source is vendored
in this repo.

## Use

Put `build\vchpng.dll` and the sibling `vchcomp.dll` beside the program
that loads them (`vcgfx20.dll`), not in System32.
