# vchathlp.dll drop-in (Phase 2, first module)

A plain-C replacement for V-Chat 2.0.0.220's `vchathlp.dll`, the
private-avatar (`.vwp`) codec. It exports the same six `__cdecl` functions
at the same ordinals (`vchathlp.def`, all `NONAME`, as the original):

| Ordinal | Does |
| --- | --- |
| 1 | 16-bit signature of a buffer |
| 2 | 16-bit signature of a file (0 on failure) |
| 3 | Decode into a new buffer (NULL queries the size) |
| 4 | Encode with a password (NULL queries the size; key from `GetTickCount`) |
| 5 | File password check: 0 yes, 1 no, negative error |
| 6 | Decode in place (what `vcgfx20.dll` calls; also yields the signature) |

The format is [docs/formats.md](../../docs/formats.md#private-avatars-vwp);
the semantics follow [`python/vchatfmt/vwp.py`](../../python/vchatfmt/vwp.py),
which [`tools/vchathlp_emu.py`](../../tools/vchathlp_emu.py) has already
checked against the original DLL in an emulator. Error values are the
original's HRESULTs.

Build (32-bit, Visual Studio x86 tools):

```bat
src\vchathlp\build.bat
```

That compiles `build\vchathlp.dll`, lists its exports, then builds and runs
`build\check.exe`, which verifies every export against bytes the original
encoder produced (the `test_formats.py` fixture: tick 1, password `pw`,
signature `0x19DE`).

To use it: keep your own `vchathlp.dll` safe, put this build where the
original was loaded from (beside `vchat20.exe`/`vcgfx20.dll`, which Windows
searches first), and run the client. Swapping it system-wide is not needed
and not advised. This DLL will also host the Phase 3 hook engine later;
today it is only the codec.
