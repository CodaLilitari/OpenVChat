/* Load checks for the vcgfx20 skeleton: exports at the original
 * ordinals, CreateVCGfx contract, QueryInterface/refcounts. The
 * renderer itself is not exercised - it does not exist yet. */
#include <stdio.h>
#include <windows.h>
#define IID_IVCGfx IID_IVCGfx_FromDll
#include "vcgfx20.h"
#undef IID_IVCGfx
/* The IID lives in the DLL; this checker loads dynamically, so it
 * carries its own copy of the constant. */
static const IID IID_IVCGfx = {0xb7500eb9, 0xf34f, 0x11d0,
                               {0x93, 0x32, 0x00, 0xa0, 0xc9, 0x09, 0xfe, 0x5e}};

static int failures = 0;
static void expect(const char *what, int ok)
{
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        failures++;
}

typedef HRESULT (__stdcall *CreateVCGfxFn)(IUnknown **);
typedef HRESULT (__stdcall *DllFn)(void);
typedef HRESULT (__stdcall *GetClassObjectFn)(REFCLSID, REFIID, void **);

int __cdecl main(int argc, char **argv)
{
    const char *dllPath = argc > 1 ? argv[1] : "vcgfx20.dll";
    HMODULE dll = LoadLibraryA(dllPath);
    expect("LoadLibrary vcgfx20.dll", dll != NULL);
    if (!dll)
        return failures;

    CreateVCGfxFn create =
        (CreateVCGfxFn)GetProcAddress(dll, "CreateVCGfx");
    FARPROC byOrdinal = GetProcAddress(dll, MAKEINTRESOURCEA(5));
    expect("CreateVCGfx resolves by name and by ordinal 5",
           create != NULL && (FARPROC)create == byOrdinal);
    DllFn canUnload = (DllFn)GetProcAddress(dll, "DllCanUnloadNow");
    GetClassObjectFn getClass =
        (GetClassObjectFn)GetProcAddress(dll, "DllGetClassObject");
    expect("COM glue exports resolve",
           canUnload && getClass &&
           GetProcAddress(dll, "DllRegisterServer") &&
           GetProcAddress(dll, "DllUnregisterServer"));

    expect("CreateVCGfx(NULL) is E_FAIL", create(NULL) == E_FAIL);
    IUnknown *unk = NULL;
    expect("CreateVCGfx succeeds", create(&unk) == S_OK && unk != NULL);
    if (!unk)
        return failures;
    expect("DllCanUnloadNow is S_FALSE with a live object",
           canUnload() == S_FALSE);

    IVCGfx *gfx = NULL;
    expect("QueryInterface(IID_IVCGfx) returns the object",
           unk->QueryInterface(IID_IVCGfx, (void **)&gfx) == S_OK &&
           gfx == (IVCGfx *)unk);
    void *bogus = (void *)1;
    static const IID IID_Bogus = {0xdeadbeef, 0, 0,
                                  {0, 0, 0, 0, 0, 0, 0, 1}};
    expect("QueryInterface(unknown) is E_NOINTERFACE with NULL out",
           unk->QueryInterface(IID_Bogus, &bogus) == E_NOINTERFACE &&
           bogus == NULL);
    expect("QueryInterface(NULL) is E_POINTER",
           unk->QueryInterface(IID_IVCGfx, NULL) == E_POINTER);
    expect("stub methods beyond Init are E_NOTIMPL",
           gfx->Method3() == E_NOTIMPL && gfx->Method8() == E_NOTIMPL);
    expect("Init (slot 4) is S_OK", gfx->Method4() == S_OK);

    void *factory = (void *)1;
    expect("DllGetClassObject is honestly CLASS_E_CLASSNOTAVAILABLE",
           getClass(IID_IVCGfx, IID_IUnknown, &factory) ==
               CLASS_E_CLASSNOTAVAILABLE && factory == NULL);

    gfx->Release(); /* the QueryInterface reference */
    ULONG left = unk->Release();
    expect("final Release destroys", left == 0);
    expect("DllCanUnloadNow is S_OK once empty", canUnload() == S_OK);
    FreeLibrary(dll);
    printf(failures ? "%d FAILURES\n" : "ALL PASS\n", failures);
    return failures;
}
