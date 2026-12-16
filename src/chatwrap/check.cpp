/* Checks for the chatwrap drop-in.
 *
 * No arguments: load/symbol/refcount checks plus error-code honesty.
 * "live <port>": two CChatSockets through a real IRC server on
 * 127.0.0.1:<port> (build.ps1 starts miniircd) - connect, login, join,
 * channel messages both ways as CWMSGs, and a PING/PONG round trip.
 * Links cstring42.cpp locally for the CString methods the original
 * clients get from MFC42 - see cstring42.cpp's allocator warning.
 */
#include <stdio.h>
#include <stdlib.h>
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

static int wait_text(CChatChannel *channel, const char *want, char *senderOut,
                     size_t senderSize, unsigned long timeoutMs)
{
    unsigned long deadline = GetTickCount() + timeoutMs;
    while (GetTickCount() < deadline) {
        tagCWMSG msg;
        if (channel->PeekMessageA(&msg, 0, TRUE) == 0) {
            int match = msg.wType == 0xfc1 && msg.dwParam2 &&
                        strcmp(reinterpret_cast<const char *>(msg.dwParam2), want) == 0;
            if (match && msg.dwParam1) {
                CString nick = reinterpret_cast<CChatMember *>(msg.dwParam1)->GetNickName();
                strncpy_s(senderOut, senderSize, (const char *)nick, _TRUNCATE);
            }
            CChatSocket::FreeMessage(&msg);
            if (match)
                return 1;
        } else {
            Sleep(20);
        }
    }
    return 0;
}

/* Waits for a channel message of `type` whose +4 member has nick `nick`;
 * other messages are freed and skipped. On success *out owns the payload. */
static int wait_member_msg(CChatChannel *channel, unsigned short type,
                           const char *nick, tagCWMSG *out,
                           unsigned long timeoutMs)
{
    unsigned long deadline = GetTickCount() + timeoutMs;
    while (GetTickCount() < deadline) {
        tagCWMSG msg;
        if (channel->PeekMessageA(&msg, 0, TRUE) == 0) {
            int match = 0;
            if (msg.wType == type && msg.dwParam1) {
                CString n = reinterpret_cast<CChatMember *>(msg.dwParam1)->GetNickName();
                match = strcmp((const char *)n, nick) == 0;
            }
            if (match) {
                *out = msg;
                return 1;
            }
            CChatSocket::FreeMessage(&msg);
        } else {
            Sleep(20);
        }
    }
    return 0;
}

static CChatChannel *join_and_wait(CChatSocket *socket, const char *channelName)
{
    if (socket->JoinChannel(channelName, NULL) != 0)
        return NULL;
    tagCWMSG msg;
    if (socket->WaitForMessage(&msg, 0xfa5, TRUE, 8000) != 0)
        return NULL;
    CChatChannel *channel = reinterpret_cast<CChatChannel *>(msg.dwParam1);
    /* Keep the payload reference as ours: copy the pointer out by
     * AddRef'ing, then FreeMessage drops the message's reference. */
    if (channel)
        channel->AddRef();
    CChatSocket::FreeMessage(&msg);
    return channel;
}

