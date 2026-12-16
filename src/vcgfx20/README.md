# vcgfx20.dll drop-in (Phase 2, skeleton)

**Status: loadable skeleton only. It renders nothing.** Builds a
32-bit `vcgfx20.dll` with the original's five exports at their
original ordinals (`DllCanUnloadNow` 1, `DllGetClassObject` 2,
`DllRegisterServer` 3, `DllUnregisterServer` 4, `CreateVCGfx` 5 —
the client binds `CreateVCGfx` by ordinal). `CreateVCGfx` returns a
stub `IVCGfx` (IID `{B7500EB9-F34F-11D0-9332-00A0C909FE5E}`) whose
Init slot succeeds and whose other five methods return `E_NOTIMPL`;
`DllGetClassObject` honestly returns `CLASS_E_CLASSNOTAVAILABLE`
(the client uses `CreateVCGfx` directly, never `CoCreateInstance`).

Why a skeleton: `vcgfx20` is an MFC COM server wrapping a GDI
software 3D renderer plus scene/avatar classes — the largest
Phase-2 item, with no differential test short of the real client.
This stub exists so the live swap session can watch how far the
client gets and in what order it calls in, which is the cheapest
specification for real renderer work after that. Full assessment:
[docs/vcgfx20-assessment.md](../../docs/vcgfx20-assessment.md).

## Build

`build.ps1` (PowerShell; needs Visual Studio with x86 C++ tools)
builds `build\vcgfx20.dll`, diffs its exports against the
expected five with dumpbin, and runs `check.exe` (load, ordinal-5
binding, CreateVCGfx contract, QueryInterface/refcounts).
