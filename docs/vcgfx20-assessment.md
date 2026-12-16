# vcgfx20.dll drop-in assessment

**Verdict: do not start the renderer yet.** A loadable COM skeleton
is cheap, but `vcgfx20` is a full GDI software 3D renderer plus a
scene/avatar object model — the largest Phase-2 item by an order of
magnitude, and the one with no differential test short of the real
client. Sequence it after the live swap session proves the drop-in
approach end-to-end (chatwrap first), exactly as the D3DRM verdict
sequenced renderer work in V-Worlds. Evidence below is from the
shipped 2.0.0.220 binaries and the workbench decompilation
(no Microsoft binaries in this repo; hashes in HANDOFF/source docs).

## What it is

- A **COM in-process server**, not a flat C/C++ API like chatwrap.
  Exports (5): `CreateVCGfx`, `DllGetClassObject`,
  `DllCanUnloadNow`, `DllRegisterServer`, `DllUnregisterServer`.
  `vchat20.exe` imports exactly one symbol from it, ordinal #5
  (`CreateVCGfx`), and gets everything else through COM.
- **No Direct3D/DirectDraw.** Imports are MFC42 (115), GDI32 (23),
  USER32, KERNEL32, MSVCRT, ole32/OLEAUT32, plus our other drop-in
  targets `vchpng.dll` (12 imports) and `vchathlp.dll` (1). Rendering
  is a software rasterizer over DIB sections (`CreateDIBSection`,
  `StretchDIBits`, `GetDIBColorTable`), with a `WORLD.PAL` palette.
- Four registered classes (registry strings): **VCGfx Class**,
  **VCRender Class**, **VCScene Class**, **VCAvatar Class**.
- `CreateVCGfx(IUnknown **out)` constructs a 0x40-byte object and
  immediately calls vtable slot 4 (an Init that must succeed or the
  object is destroyed). Its `QueryInterface` accepts `IUnknown` and
  IID `{B7500EB9-F34F-11D0-9332-00A0C909FE5E}`. The `IVCGfx` vtable
  has **9 entries** (3 `IUnknown` + 6 methods); the real surface is
  the objects it factories out (renderer/scene/avatar), whose
  vtables and semantics are unrecovered.
- Size: 699 functions, ~76 KB of code in the decompilation census —
  comparable to chatwrap in bulk, but almost entirely unnamed
  (`FUN_…`), so there is no symbol map to recover semantics from,
  only behavior.

## What a drop-in takes

| Stage | Shape | Relative cost |
|---|---|---|
| Loadable skeleton | 5 exports, COM registration, `CreateVCGfx` returning a stub `IVCGfx` | Small — one slice, like the chatwrap skeleton |
| Client starts | Init (slot 4) + factory methods returning renderer/scene/avatar stubs | Medium — needs each class's vtable recovered from the decomp |
| Client renders | World/scene loading, avatar compositing (via vchpng), palette, software polygon rasterizer pixel-comparable to 1998 output | **Largest Phase-2 item** — a renderer reimplementation, verifiable only in the real client |

Two structural risks chatwrap did not have:

1. **MFC42 COM.** The original is an MFC `COleObjectFactory` module;
   a drop-in must either link MFC the same way or hand-roll the COM
   glue so registration and class-factory behavior match what the
   client (also MFC) expects.
2. **No oracle.** chatwrap could be diffed against miniircd wire
   traffic message-by-message. A renderer can only be judged by
   running `vchat20.exe` against it and comparing frames — which is
   the live session we have not done yet.

## Recommendation

1. **Live swap session first** (plan step 5): prove `vchathlp`,
   `vchcomp`, `vchpng` and now-complete `chatwrap` against the real
   client on a local server. That session also reveals how the
   client drives `IVCGfx` (call order, HWND/DIB expectations),
   which is the cheapest possible specification for stage 2 above.
2. Then a **skeleton slice** (`src/vcgfx20/`): exports, registration
   strings/CLSIDs from the binary, `CreateVCGfx` + stub vtables for
   the four classes, load-checked like the chatwrap skeleton was.
3. Renderer behavior only after the skeleton loads in the client
   and its Init call sequence is observed. Budget it as its own
   project, not a slice.