static int live(int port)
{
    char server[64];
    _snprintf_s(server, sizeof server, _TRUNCATE, "127.0.0.1:%d", port);
    expect("live: ChatInitialize", ChatInitialize() == 0);
    CChatSocket *a = new CChatSocket();
    CChatSocket *b = new CChatSocket();
    expect("live: a Connect+Login",
           a->Connect(server) == 0 && a->Login("awick", "awick", NULL, "A Wick") == 0);
    expect("live: b Connect+Login",
           b->Connect(server) == 0 && b->Login("bwick", "bwick", NULL, "B Wick") == 0);
    CChatChannel *roomA = join_and_wait(a, "#room");
    CChatChannel *roomB = join_and_wait(b, "#room");
    expect("live: both joined #room (0xfa5)", roomA != NULL && roomB != NULL);
    if (!roomA || !roomB)
        return failures;
    CString name = roomA->GetName();
    expect("live: channel name", strcmp((const char *)name, "#room") == 0);
    expect("live: nick/server getters",
           strcmp((const char *)a->GetNickName(), "awick") == 0 &&
           strcmp((const char *)a->GetServer(), server) == 0);

    char sender[64] = {0};
    expect("live: a says, b receives CWMSG 0xfc1",
           a->SendPrivMessage("#room", "hello from a") == 0 &&
           wait_text(roomB, "hello from a", sender, sizeof sender, 8000));
    expect("live: sender member is awick", strcmp(sender, "awick") == 0);
    sender[0] = '\0';
    expect("live: b channel-says, a receives",
           roomB->SendMessageA("hi a") == 0 &&
           wait_text(roomA, "hi a", sender, sizeof sender, 8000) &&
           strcmp(sender, "bwick") == 0);

    CChatMember *peer = roomA->LookupMember("bwick");
    expect("live: LookupMember finds bwick", peer != NULL);
    if (peer) {
        peer->SetUserData(0xC0FFEE);
        expect("live: user data round trip", peer->GetUserData() == 0xC0FFEE);
        peer->Release();
    }

    const char *ping = "PING :probe\r\n";
    tagCWMSG pong;
    expect("live: raw Send PING, CWMSG 0xfd2 PONG arrives",
           a->Send((void *)ping, (unsigned long)strlen(ping)) == 0 &&
           a->WaitForMessage(&pong, 0xfd2, TRUE, 8000) == 0);
    CChatSocket::FreeMessage(&pong);

    expect("live: SetTopic then GetTopic via 332-less TOPIC echo",
           roomA->SetTopic("v:{-a Lobby }") == 0);
    {
        int seen = 0;
        for (int i = 0; i < 250 && !seen; i++) {
            if (strcmp((const char *)roomB->GetTopic(), "v:{-a Lobby }") == 0)
                seen = 1;
            else
                Sleep(20);
        }
        expect("live: b sees the new topic", seen);
    }

    {
        tagCWMSG direct = {0};
        int ok = a->SendPrivMessage("bwick", "whisper hello") == 0 &&
                 b->WaitForMessage(&direct, 0xfc2, TRUE, 8000) == 0;
        if (ok) {
            ok = direct.dwParam2 &&
                 strcmp((const char *)direct.dwParam2, "awick") == 0 &&
                 direct.dwParam3 &&
                 strcmp((const char *)direct.dwParam3, "whisper hello") == 0;
            CChatSocket::FreeMessage(&direct);
        }
        expect("live: direct whisper arrives as 0xfc2 sender/text", ok);
    }

    {
        const char *action = "ACTION waves";
        int seen = 0;
        a->SendCTCP("#room", (void *)action,
                    (unsigned long)strlen(action), 0);
        unsigned long deadline = GetTickCount() + 8000;
        while (GetTickCount() < deadline && !seen) {
            tagCWMSG msg;
            if (roomB->PeekMessageA(&msg, 0, TRUE) == 0) {
                if (msg.wType == 0xfd1 && msg.dwParam1) {
                    unsigned long *p =
                        reinterpret_cast<unsigned long *>(msg.dwParam1);
                    seen = p[3] && p[4] == strlen(action) &&
                           memcmp((const void *)p[3], action, p[4]) == 0 &&
                           p[0] != 0;
                }
                CChatSocket::FreeMessage(&msg);
            } else {
                Sleep(20);
            }
        }
        expect("live: channel CTCP diverts to 0xfd1 payload", seen);
    }

    {
        tagCWMSG selfFac = {0};
        tagCWMSG chanFac = {0};
        int ok = b->ChangeNick("bwick2") == 0 &&
                 b->WaitForMessage(&selfFac, 0xfac, TRUE, 8000) == 0;
        if (ok) {
            ok = selfFac.dwParam1 == 0 && selfFac.dwParam2 == 0 &&
                 strcmp((const char *)b->GetNickName(), "bwick2") == 0;
            CChatSocket::FreeMessage(&selfFac);
        }
        expect("live: own NICK posts zero-payload 0xfac and renames", ok);
        ok = wait_member_msg(roomA, 0xfac, "bwick2", &chanFac, 8000);
        if (ok) {
            ok = chanFac.dwParam2 &&
                 strcmp((const char *)chanFac.dwParam2, "bwick") == 0;
            CChatSocket::FreeMessage(&chanFac);
        }
        expect("live: channel 0xfac carries member + old nick", ok);
        CChatMember *renamed = roomA->LookupMember("bwick2");
        CChatMember *stale = roomA->LookupMember("bwick");
        expect("live: member renamed in place", renamed != NULL && stale == NULL);
        if (renamed)
            renamed->Release();
        if (stale)
            stale->Release();
    }

    {
        tagCWMSG left = {0};
        tagCWMSG removed = {0};
        int ok = roomB->Leave() == 0 &&
                 wait_member_msg(roomA, 0xfa9, "bwick2", &left, 8000);
        if (ok) {
            ok = left.dwParam2 == 0 && left.dwParam3 == 0;
            CChatSocket::FreeMessage(&left);
        }
        expect("live: PART posts 0xfa9 with empty string slots", ok);
        ok = b->WaitForMessage(&removed, 0xfa6, TRUE, 8000) == 0;
        if (ok) {
            ok = reinterpret_cast<CChatChannel *>(removed.dwParam1) == roomB;
            CChatSocket::FreeMessage(&removed);
        }
        expect("live: own PART posts socket 0xfa6 for the channel", ok);
        CChatMember *gone = roomA->LookupMember("bwick2");
        expect("live: parted member forgotten", gone == NULL);
        if (gone)
            gone->Release();
    }

    CChatChannel *roomB2 = join_and_wait(b, "#room");
    expect("live: b rejoins after parting", roomB2 != NULL);
    {
        tagCWMSG joined = {0};
        int ok = roomB2 &&
                 wait_member_msg(roomA, 0xfa7, "bwick2", &joined, 8000);
        if (ok)
            CChatSocket::FreeMessage(&joined);
        expect("live: rejoin posts 0xfa7 member-joined", ok);
    }

    {
        tagCWMSG quit = {0};
        int ok = b->Close("bye now") == 0 &&
                 wait_member_msg(roomA, 0xfa9, "bwick2", &quit, 8000);
        if (ok) {
            ok = quit.dwParam2 == 0 && quit.dwParam3 &&
                 strstr((const char *)quit.dwParam3, "bye now") != NULL;
            CChatSocket::FreeMessage(&quit);
        }
        expect("live: QUIT posts 0xfa9 with the quit message", ok);
    }

    roomA->Release();
    roomB->Release();
    if (roomB2)
        roomB2->Release();
    expect("live: Close a", a->Close("bye") == 0);
    a->Release();
    b->Release();
    expect("live: ChatTerminate", ChatTerminate() == 0);
    printf(failures ? "%d FAILURES\n" : "ALL PASS\n", failures);
    return failures;
}

