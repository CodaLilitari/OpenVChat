# chatwrap.dll drop-in (Phase 2, skeleton)

**Status: loadable skeleton, no networking.** This builds a 32-bit
`chatwrap.dll` exporting the 61 symbols `vchat20.exe` imports, under
their exact MSVC mangled names, so the client can load it. Everything
that would touch a socket returns `E_NOTIMPL` (0x80004001) rather than
pretending to work. The full inventory and build order are in
[docs/chatwrap-dropin-plan.md](../../docs/chatwrap-dropin-plan.md).

## Build

```powershell
src\chatwrap\build.ps1
```

That compiles the DLL, diffs `dumpbin /exports` against
`expected-imports.txt` (the client's 61 imports, mangled), then runs
`check.exe`: `LoadLibrary`, symbol resolution, refcounts, an
MFC42-layout empty `CString`, and honest `E_NOTIMPL` from
`ChatInitialize`/`Connect`/`ChatTerminate`.

## Files

- `chatwrap.h` — the recovered declarations (61 methods across
  `CChatSocket`/`CChatChannel`/`CChatMember`, `tagCWMSG`, `ChatStatus`).
  Keep signatures byte-exact: the mangling is the ABI.
- `chatwrap.cpp` — the stubs. Real behaviour lands here in the plan's
  order (socket core against miniircd first).
- `cstring42.cpp` — the MFC 4.2-layout `CString` subset. Read its
  allocator warning before returning non-empty strings to real callers.
- `expected-exports.txt` — all 231 original exports (ordinal + name),
  for the day the skeleton grows past the client's 61.
- `expected-imports.txt` — the 61 this skeleton exports today.
