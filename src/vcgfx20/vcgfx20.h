/* OpenVChat drop-in skeleton for vcgfx20.dll: recovered surface.
 *
 * vcgfx20 is an MFC COM in-process server (a GDI software renderer);
 * vchat20.exe imports only CreateVCGfx, by ordinal 5, and drives the
 * rest through COM. This header declares just what the binary proves:
 *
 * - 5 exports at their original ordinals (see vcgfx20.def).
 * - IID_IVCGfx {B7500EB9-F34F-11D0-9332-00A0C909FE5E}, read from the
 *   QueryInterface memcmp in the decompilation (the other accepted
 *   IID is IUnknown itself).
 * - The IVCGfx vtable has 9 slots: IUnknown's 3 plus 6 methods whose
 *   names and signatures are NOT recovered. CreateVCGfx calls slot 4
 *   (the second custom method) as an Init and destroys the object if
 *   it returns a failure HRESULT. Slots are declared here with empty
 *   signatures purely so the vtable shape is right; calling them with
 *   real arguments against this skeleton is not yet meaningful.
 *
 * The renderer/scene/avatar classes behind IVCGfx (VCRender,
 * VCScene, VCAvatar in the registry strings) are not declared yet.
 * See docs/vcgfx20-assessment.md for the sequencing rationale.
 */
#pragma once

#include <objbase.h>

/* {B7500EB9-F34F-11D0-9332-00A0C909FE5E} */
extern "C" const IID IID_IVCGfx;

struct IVCGfx : public IUnknown {
    virtual HRESULT __stdcall Method3() = 0;
    /* Slot 4: the Init CreateVCGfx calls before handing the object out. */
    virtual HRESULT __stdcall Method4() = 0;
    virtual HRESULT __stdcall Method5() = 0;
    virtual HRESULT __stdcall Method6() = 0;
    virtual HRESULT __stdcall Method7() = 0;
    virtual HRESULT __stdcall Method8() = 0;
};

extern "C" HRESULT __stdcall CreateVCGfx(IUnknown **out);
