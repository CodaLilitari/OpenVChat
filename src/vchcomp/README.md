# vchcomp.dll drop-in (Phase 2)

V-Chat ships zlib 1.0.4 renamed to `vchcomp.dll` (27 stdcall exports).
This folder rebuilds it from the era-correct upstream source so the
replacement matches the original's export surface exactly.

## Build

```powershell
src\vchcomp\build.ps1
```

The script downloads `zlib-1.0.4.tar.gz` from zlib.net's fossil archive
(SHA-256 pinned in the script; delete `build\cache` to refetch), extracts
it under `build\`, compiles a 32-bit DLL with `/Gz` (stdcall by default,
as in 1998 — 1.0.4's definitions carry no `WINAPI` of their own, so
`-DZLIB_DLL` would clash with its header) and a `.def` that exports the
decorated `_name@N` spellings `vchpng.dll` imports by name, then:

- diffs `dumpbin /exports` against `expected-exports.txt`, transcribed
  from the original `vchcomp.dll` 2.0.0.220 — any drift fails the build;
- runs `check.exe`: known `adler32`/`crc32` values, a compress/uncompress
  round trip, and inflating a stream produced by modern Python zlib.

zlib 1.0.4 is © Jean-loup Gailly and Mark Adler under the zlib license
(see the tarball's README); no zlib source is vendored in this repo.

## Use

Put `build\vchcomp.dll` beside the program that loads it (`vcgfx20.dll`
imports it for PNG, via `vchpng.dll`) instead of replacing anything in
System32. Compressed output need not be byte-identical to the original's —
inflating each other's streams is the contract, and `check.exe` proves
the modern side of it; the live test proves the 1998 side.
