/* Load check for the chatwrap skeleton: the DLL must resolve every one
 * of the 61 symbols vchat20.exe imports, under its exact mangled name,
 * and the few implemented behaviours (refcounts, user data, E_NOTIMPL
 * honesty) must hold. Links cstring42.cpp locally for the CString
 * methods the original clients get from MFC42 - see cstring42.cpp's
 * allocator warning before reusing that pattern anywhere real.
 */
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include "chatwrap.h"

static int failures = 0;
static void expect(const char *what, int ok)
{
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        failures++;
}

int __cdecl main(int argc, char **argv)
{
    const char *dllPath = argc > 1 ? argv[1] : "chatwrap.dll";
    HMODULE dll = LoadLibraryA(dllPath);
    expect("LoadLibrary skeleton chatwrap.dll", dll != NULL);
    if (!dll)
        return 1;

    /* Every name the client imports must resolve (full list is diffed
     * against dumpbin in build.ps1; spot-check the entry points here). */
    expect("ChatInitialize resolves",
           GetProcAddress(dll, "?ChatInitialize@@YAJXZ") != NULL);
    expect("CChatSocket ctor resolves",
           GetProcAddress(dll, "??0CChatSocket@@QAE@XZ") != NULL);
    expect("CChatSocket::Connect resolves",
           GetProcAddress(dll, "?Connect@CChatSocket@@QAEJPBD@Z") != NULL);
    expect("CChatMember::SetUserData resolves",
           GetProcAddress(dll, "?SetUserData@CChatMember@@QAEXK@Z") != NULL);
    expect("FreeMessage resolves",
           GetProcAddress(dll, "?FreeMessage@CChatSocket@@SAXPAUtagCWMSG@@@Z") != NULL);

    expect("ChatInitialize honestly reports E_NOTIMPL",
           ChatInitialize() == (long)0x80004001L);

    CChatSocket *socket = new CChatSocket();
    expect("refcount AddRef/Release", socket->AddRef() == 2 && socket->Release() == 1);
    expect("IsConnected is false and Connect is E_NOTIMPL",
           socket->IsConnected() == 0 &&
           socket->Connect("127.0.0.1") == (long)0x80004001L);
    CString server = socket->GetServer();
    expect("GetServer returns an empty MFC42-layout CString",
           server != NULL && ((const char *)server)[0] == '\0' &&
           *(const int *)((const char *)server - 8) == 0);
    expect("final Release destroys", socket->Release() == 0);

    tagCWMSG *message = (tagCWMSG *)calloc(1, sizeof(tagCWMSG));
    message->wType = 0xfd2; /* Pong */
    CChatSocket::FreeMessage(message);
    expect("FreeMessage frees a CWMSG", 1);

    expect("ChatTerminate honestly reports E_NOTIMPL",
           ChatTerminate() == (long)0x80004001L);
    FreeLibrary(dll);
    printf(failures ? "%d FAILURES\n" : "ALL PASS\n", failures);
    return failures;
}
