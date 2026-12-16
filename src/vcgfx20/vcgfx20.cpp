/* OpenVChat drop-in skeleton for vcgfx20.dll.
 *
 * Loadable, registers nothing, renders nothing: CreateVCGfx returns a
 * stub IVCGfx whose Init (vtable slot 4, the one CreateVCGfx itself
 * calls) succeeds and whose other methods return E_NOTIMPL. The
 * point is a DLL the real client can load and start against, so the
 * live session can observe the actual call sequence before any
 * renderer work is attempted (docs/vcgfx20-assessment.md).
 *
 * Export and object semantics follow the decompiled original:
 * CreateVCGfx(NULL) is E_FAIL; the object is AddRef'd once on the
 * way out; QueryInterface accepts IUnknown and IID_IVCGfx only.
 * DllGetClassObject honestly reports CLASS_E_CLASSNOTAVAILABLE -
 * the client uses CreateVCGfx directly, never CoCreateInstance.
 */
#include <windows.h>
#include <new>
#include "vcgfx20.h"

/* {B7500EB9-F34F-11D0-9332-00A0C909FE5E} */
extern "C" const IID IID_IVCGfx = {0xb7500eb9, 0xf34f, 0x11d0,
                                   {0x93, 0x32, 0x00, 0xa0, 0xc9, 0x09, 0xfe, 0x5e}};

static volatile long g_objects = 0;

class CVCGfx : public IVCGfx {
public:
    CVCGfx() : m_refCount(0) { InterlockedIncrement(&g_objects); }
    ~CVCGfx() { InterlockedDecrement(&g_objects); }

    HRESULT __stdcall QueryInterface(REFIID riid, void **ppv) override
    {
        if (!ppv)
            return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IVCGfx) {
            *ppv = static_cast<IVCGfx *>(this);
            AddRef();
            return S_OK;
        }
        *ppv = NULL;
        return E_NOINTERFACE;
    }
    ULONG __stdcall AddRef(void) override
    {
        return static_cast<ULONG>(InterlockedIncrement(&m_refCount));
    }
    ULONG __stdcall Release(void) override
    {
        long left = InterlockedDecrement(&m_refCount);
        if (left == 0)
            delete this;
        return static_cast<ULONG>(left);
    }

    HRESULT __stdcall Method3() override { return E_NOTIMPL; }
    HRESULT __stdcall Method4() override { return S_OK; } /* Init */
    HRESULT __stdcall Method5() override { return E_NOTIMPL; }
    HRESULT __stdcall Method6() override { return E_NOTIMPL; }
    HRESULT __stdcall Method7() override { return E_NOTIMPL; }
    HRESULT __stdcall Method8() override { return E_NOTIMPL; }

private:
    volatile long m_refCount;
};

extern "C" HRESULT __stdcall CreateVCGfx(IUnknown **out)
{
    if (!out)
        return E_FAIL;
    CVCGfx *obj = new (std::nothrow) CVCGfx();
    if (!obj) {
        *out = NULL;
        return E_FAIL;
    }
    HRESULT hr = obj->Method4();
    if (FAILED(hr)) {
        delete obj;
        *out = NULL;
        return hr;
    }
    *out = obj;
    obj->AddRef();
    return hr;
}

extern "C" HRESULT __stdcall DllGetClassObject(REFCLSID, REFIID, void **ppv)
{
    if (!ppv)
        return E_POINTER;
    *ppv = NULL;
    return CLASS_E_CLASSNOTAVAILABLE;
}

extern "C" HRESULT __stdcall DllCanUnloadNow(void)
{
    return g_objects == 0 ? S_OK : S_FALSE;
}

extern "C" HRESULT __stdcall DllRegisterServer(void) { return S_OK; }
extern "C" HRESULT __stdcall DllUnregisterServer(void) { return S_OK; }

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *)
{
    if (reason == DLL_PROCESS_ATTACH)
        DisableThreadLibraryCalls(instance);
    return TRUE;
}
