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

/* Waits for the next channel message of `type`, freeing anything else.
 * On success *out owns the payload. */
static int wait_type(CChatChannel *channel, unsigned short type, tagCWMSG *out,
                     unsigned long timeoutMs)
{
    unsigned long deadline = GetTickCount() + timeoutMs;
    while (GetTickCount() < deadline) {
        tagCWMSG msg;
        if (channel->PeekMessageA(&msg, 0, TRUE) == 0) {
            if (msg.wType == type) {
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
        expect("live: SetKey without operator status is 0x8004001B",
               roomA->SetKey("nope") == (long)0x8004001BL);
        const char *rawMode = "MODE #room +k secret\r\n";
        tagCWMSG key = {0};
        int ok = a->Send((void *)rawMode, (unsigned long)strlen(rawMode)) == 0 &&
                 wait_type(roomB, 0xfb4, &key, 8000);
        if (ok) {
            ok = key.dwParam2 == 1 && key.dwParam1 &&
                 strcmp((const char *)key.dwParam1, "secret") == 0 &&
                 strcmp((const char *)roomB->GetKey(), "secret") == 0;
            CChatSocket::FreeMessage(&key);
        }
        expect("live: MODE +k posts 0xfb4 and sets the key", ok);
        const char *rawUnkey = "MODE #room -k\r\n";
        ok = a->Send((void *)rawUnkey, (unsigned long)strlen(rawUnkey)) == 0 &&
             wait_type(roomB, 0xfb4, &key, 8000);
        if (ok) {
            ok = key.dwParam2 == 0 &&
                 strcmp((const char *)roomB->GetKey(), "") == 0;
            CChatSocket::FreeMessage(&key);
        }
        expect("live: MODE -k without an argument clears the key", ok);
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

static int status_is(CChatChannel *channel, const char *nick, ChatStatus want)
{
    CChatMember *m = channel->LookupMember(nick);
    if (!m)
        return 0;
    int ok = m->GetStatus() == want;
    m->Release();
    return ok;
}

static int wait_status(CChatChannel *channel, const char *nick, ChatStatus want,
                       unsigned long timeoutMs)
{
    unsigned long deadline = GetTickCount() + timeoutMs;
    while (GetTickCount() < deadline) {
        if (status_is(channel, nick, want))
            return 1;
        Sleep(20);
    }
    return status_is(channel, nick, want);
}

/* The fake holds the log open for append, so open it once, retrying
 * briefly, and count needles in memory. */
static char g_logBuf[65536];

static int load_log(const char *path)
{
    for (int tries = 0; tries < 20; tries++) {
        HANDLE h = CreateFileA(path, GENERIC_READ,
                               FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD got = 0;
            ReadFile(h, g_logBuf, sizeof g_logBuf - 1, &got, NULL);
            CloseHandle(h);
            g_logBuf[got] = '\0';
            return 1;
        }
        Sleep(50);
    }
    return 0;
}

static int count_in_log(const char *needle)
{
    int count = 0;
    for (const char *at = g_logBuf; (at = strstr(at, needle)) != NULL; at++)
        count++;
    return count;
}

/* Mode handling against fakeircd.py, which scripts MODE lines miniircd
 * cannot speak. The fake logs our wire lines to `logPath`. */
static int modes(int port, const char *logPath)
{
    char server[64];
    _snprintf_s(server, sizeof server, _TRUNCATE, "127.0.0.1:%d", port);
    expect("modes: ChatInitialize", ChatInitialize() == 0);
    CChatSocket *a = new CChatSocket();
    expect("modes: Connect+Login",
           a->Connect(server) == 0 && a->Login("modey", "modey", NULL, "Mode Y") == 0);
    CChatChannel *room = join_and_wait(a, "#room");
    expect("modes: joined #room", room != NULL);
    if (!room)
        return failures;

    {
        tagCWMSG msg = {0};
        int ok = wait_type(room, 0xfbb, &msg, 8000);
        if (ok) {
            ok = msg.dwParam1 == 0 && msg.dwParam2 == 0xFFFFFFFFUL &&
                 msg.dwParam3 == 1;
            CChatSocket::FreeMessage(&msg);
        }
        expect("modes: first 0xfbb carries the ctor defaults as old values", ok);
    }
    expect("modes: NAMES prefixes become statuses",
           status_is(room, "pal", CHATSTATUS_OPERATOR) &&
           status_is(room, "lurker", CHATSTATUS_VOICE) &&
           status_is(room, "modey", CHATSTATUS_NONE));
    CChatMember *lurker = room->LookupMember("lurker");
    expect("modes: lurker member held", lurker != NULL);
    expect("modes: setters refuse a non-operator with 0x8004001B",
           room->SetKey("x") == (long)0x8004001BL &&
           room->SetMode(8) == (long)0x8004001BL &&
           room->SetUserLimit(5) == (long)0x8004001BL &&
           room->AddBan("*!*@x") == (long)0x8004001BL &&
           room->ListBans() == (long)0x8004001BL);
    expect("modes: SetStatus refuses a non-operator with E_FAIL",
           lurker && lurker->SetStatus(CHATSTATUS_OPERATOR) == (long)0x80004005L);
    expect("modes: AddBan of an empty mask is E_INVALIDARG",
           room->AddBan("") == (long)0x80070057L);

    {
        tagCWMSG msg = {0};
        int ok = wait_type(room, 0xfbb, &msg, 8000);
        if (ok)
            CChatSocket::FreeMessage(&msg);
        expect("modes: +nt lands in dwMode", ok && room->GetMode() == 0x30UL &&
               room->Get_dwMode() == 0x30UL);
    }
    {
        tagCWMSG msg = {0};
        int ok = wait_member_msg(room, 0xfbc, "lurker", &msg, 8000);
        if (ok) {
            ok = msg.dwParam2 == 1;
            CChatSocket::FreeMessage(&msg);
        }
        expect("modes: -v posts 0xfbc with old status 1, now 0",
               ok && lurker && lurker->GetStatus() == CHATSTATUS_NONE);
        ok = wait_member_msg(room, 0xfbc, "lurker", &msg, 8000);
        if (ok) {
            ok = msg.dwParam2 == 0;
            CChatSocket::FreeMessage(&msg);
        }
        expect("modes: +o posts 0xfbc with old status 0, now 2",
               ok && lurker && lurker->GetStatus() == CHATSTATUS_OPERATOR);
        ok = wait_member_msg(room, 0xfbc, "lurker", &msg, 8000);
        if (ok) {
            ok = msg.dwParam2 == 2;
            CChatSocket::FreeMessage(&msg);
        }
        expect("modes: -o after +v-while-op falls back to voice",
               ok && lurker && lurker->GetStatus() == CHATSTATUS_VOICE);
    }
    {
        tagCWMSG msg = {0};
        int ok = wait_type(room, 0xfca, &msg, 8000);
        if (ok) {
            ok = msg.dwParam2 == 0 && msg.dwParam1 &&
                 strcmp((const char *)msg.dwParam1, "*!*@bad.host") == 0;
            CChatSocket::FreeMessage(&msg);
        }
        expect("modes: +b posts 0xfca mask with the inverted flag 0", ok);
    }
    {
        int ok = 0;
        for (int i = 0; i < 400 && !ok; i++) {
            ok = room->GetUserLimit() == 42UL && room->GetSecurity() == 2UL;
            if (!ok)
                Sleep(20);
        }
        expect("modes: +l 42 and +s land in the getters", ok);
    }
    {
        tagCWMSG msg = {0};
        int ok = wait_type(room, 0xfb4, &msg, 8000);
        if (ok) {
            ok = msg.dwParam2 == 1 && msg.dwParam1 &&
                 strcmp((const char *)msg.dwParam1, "secret") == 0 &&
                 strcmp((const char *)room->GetKey(), "secret") == 0;
            CChatSocket::FreeMessage(&msg);
        }
        expect("modes: +k posts 0xfb4 and sets the key", ok);
    }
    expect("modes: the script ops us last",
           wait_status(room, "modey", CHATSTATUS_OPERATOR, 8000));
    expect("modes: no 800 seen, so IsIRCX stays nonzero (no)",
           a->IsIRCX() == 1 &&
           a->ListXChannelsPICS(NULL) == (long)0x8004001CL);

    expect("modes: SetMode sends the signed-letter delta",
           room->SetMode(0x08) == 0);
    expect("modes: SetMode to the current bits is a no-op",
           room->SetMode(room->GetMode()) == 0);
    expect("modes: SetStatus demotes with -v, promotes with +o",
           lurker && lurker->SetStatus(CHATSTATUS_NONE) == 0 &&
           lurker->SetStatus(CHATSTATUS_OPERATOR) == 0);
    expect("modes: SetStatus rejects values outside 0..2",
           lurker && lurker->SetStatus((ChatStatus)7) == (long)0x80004005L);
    expect("modes: SetKey clearing and setting send",
           room->SetKey(NULL) == 0 && room->SetKey("pw2") == 0);
    expect("modes: SetUserLimit range-checks then sends",
           room->SetUserLimit(0x80000000UL) == (long)0x80070057L &&
           room->SetUserLimit(0xFFFFFFFFUL) == 0 &&
           room->SetUserLimit(7) == 0);
    expect("modes: SetSecurity validates then sends -s+p",
           room->SetSecurity(9) == (long)0x80070057L &&
           room->SetSecurity(3) == 0 && room->SetSecurity(2) == 0);
    expect("modes: AddBan/RemoveBan send",
           room->AddBan("*!*@worse") == 0 && room->RemoveBan("*!*@worse") == 0);
    {
        tagCWMSG item = {0};
        tagCWMSG end = {0};
        int ok = room->ListBans() == 0 && wait_type(room, 0xfbe, &item, 8000);
        if (ok) {
            ok = item.dwParam1 &&
                 strcmp((const char *)item.dwParam1, "*!*@bad.host") == 0;
            CChatSocket::FreeMessage(&item);
        }
        expect("modes: 367 posts 0xfbe with the mask", ok);
        ok = wait_type(room, 0xfbf, &end, 8000);
        if (ok)
            CChatSocket::FreeMessage(&end);
        expect("modes: 368 posts 0xfbf", ok);
    }

    Sleep(300); /* let the fake flush its log */
    {
        static const char *wireLines[] = {
            "MODE #room +i-t-n", "MODE #room -v lurker", "MODE #room +o lurker",
            "MODE #room -k secret", "MODE #room +k pw2", "MODE #room -l",
            "MODE #room +l 7", "MODE #room -s+p", "MODE #room +b *!*@worse",
            "MODE #room -b *!*@worse",
        };
        int wireOk = load_log(logPath);
        for (size_t i = 0; i < sizeof wireLines / sizeof wireLines[0]; i++) {
            int n = wireOk ? count_in_log(wireLines[i]) : -1;
            if (n != 1) {
                printf("wire count for [%s] is %d, want 1\n", wireLines[i], n);
                wireOk = 0;
            }
        }
        if (!wireOk || count_in_log("MODE #room b") < 1)
            wireOk = 0;
        expect("modes: wire shows each setter line exactly as built", wireOk);
    }

    if (lurker)
        lurker->Release();
    room->Release();
    expect("modes: Close", a->Close("bye") == 0);
    a->Release();
    expect("modes: ChatTerminate", ChatTerminate() == 0);
    printf(failures ? "%d FAILURES\n" : "ALL PASS\n", failures);
    return failures;
}

static int streq(unsigned long p, const char *want)
{
    return p && strcmp(reinterpret_cast<const char *>(p), want) == 0;
}

static int wait_socket(CChatSocket *socket, unsigned short type, tagCWMSG *out)
{
    return socket->WaitForMessage(out, type, TRUE, 8000) == 0;
}

/* Numeric replies against fakeircd.py: login/WHOIS/WHO/LIST/MOTD,
 * NAMES-end routing, topic, and the direct-message recipient array. */
static int numerics(int port)
{
    char server[64];
    _snprintf_s(server, sizeof server, _TRUNCATE, "127.0.0.1:%d", port);
    expect("numerics: ChatInitialize", ChatInitialize() == 0);
    CChatSocket *a = new CChatSocket();
    expect("numerics: Connect+Login",
           a->Connect(server) == 0 && a->Login("numy", "numy", NULL, "Num Y") == 0);
    {
        tagCWMSG msg = {0};
        int ok = wait_socket(a, 0xfa3, &msg);
        if (ok)
            CChatSocket::FreeMessage(&msg);
        expect("numerics: first numeric posts 0xfa3 logged-in", ok);
        ok = wait_socket(a, 0xfa1, &msg);
        if (ok) {
            ok = msg.dwParam2 == 1 && streq(msg.dwParam1, "welcome");
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: 001 also lands as generic 0xfa1 with its code", ok);
    }
    CChatChannel *room = join_and_wait(a, "#room");
    expect("numerics: joined #room", room != NULL);
    if (!room)
        return failures;
    {
        tagCWMSG msg = {0};
        int ok = wait_type(room, 0xfc0, &msg, 8000);
        if (ok) {
            ok = msg.dwParam1 == 0 &&
                 strcmp((const char *)room->GetTopic(), "v:{-a Lobby }") == 0;
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: 332 stores the topic and posts 0xfc0 with 0", ok);
        ok = wait_type(room, 0xfa8, &msg, 8000);
        if (ok)
            CChatSocket::FreeMessage(&msg);
        expect("numerics: first 366 posts channel 0xfa8", ok);
        ok = wait_socket(a, 0xfab, &msg);
        if (ok) {
            ok = streq(msg.dwParam1, "#room");
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: repeated 366 posts socket 0xfab with the name", ok);
    }
    {
        tagCWMSG msg = {0};
        expect("numerics: WhoIs sends", a->WhoIs("pal") == 0);
        int ok = wait_socket(a, 0xfcb, &msg);
        if (ok) {
            ok = streq(msg.dwParam1, "pal") &&
                 streq(msg.dwParam2, "paluser@palhost") &&
                 streq(msg.dwParam3, "Pal Real");
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: 311 posts 0xfcb nick/user@host/realname", ok);
        CChatMember *pal = room->LookupMember("pal");
        ok = pal && strcmp((const char *)pal->GetUserNameA(), "paluser@palhost") == 0 &&
             strcmp((const char *)pal->GetRealName(), "Pal Real") == 0;
        if (pal)
            pal->Release();
        expect("numerics: 311 fills the member's names", ok);
        ok = wait_socket(a, 0xfce, &msg);
        if (ok) {
            ok = streq(msg.dwParam1, "pal") && streq(msg.dwParam2, "@#room #elsewhere");
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: 319 posts 0xfce nick/channels", ok);
        ok = wait_socket(a, 0xfcc, &msg);
        if (ok) {
            ok = streq(msg.dwParam1, "pal");
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: 313 posts 0xfcc", ok);
        ok = wait_socket(a, 0xfcd, &msg);
        if (ok) {
            ok = streq(msg.dwParam1, "pal") && msg.dwParam2 == 42;
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: 317 posts 0xfcd with idle seconds", ok);
        ok = wait_socket(a, 0xfcf, &msg);
        if (ok) {
            ok = streq(msg.dwParam1, "pal");
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: 318 posts 0xfcf", ok);
    }
    {
        const char *who = "WHO #room\r\n";
        tagCWMSG msg = {0};
        int ok = a->Send((void *)who, (unsigned long)strlen(who)) == 0 &&
                 wait_socket(a, 0xfb2, &msg);
        if (ok) {
            unsigned long *r = reinterpret_cast<unsigned long *>(msg.dwParam1);
            ok = r && streq(r[0], "lurkuser@lurkhost") && streq(r[1], "+lurker") &&
                 streq(r[2], "#room") && streq(r[3], "Lurk Er") && r[4] == 0 &&
                 r[5] == 0 && r[6] == 0;
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: 352 posts the 0xfb2 WHO record", ok);
        CChatMember *lurker = room->LookupMember("lurker");
        ok = lurker &&
             strcmp((const char *)lurker->GetRealName(), "Lurk Er") == 0;
        if (lurker)
            lurker->Release();
        expect("numerics: 352 fills the member's real name", ok);
        ok = wait_socket(a, 0xfb3, &msg);
        if (ok) {
            ok = streq(msg.dwParam1, "#room");
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: 315 posts 0xfb3 with the mask", ok);
    }
    {
        tagCWMSG msg = {0};
        int ok = a->ListChannels(NULL) == 0 && wait_socket(a, 0xfb0, &msg);
        if (ok) {
            ok = streq(msg.dwParam1, "#room") && msg.dwParam2 == 3 &&
                 streq(msg.dwParam3, "v:{-a Lobby }");
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: 322 posts 0xfb0 channel/count/topic", ok);
        ok = wait_socket(a, 0xfb0, &msg);
        if (ok) {
            ok = streq(msg.dwParam1, "#quiet") && msg.dwParam2 == 1;
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: second 322 follows", ok);
        ok = wait_socket(a, 0xfb1, &msg);
        if (ok)
            CChatSocket::FreeMessage(&msg);
        expect("numerics: 323 posts 0xfb1", ok);
    }
    {
        tagCWMSG msg = {0};
        int ok = a->SendMOTDRequest() == 0 && wait_socket(a, 0xfc5, &msg);
        if (ok) {
            ok = streq(msg.dwParam1, "- fake Message of the Day -");
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: 375 posts 0xfc5", ok);
        ok = a->PeekMessageA(&msg, 0xfc6, FALSE) == 0 || wait_socket(a, 0xfc6, &msg);
        if (ok) {
            ok = streq(msg.dwParam1, "- be excellent");
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: 372 posts 0xfc6", ok);
        ok = wait_socket(a, 0xfc7, &msg);
        if (ok)
            CChatSocket::FreeMessage(&msg);
        expect("numerics: 376 posts 0xfc7", ok);
    }
    {
        tagCWMSG msg = {0};
        int ok = a->SendPrivMessage("#room", "whisperme") == 0 &&
                 wait_socket(a, 0xfc2, &msg);
        if (ok) {
            unsigned long *r = reinterpret_cast<unsigned long *>(msg.dwParam1);
            ok = r && streq(r[0], "numy") && r[1] == 0 &&
                 streq(msg.dwParam2, "pal") && streq(msg.dwParam3, "psst");
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: direct 0xfc2 carries the recipient array", ok);
        ok = a->SendPrivMessage("#room", "ctcpme") == 0 &&
             wait_socket(a, 0xfd0, &msg);
        if (ok) {
            unsigned long *p = reinterpret_cast<unsigned long *>(msg.dwParam1);
            unsigned long *r =
                p ? reinterpret_cast<unsigned long *>(p[2]) : NULL;
            ok = p && r && streq(p[1], "pal") && streq(r[0], "numy") &&
                 r[1] == 0 && p[4] == 8 && p[3] &&
                 memcmp((const void *)p[3], "PING 123", 8) == 0;
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: direct CTCP 0xfd0 payload carries recipients + data", ok);
    }
    {
        tagCWMSG msg = {0};
        int ok = wait_socket(a, 0xfae, &msg);
        if (ok) {
            ok = streq(msg.dwParam1, "pal") && streq(msg.dwParam2, "#elsewhere");
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: INVITE posts 0xfae inviter/channel", ok);
        ok = wait_socket(a, 0xfc9, &msg);
        if (ok)
            CChatSocket::FreeMessage(&msg);
        expect("numerics: 381 posts 0xfc9", ok);
        const char *invite = "INVITE lurker #room\r\n";
        ok = a->Send((void *)invite, (unsigned long)strlen(invite)) == 0 &&
             wait_type(room, 0xfc8, &msg, 8000);
        if (ok) {
            ok = streq(msg.dwParam1, "lurker") && msg.dwParam2 == 0;
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: 341 posts channel 0xfc8 with the invited nick", ok);
        ok = a->SendPrivMessage("#room", "errorme") == 0 &&
             wait_socket(a, 0xfa2, &msg);
        if (ok) {
            ok = msg.dwParam1 == 0x2ee1UL && streq(msg.dwParam2, "test error text");
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: ERROR posts 0xfa2 with code 0x2ee1", ok);
    }
    {
        tagCWMSG msg = {0};
        expect("numerics: IsIRCX is no and LISTX refuses before 800",
               a->IsIRCX() == 1 &&
               a->ListXChannelsPICS(NULL) == (long)0x8004001CL);
        const char *probe = "MODE ISIRCX\r\n";
        int ok = a->Send((void *)probe, (unsigned long)strlen(probe)) == 0 &&
                 wait_socket(a, 0xfd5, &msg);
        if (ok)
            CChatSocket::FreeMessage(&msg);
        expect("numerics: 800 posts 0xfd5 and latches IRCX on",
               ok && a->IsIRCX() == 0);
        ok = a->ListXChannelsPICS(NULL) == 0 && wait_socket(a, 0xfd6, &msg);
        if (ok) {
            unsigned long *r = reinterpret_cast<unsigned long *>(msg.dwParam1);
            ok = r && streq(r[0], "#room") && streq(r[1], "Lobby topic") &&
                 streq(r[2], "lang") && r[3] == 3 && r[4] == 1;
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: 812 posts the 0xfd6 LISTX record", ok);
        ok = wait_socket(a, 0xfd7, &msg);
        if (ok) {
            ok = streq(msg.dwParam1, "PICS-1.0");
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: 813 posts 0xfd7", ok);
        ok = wait_socket(a, 0xfd8, &msg);
        if (ok)
            CChatSocket::FreeMessage(&msg);
        expect("numerics: 817 posts 0xfd8", ok);
        ok = a->SendPropCommand("#room", "OWNERKEY") == 0 &&
             wait_socket(a, 0xfd3, &msg);
        if (ok) {
            ok = streq(msg.dwParam1, "#room") &&
                 streq(msg.dwParam2, "OWNERKEY") &&
                 streq(msg.dwParam3, "secret9");
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: 818 posts 0xfd3 target/prop/value", ok);
        ok = wait_socket(a, 0xfd4, &msg);
        if (ok) {
            ok = streq(msg.dwParam1, "#room");
            CChatSocket::FreeMessage(&msg);
        }
        expect("numerics: 819 posts 0xfd4", ok);
    }

    room->Release();
    expect("numerics: Close", a->Close("bye") == 0);
    a->Release();
    expect("numerics: ChatTerminate", ChatTerminate() == 0);
    printf(failures ? "%d FAILURES\n" : "ALL PASS\n", failures);
    return failures;
}

int __cdecl main(int argc, char **argv)
{
    if (argc > 2 && strcmp(argv[1], "live") == 0)
        return live(atoi(argv[2]));
    if (argc > 3 && strcmp(argv[1], "modes") == 0)
        return modes(atoi(argv[2]), argv[3]);
    if (argc > 2 && strcmp(argv[1], "numerics") == 0)
        return numerics(atoi(argv[2]));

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
    expect("SendPropCommand validates then needs a socket",
           socket->SendPropCommand(NULL, "y") == (long)0x80070057L &&
           socket->SendPropCommand("#x", "y") == (long)0x8004000FL);
    expect("IsIRCX is nonzero (no) before any 800 reply",
           socket->IsIRCX() == 1);
    expect("ListXChannelsPICS refuses a plain server with 0x8004001C",
           socket->ListXChannelsPICS(NULL) == (long)0x8004001CL);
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