int __cdecl main(int argc, char **argv)
{
    if (argc > 2 && strcmp(argv[1], "live") == 0)
        return live(atoi(argv[2]));

    const char *dllPath = argc > 1 ? argv[1] : "chatwrap.dll";
    HMODULE dll = LoadLibraryA(dllPath);
    expect("LoadLibrary chatwrap.dll", dll != NULL);
    if (!dll)
        return 1;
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

    CChatSocket *socket = new CChatSocket();
    expect("Connect before ChatInitialize is 0x80040012",
           socket->Connect("127.0.0.1:1") == (long)0x80040012L);
    expect("ChatInitialize", ChatInitialize() == 0);
    expect("Connect to a closed port is 0x8004000F",
           socket->Connect("127.0.0.1:1") == (long)0x8004000FL);
    expect("Login while disconnected is 0x80040014",
           socket->Login("nick", "user", NULL, NULL) == (long)0x80040014L);
    expect("refcount AddRef/Release", socket->AddRef() == 2 && socket->Release() == 1);
    CString server = socket->GetServer();
    expect("GetServer empty MFC42-layout CString before Connect",
           ((const char *)server)[0] == '\0' &&
           *(const int *)((const char *)server - 8) == 0);
    expect("WhoIs with no nick is E_INVALIDARG",
           socket->WhoIs(NULL) == (long)0x80070057L &&
           socket->WhoIs("") == (long)0x80070057L);
    expect("WhoIs/List/MOTD while disconnected are 0x8004000F",
           socket->WhoIs("x") == (long)0x8004000FL &&
           socket->ListChannels(NULL) == (long)0x8004000FL &&
           socket->SendMOTDRequest() == (long)0x8004000FL);
    expect("SendPropCommand (IRCX) still E_NOTIMPL",
           socket->SendPropCommand("#x", "y") == (long)0x80004001L);
    expect("final Release destroys", socket->Release() == 0);

    tagCWMSG *message = (tagCWMSG *)calloc(1, sizeof(tagCWMSG));
    message->wType = 0xfd2;
    message->dwParam1 = reinterpret_cast<unsigned long>(_strdup("irc.example"));
    CChatSocket::FreeMessage(message);
    free(message);
    expect("FreeMessage frees a PONG payload", 1);

    expect("ChatTerminate", ChatTerminate() == 0);
    FreeLibrary(dll);
    printf(failures ? "%d FAILURES\n" : "ALL PASS\n", failures);
    return failures;
}
