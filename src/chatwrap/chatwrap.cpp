/* OpenVChat drop-in for chatwrap.dll: socket core (plan step 3).
 *
 * Working: ChatInitialize/ChatTerminate (Winsock), Connect, Login,
 * JoinChannel, Leave, channel/member SendCTCP + SendMessageA,
 * SendPrivMessage(List), raw Send, Close, IsConnected/IsIRCX (the
 * original's HRESULT-style 0=yes; latches on an 800 reply — the
 * Connect-time MODE ISIRCX probe with its 20 s wait is deliberately
 * not replicated), IRCX LISTX/PROP sends and replies,
 * WhoIs/ListChannels/SendMOTDRequest, Kick, channel
 * modes end to end (MODE/324/367/368 in; SetMode/SetKey/SetUserLimit/
 * SetSecurity/AddBan/RemoveBan/ListBans/SetStatus out, with the
 * original's operator gates), GetNickName/GetServer/GetName/GetTopic/
 * GetMode/Get_dwMode/GetKey/GetSecurity/GetUserLimit/LookupMember,
 * PeekMessageA/WaitForMessage/WaitForNextMessage over per-socket and
 * per-channel CWMSG queues, FreeMessage. Wire behaviour follows the
 * decompiled original where read (docs/chatwrap-dropin-plan.md):
 * Connect("host[:port]") defaults to 6667, Login sends PASS (if any),
 * NICK, then USER <user> . . :<realname>; server PING is answered;
 * PONG posts CWMSG 0xfd2; PRIVMSG/NOTICE post 0xfc1/0xfc3.
 *
 * Payload conventions follow the original's Handle*Message/CTCP
 * (decomp 0x1000761c..0x100083bc): channel 0xfc1/0xfc3 carry
 * member/text/nick-on-lookup-failure; direct 0xfc2/0xfc4 carry
 * unresolved/sender/text; CTCP diverts to 0xfd1/0xfd0 with a 0x18
 * {member,nick,0,data,len,notice} payload. Membership churn follows
 * AddChannel/AddMember/AddMe/PerformDelete/HandleNickMessage/
 * HandleQuitMessage (0x100039d0..0x10006580): 0xfa5 channel added,
 * 0xfa6 channel removed (both +4 = CChatChannel*, AddRef'd), 0xfa7
 * member joined, 0xfa9 member left (+8/+0xc: PART empty, KICK
 * kicker/reason, QUIT 0/message), 0xfac nick changed (socket-level
 * all-zero for our own rename; per-channel +4 member, +8 old nick).
 * Modes follow HandleModes and its sub-handlers (0x10004c40..
 * 0x10005190): dwMode bits i=8/t=0x10/n=0x20/m=0x40, security
 * 1/2/3 from -/+p/s, 0xfbb and 0xfbc carry the PRE-change values,
 * 0xfb4 key (dup, setFlag), 0xfca ban (dup, inverted flag), 0xfbe/
 * 0xfbf ban-list item/end. FreeMessage releases exactly what this
 * file posts. Everything else still returns E_NOTIMPL.
 *
 * Object layouts are NOT the 1998 ones (pimpl): a real MFC42 client
 * allocating these classes with its own sizeof is a separate gate.
 */
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <process.h>
#include <stdlib.h>
#include <string.h>
#include <deque>
#include <string>
#include <vector>
#include "chatwrap.h"

#pragma comment(lib, "ws2_32.lib")

#define CHAT_E_NOTIMPL ((long)0x80004001L)
#define CHAT_E_INVALIDARG ((long)0x80070057L)
#define CHAT_E_THREAD ((long)0x8004000EL)
#define CHAT_E_SOCKET ((long)0x8004000FL)
#define CHAT_E_ALREADYCONNECTED ((long)0x80040010L)
#define CHAT_E_NOTINITIALIZED ((long)0x80040012L)
#define CHAT_E_NOTCONNECTED ((long)0x80040014L)
#define CHAT_E_NOTOPERATOR ((long)0x8004001BL) /* mode setters when our member is not op */
#define CHAT_E_FAIL ((long)0x80004005L)

#define CWMSG_CHANNEL_ADDED 0xfa5
#define CWMSG_CHANNEL_REMOVED 0xfa6
#define CWMSG_MEMBER_JOINED 0xfa7
#define CWMSG_MEMBER_LEFT 0xfa9
#define CWMSG_NICK_CHANGED 0xfac
#define CWMSG_KEY_CHANGED 0xfb4
#define CWMSG_CHANNEL_MODES 0xfbb
#define CWMSG_MEMBER_MODE 0xfbc
#define CWMSG_BAN_LIST_ITEM 0xfbe
#define CWMSG_BAN_LIST_END 0xfbf
#define CWMSG_BAN_CHANGED 0xfca
#define CWMSG_SERVER_MESSAGE 0xfa1
#define CWMSG_ERROR_MESSAGE 0xfa2
#define CWMSG_LOGGED_IN 0xfa3
#define CWMSG_NAMES_END 0xfa8
#define CWMSG_NAMES_END_UNKNOWN 0xfab
#define CWMSG_LIST_ITEM 0xfb0
#define CWMSG_LIST_END 0xfb1
#define CWMSG_WHO_ITEM 0xfb2
#define CWMSG_WHO_END 0xfb3
#define CWMSG_TOPIC_CHANGED 0xfc0
#define CWMSG_MOTD_START 0xfc5
#define CWMSG_MOTD_LINE 0xfc6
#define CWMSG_MOTD_END 0xfc7
#define CWMSG_WHOIS_USER 0xfcb
#define CWMSG_WHOIS_OPERATOR 0xfcc
#define CWMSG_WHOIS_IDLE 0xfcd
#define CWMSG_WHOIS_CHANNELS 0xfce
#define CWMSG_WHOIS_END 0xfcf
#define CWMSG_INVITE_RECEIVED 0xfae
#define CWMSG_INVITING 0xfc8
#define CWMSG_YOURE_OPERATOR 0xfc9
#define CWMSG_PROP_ITEM 0xfd3
#define CWMSG_PROP_END 0xfd4
#define CWMSG_IRCX_REPLY 0xfd5
#define CWMSG_LISTX_ITEM 0xfd6
#define CWMSG_LISTX_PICS 0xfd7
#define CWMSG_LISTX_END 0xfd8
#define CWMSG_LISTX_TRUNCATED 0xfd9
#define CHAT_E_NOTIRCX ((long)0x8004001CL) /* ListX on a plain-IRC server */
#define CWMSG_CHANNEL_MESSAGE 0xfc1 /* +2 for NOTICE (0xfc3) */
#define CWMSG_DIRECT_MESSAGE 0xfc2  /* +2 for NOTICE (0xfc4) */
#define CWMSG_DIRECT_CTCP 0xfd0
#define CWMSG_CHANNEL_CTCP 0xfd1
#define CWMSG_PONG 0xfd2

namespace {

volatile long g_winsockUsers = 0;

char *dup_or_null(const std::string &s)
{
    char *copy = static_cast<char *>(malloc(s.size() + 1));
    if (copy)
        memcpy(copy, s.c_str(), s.size() + 1);
    return copy;
}

char *dup_ptr_or_null(const char *s)
{
    return s ? dup_or_null(std::string(s)) : NULL;
}

/* NULL-terminated char** arrays (FUN_1000a410/FUN_1000a470): the +4
 * payload of direct messages and word [2] of direct-CTCP payloads.
 * Elements lose one leading '@'/'+' (FUN_10009660). */
unsigned long *make_strarray(const std::vector<std::string> &items)
{
    unsigned long *arr =
        static_cast<unsigned long *>(calloc(items.size() + 1, 4));
    if (!arr)
        return NULL;
    for (size_t i = 0; i < items.size(); i++) {
        const char *s = items[i].c_str();
        if (*s == '@' || *s == '+')
            s++;
        arr[i] = reinterpret_cast<unsigned long>(dup_ptr_or_null(s));
    }
    return arr;
}

unsigned long *dup_strarray(const unsigned long *src)
{
    if (!src)
        return NULL;
    size_t count = 0;
    while (src[count])
        count++;
    unsigned long *arr = static_cast<unsigned long *>(calloc(count + 1, 4));
    if (!arr)
        return NULL;
    for (size_t i = 0; i < count; i++)
        arr[i] = reinterpret_cast<unsigned long>(
            dup_ptr_or_null(reinterpret_cast<const char *>(src[i])));
    return arr;
}

void free_strarray(unsigned long *arr)
{
    if (!arr)
        return;
    for (size_t i = 0; arr[i]; i++)
        free(reinterpret_cast<void *>(arr[i]));
    free(arr);
}

std::vector<std::string> split_commas(const std::string &s)
{
    std::vector<std::string> out;
    size_t at = 0;
    for (;;) {
        size_t comma = s.find(',', at);
        out.push_back(s.substr(at, comma == std::string::npos ? comma : comma - at));
        if (comma == std::string::npos)
            break;
        at = comma + 1;
    }
    return out;
}

struct MessageQueue {
    CRITICAL_SECTION lock;
    HANDLE hasMessage;
    std::deque<tagCWMSG *> items;

    MessageQueue() : hasMessage(CreateEventA(NULL, TRUE, FALSE, NULL))
    {
        InitializeCriticalSection(&lock);
    }
    ~MessageQueue()
    {
        for (size_t i = 0; i < items.size(); i++)
            CChatSocket::FreeMessage(items[i]), free(items[i]);
        if (hasMessage)
            CloseHandle(hasMessage);
        DeleteCriticalSection(&lock);
    }
    void post(tagCWMSG *message)
    {
        EnterCriticalSection(&lock);
        items.push_back(message);
        SetEvent(hasMessage);
        LeaveCriticalSection(&lock);
    }
    /* Copies the first message of `type` (0 = any) into out. With remove,
     * payload ownership moves to the caller; without, strings are dup'd
     * and objects AddRef'd. Returns 0 on success, 1 when none matches
     * (the original's FUN_10009fb0 convention). */
    long take(tagCWMSG *out, unsigned short type, int remove)
    {
        EnterCriticalSection(&lock);
        for (size_t i = 0; i < items.size(); i++) {
            tagCWMSG *m = items[i];
            if (type != 0 && m->wType != type)
                continue;
            *out = *m;
            if (remove) {
                items.erase(items.begin() + static_cast<long>(i));
                free(m);
                if (items.empty())
                    ResetEvent(hasMessage);
            } else if (m->wType >= CWMSG_CHANNEL_MESSAGE && m->wType <= 0xfc4) {
                if (m->wType <= 0xfc3) {
                    if (m->dwParam1)
                        reinterpret_cast<CChatMember *>(m->dwParam1)->AddRef();
                } else {
                    out->dwParam1 = reinterpret_cast<unsigned long>(dup_strarray(
                        reinterpret_cast<const unsigned long *>(m->dwParam1)));
                }
                out->dwParam2 = reinterpret_cast<unsigned long>(
                    dup_ptr_or_null(reinterpret_cast<const char *>(m->dwParam2)));
                out->dwParam3 = reinterpret_cast<unsigned long>(
                    dup_ptr_or_null(reinterpret_cast<const char *>(m->dwParam3)));
            } else if (m->wType == CWMSG_DIRECT_CTCP || m->wType == CWMSG_CHANNEL_CTCP) {
                unsigned long *src = reinterpret_cast<unsigned long *>(m->dwParam1);
                unsigned long *copy = static_cast<unsigned long *>(calloc(6, 4));
                if (src && copy) {
                    copy[0] = src[0];
                    if (copy[0])
                        reinterpret_cast<CChatMember *>(copy[0])->AddRef();
                    copy[1] = reinterpret_cast<unsigned long>(
                        dup_ptr_or_null(reinterpret_cast<const char *>(src[1])));
                    copy[2] = reinterpret_cast<unsigned long>(dup_strarray(
                        reinterpret_cast<const unsigned long *>(src[2])));
                    /* Data is binary (X-VCHAT): copy len bytes, not a C string. */
                    if (src[3] && src[4]) {
                        void *bytes = malloc(src[4]);
                        if (bytes)
                            memcpy(bytes, reinterpret_cast<const void *>(src[3]),
                                   src[4]);
                        copy[3] = reinterpret_cast<unsigned long>(bytes);
                        copy[4] = src[4];
                    } else {
                        copy[3] = 0;
                        copy[4] = 0;
                    }
                    copy[5] = src[5];
                }
                out->dwParam1 = reinterpret_cast<unsigned long>(copy);
            } else if (m->wType == CWMSG_SERVER_MESSAGE ||
                       m->wType == CWMSG_LIST_ITEM) {
                out->dwParam1 = reinterpret_cast<unsigned long>(
                    dup_ptr_or_null(reinterpret_cast<const char *>(m->dwParam1)));
                out->dwParam3 = reinterpret_cast<unsigned long>(
                    dup_ptr_or_null(reinterpret_cast<const char *>(m->dwParam3)));
            } else if (m->wType == CWMSG_WHOIS_USER) {
                out->dwParam1 = reinterpret_cast<unsigned long>(
                    dup_ptr_or_null(reinterpret_cast<const char *>(m->dwParam1)));
                out->dwParam2 = reinterpret_cast<unsigned long>(
                    dup_ptr_or_null(reinterpret_cast<const char *>(m->dwParam2)));
                out->dwParam3 = reinterpret_cast<unsigned long>(
                    dup_ptr_or_null(reinterpret_cast<const char *>(m->dwParam3)));
            } else if (m->wType == CWMSG_WHOIS_CHANNELS) {
                out->dwParam1 = reinterpret_cast<unsigned long>(
                    dup_ptr_or_null(reinterpret_cast<const char *>(m->dwParam1)));
                out->dwParam2 = reinterpret_cast<unsigned long>(
                    dup_ptr_or_null(reinterpret_cast<const char *>(m->dwParam2)));
            } else if (m->wType == CWMSG_WHO_ITEM) {
                unsigned long *src =
                    reinterpret_cast<unsigned long *>(m->dwParam1);
                unsigned long *copy = static_cast<unsigned long *>(calloc(7, 4));
                if (src && copy) {
                    for (int k = 0; k < 7; k++)
                        copy[k] = src[k];
                    for (int k = 0; k < 4; k++)
                        copy[k] = reinterpret_cast<unsigned long>(
                            dup_ptr_or_null(reinterpret_cast<const char *>(src[k])));
                }
                out->dwParam1 = reinterpret_cast<unsigned long>(copy);
            } else if (m->wType == CWMSG_PROP_ITEM) {
                out->dwParam1 = reinterpret_cast<unsigned long>(
                    dup_ptr_or_null(reinterpret_cast<const char *>(m->dwParam1)));
                out->dwParam2 = reinterpret_cast<unsigned long>(
                    dup_ptr_or_null(reinterpret_cast<const char *>(m->dwParam2)));
                out->dwParam3 = reinterpret_cast<unsigned long>(
                    dup_ptr_or_null(reinterpret_cast<const char *>(m->dwParam3)));
            } else if (m->wType == CWMSG_LISTX_ITEM) {
                unsigned long *src =
                    reinterpret_cast<unsigned long *>(m->dwParam1);
                unsigned long *copy = static_cast<unsigned long *>(calloc(5, 4));
                if (src && copy) {
                    for (int k = 0; k < 5; k++)
                        copy[k] = src[k];
                    for (int k = 0; k < 3; k++)
                        copy[k] = reinterpret_cast<unsigned long>(
                            dup_ptr_or_null(reinterpret_cast<const char *>(src[k])));
                }
                out->dwParam1 = reinterpret_cast<unsigned long>(copy);
            } else if (m->wType == CWMSG_PROP_END ||
                       m->wType == CWMSG_LISTX_PICS) {
                out->dwParam1 = reinterpret_cast<unsigned long>(
                    dup_ptr_or_null(reinterpret_cast<const char *>(m->dwParam1)));
            } else if (m->wType == CWMSG_INVITE_RECEIVED ||
                       m->wType == CWMSG_INVITING) {
                out->dwParam1 = reinterpret_cast<unsigned long>(
                    dup_ptr_or_null(reinterpret_cast<const char *>(m->dwParam1)));
                out->dwParam2 = reinterpret_cast<unsigned long>(
                    dup_ptr_or_null(reinterpret_cast<const char *>(m->dwParam2)));
            } else if (m->wType == CWMSG_ERROR_MESSAGE) {
                out->dwParam2 = reinterpret_cast<unsigned long>(
                    dup_ptr_or_null(reinterpret_cast<const char *>(m->dwParam2)));
            } else if (m->wType == CWMSG_NAMES_END_UNKNOWN ||
                       m->wType == CWMSG_WHO_END ||
                       m->wType == CWMSG_TOPIC_CHANGED ||
                       m->wType == CWMSG_MOTD_START ||
                       m->wType == CWMSG_MOTD_LINE ||
                       m->wType == CWMSG_WHOIS_OPERATOR ||
                       m->wType == CWMSG_WHOIS_IDLE ||
                       m->wType == CWMSG_WHOIS_END) {
                out->dwParam1 = reinterpret_cast<unsigned long>(
                    dup_ptr_or_null(reinterpret_cast<const char *>(m->dwParam1)));
            } else if (m->wType == CWMSG_PONG) {
                out->dwParam1 = reinterpret_cast<unsigned long>(
                    dup_or_null(reinterpret_cast<const char *>(m->dwParam1)));
            } else if (m->wType == CWMSG_CHANNEL_ADDED ||
                       m->wType == CWMSG_CHANNEL_REMOVED) {
                if (m->dwParam1)
                    reinterpret_cast<CChatChannel *>(m->dwParam1)->AddRef();
            } else if (m->wType == CWMSG_MEMBER_JOINED) {
                if (m->dwParam1)
                    reinterpret_cast<CChatMember *>(m->dwParam1)->AddRef();
            } else if (m->wType == CWMSG_MEMBER_LEFT) {
                if (m->dwParam1)
                    reinterpret_cast<CChatMember *>(m->dwParam1)->AddRef();
                out->dwParam2 = reinterpret_cast<unsigned long>(
                    dup_ptr_or_null(reinterpret_cast<const char *>(m->dwParam2)));
                out->dwParam3 = reinterpret_cast<unsigned long>(
                    dup_ptr_or_null(reinterpret_cast<const char *>(m->dwParam3)));
            } else if (m->wType == CWMSG_KEY_CHANGED ||
                       m->wType == CWMSG_BAN_CHANGED ||
                       m->wType == CWMSG_BAN_LIST_ITEM) {
                out->dwParam1 = reinterpret_cast<unsigned long>(
                    dup_ptr_or_null(reinterpret_cast<const char *>(m->dwParam1)));
            } else if (m->wType == CWMSG_MEMBER_MODE) {
                if (m->dwParam1)
                    reinterpret_cast<CChatMember *>(m->dwParam1)->AddRef();
            } else if (m->wType == CWMSG_NICK_CHANGED) {
                if (m->dwParam1)
                    reinterpret_cast<CChatMember *>(m->dwParam1)->AddRef();
                out->dwParam2 = reinterpret_cast<unsigned long>(
                    dup_ptr_or_null(reinterpret_cast<const char *>(m->dwParam2)));
            }
            LeaveCriticalSection(&lock);
            return 0;
        }
        LeaveCriticalSection(&lock);
        return 1;
    }
    long wait(tagCWMSG *out, unsigned short type, int remove, unsigned long timeoutMs)
    {
        unsigned long deadline = GetTickCount() + timeoutMs;
        for (;;) {
            if (take(out, type, remove) == 0)
                return 0;
            unsigned long now = GetTickCount();
            if (now >= deadline)
                return 1;
            WaitForSingleObject(hasMessage, deadline - now);
        }
    }
};

struct MemberImpl {
    CChatChannel *channel;
    std::string nick;
    unsigned long status; /* ChatStatus: 0 plain, 1 voice, 2 operator */
    int visible;          /* MODE +v flag, read back when -o lands */
    std::string userName; /* "user@host" combined, filled by WHOIS/WHO */
    std::string realName;
    MemberImpl(CChatChannel *c, const std::string &n)
        : channel(c), nick(n), status(0), visible(0) {}
};

struct ChannelImpl {
    CChatSocket *socket;
    std::string name;
    std::string topic;
    std::string key;
    unsigned long dwMode;    /* i=0x08 t=0x10 n=0x20 m=0x40 */
    unsigned long userLimit; /* 0xFFFFFFFF = none */
    unsigned long security;  /* 1 public, 2 secret (+s), 3 private (+p) */
    bool gotMemberList;      /* first 366 posts 0xfa8, repeats post 0xfab */
    MessageQueue queue;
    std::vector<CChatMember *> members;
    ChannelImpl(CChatSocket *s, const std::string &n)
        : socket(s), name(n), dwMode(0), userLimit(0xFFFFFFFFUL), security(1),
          gotMemberList(false) {}
};

struct SocketImpl {
    SOCKET sock;
    HANDLE thread;
    HANDLE stopEvent;
    CRITICAL_SECTION lock;
    bool loggedIn;
    bool whoisMemberUpdated; /* first 311 of a batch fills member names */
    bool isIrcx;             /* an 800 reply was seen */
    bool whoMemberUpdated;   /* same gate for 352, reset by 315 */
    std::string server;
    std::string nick;
    MessageQueue queue;
    std::vector<CChatChannel *> channels;
    SocketImpl()
        : sock(INVALID_SOCKET), thread(NULL), stopEvent(NULL), loggedIn(false),
          whoisMemberUpdated(false), whoMemberUpdated(false), isIrcx(false)
    {
        InitializeCriticalSection(&lock);
    }
    ~SocketImpl() { DeleteCriticalSection(&lock); }
};

SocketImpl *impl_of(CChatSocket *s) { return static_cast<SocketImpl *>(s->impl_ptr()); }
ChannelImpl *impl_of(CChatChannel *c) { return static_cast<ChannelImpl *>(c->impl_ptr()); }
MemberImpl *impl_of(CChatMember *m) { return static_cast<MemberImpl *>(m->impl_ptr()); }

bool send_line(SocketImpl *impl, const std::string &line)
{
    std::string wire = line + "\r\n";
    EnterCriticalSection(&impl->lock);
    SOCKET sock = impl->sock;
    bool ok = sock != INVALID_SOCKET &&
              send(sock, wire.data(), static_cast<int>(wire.size()), 0) ==
                  static_cast<int>(wire.size());
    LeaveCriticalSection(&impl->lock);
    return ok;
}

struct IrcLine {
    std::string prefix;
    std::string command;
    std::vector<std::string> params;
};

bool parse_line(const std::string &text, IrcLine *out)
{
    size_t pos = 0;
    if (pos < text.size() && text[pos] == ':') {
        size_t end = text.find(' ', pos);
        if (end == std::string::npos)
            return false;
        out->prefix = text.substr(1, end - 1);
        pos = end + 1;
    }
    size_t end = text.find(' ', pos);
    out->command = text.substr(pos, end == std::string::npos ? end : end - pos);
    pos = end == std::string::npos ? text.size() : end + 1;
    while (pos < text.size()) {
        if (text[pos] == ':') {
            out->params.push_back(text.substr(pos + 1));
            break;
        }
        end = text.find(' ', pos);
        out->params.push_back(text.substr(pos, end == std::string::npos ? end : end - pos));
        pos = end == std::string::npos ? text.size() : end + 1;
    }
    return !out->command.empty();
}

std::string nick_of(const std::string &prefix)
{
    size_t bang = prefix.find('!');
    return bang == std::string::npos ? prefix : prefix.substr(0, bang);
}

tagCWMSG *new_message(unsigned short type, unsigned long p1, unsigned long p2,
                      unsigned long p3)
{
    tagCWMSG *m = static_cast<tagCWMSG *>(calloc(1, sizeof(tagCWMSG)));
    if (m) {
        m->wType = type;
        m->dwParam1 = p1;
        m->dwParam2 = p2;
        m->dwParam3 = p3;
    }
    return m;
}

CChatMember *find_or_add_member(CChatChannel *channel, const std::string &nick);

/* Borrowed pointer, no AddRef. */
CChatMember *find_member_raw(ChannelImpl *cimpl, const std::string &nick)
{
    for (size_t i = 0; i < cimpl->members.size(); i++)
        if (_stricmp(impl_of(cimpl->members[i])->nick.c_str(), nick.c_str()) == 0)
            return cimpl->members[i];
    return NULL;
}

/* Our own member in a channel (the original's +0x28 slot / GetMe).
 * Borrowed pointer, no AddRef. */
CChatMember *me_member(CChatChannel *channel)
{
    ChannelImpl *cimpl = impl_of(channel);
    return find_member_raw(cimpl, impl_of(cimpl->socket)->nick);
}

/* PostMemberMode (0x10004bb0): 0xfbc, +4 member, +8 the status BEFORE
 * the change - both mode sub-handlers pass the pre-change value. */
void post_member_mode(CChatChannel *channel, CChatMember *member,
                      unsigned long oldStatus)
{
    member->AddRef();
    impl_of(channel)->queue.post(new_message(
        CWMSG_MEMBER_MODE, reinterpret_cast<unsigned long>(member), oldStatus, 0));
}

/* HandleModes (0x10004df0). args are the mode-string parameters, consumed
 * in order by b/k/l/o/v. Ends by posting 0xfbb with the OLD dwMode,
 * user limit and security. */
void handle_modes(CChatChannel *channel, const std::string &modes,
                  const std::vector<std::string> &args)
{
    ChannelImpl *cimpl = impl_of(channel);
    unsigned long oldMode = cimpl->dwMode;
    unsigned long oldLimit = cimpl->userLimit;
    unsigned long oldSecurity = cimpl->security;
    unsigned long newMode = oldMode;
    bool limitSeen = false;
    unsigned long limitValue = 0xFFFFFFFFUL;
    unsigned long securityValue = 0; /* 0 = untouched so far */
    bool adding = true;
    size_t argAt = 0;
    for (size_t i = 0; i < modes.size(); i++) {
        char c = modes[i];
        if (c == '+') {
            adding = true;
            continue;
        }
        if (c == '-') {
            adding = false;
            continue;
        }
        unsigned long bit = 0;
        switch (c) {
        case 'i': bit = 8; break;
        case 't': bit = 0x10; break;
        case 'n': bit = 0x20; break;
        case 'm': bit = 0x40; break;
        case 'l':
            limitSeen = true;
            if (adding) {
                limitValue = argAt < args.size()
                                 ? strtoul(args[argAt++].c_str(), NULL, 10)
                                 : 0;
            } else {
                limitValue = 0xFFFFFFFFUL;
            }
            break;
        case 'p':
            if (adding)
                securityValue = 3;
            else if (securityValue == 0)
                securityValue = 1;
            break;
        case 's':
            if (adding)
                securityValue = 2;
            else if (securityValue == 0)
                securityValue = 1;
            break;
        case 'k': {
            std::string key = argAt < args.size() ? args[argAt++] : "";
            cimpl->key = adding ? key : "";
            cimpl->queue.post(new_message(
                CWMSG_KEY_CHANGED,
                reinterpret_cast<unsigned long>(dup_ptr_or_null(key.c_str())),
                adding ? 1UL : 0UL, 0));
            break;
        }
        case 'b': {
            std::string mask = argAt < args.size() ? args[argAt++] : "";
            /* The original passes (sign == '-'): +8 is 0 for an added ban. */
            cimpl->queue.post(new_message(
                CWMSG_BAN_CHANGED,
                reinterpret_cast<unsigned long>(dup_ptr_or_null(mask.c_str())),
                adding ? 0UL : 1UL, 0));
            break;
        }
        case 'o':
        case 'v': {
            std::string who = argAt < args.size() ? args[argAt++] : "";
            CChatMember *member = find_member_raw(cimpl, who);
            if (member) {
                MemberImpl *mimpl = impl_of(member);
                unsigned long oldStatus = mimpl->status;
                unsigned long newStatus;
                if (c == 'o') {
                    newStatus = adding ? 2UL : (mimpl->visible ? 1UL : 0UL);
                } else {
                    mimpl->visible = adding ? 1 : 0;
                    newStatus = oldStatus == 2 ? 2UL : (adding ? 1UL : 0UL);
                }
                if (newStatus != oldStatus) {
                    mimpl->status = newStatus;
                    post_member_mode(channel, member, oldStatus);
                }
            }
            break;
        }
        default:
            break;
        }
        if (bit) {
            if (adding)
                newMode |= bit;
            else
                newMode &= ~bit;
        }
    }
    cimpl->dwMode = newMode;
    if (limitSeen)
        cimpl->userLimit = limitValue;
    if (securityValue)
        cimpl->security = securityValue;
    cimpl->queue.post(new_message(CWMSG_CHANNEL_MODES, oldMode, oldLimit, oldSecurity));
}

/* FUN_10008ee0: strip framing \x01; FUN_10008f80 low-level dequote
 * (\x10 escapes 0/n/r, otherwise literal); FUN_10009090 tagged-data
 * unescape (\a -> \x01, \x -> x). False unless well-formed CTCP. */
static bool ctcp_dequote(const std::string &text, char **dataOut, int *lenOut)
{
    size_t len = text.size();
    while (len > 0 && (text[len - 1] == '\r' || text[len - 1] == '\n'))
        len--;
    if (len <= 2 || text[0] != '\x01' || text[len - 1] != '\x01')
        return false;
    std::string inner = text.substr(1, len - 2);
    std::string low;
    for (size_t i = 0; i < inner.size(); i++) {
        if (inner[i] != '\x10') {
            low += inner[i];
            continue;
        }
        if (i + 1 >= inner.size())
            break;
        char e = inner[++i];
        if (e == '0')
            low += '\0';
        else if (e == 'n')
            low += '\n';
        else if (e == 'r')
            low += '\r';
        else
            low += e;
    }
    std::string out;
    for (size_t i = 0; i < low.size(); i++) {
        if (low[i] == '\\' && i + 1 < low.size()) {
            char e = low[++i];
            out += (e == 'a') ? '\x01' : e;
        } else if (low[i] != '\\') {
            out += low[i];
        }
    }
    char *buf = static_cast<char *>(malloc(out.size() + 1));
    if (!buf)
        return false;
    memcpy(buf, out.data(), out.size());
    buf[out.size()] = '\0';
    *dataOut = buf;
    *lenOut = static_cast<int>(out.size());
    return true;
}

/* WHOIS/WHO fill a member's still-empty user/real names. The original
 * looks the nick up socket-wide and fills the first match; filling
 * every channel's instance of the nick is the same person. */
void fill_member_names(SocketImpl *impl, const std::string &nick,
                       const std::string &userAtHost, const std::string &realName)
{
    std::vector<CChatChannel *> channels;
    EnterCriticalSection(&impl->lock);
    channels = impl->channels;
    LeaveCriticalSection(&impl->lock);
    for (size_t i = 0; i < channels.size(); i++) {
        CChatMember *member = find_member_raw(impl_of(channels[i]), nick);
        if (!member)
            continue;
        MemberImpl *mimpl = impl_of(member);
        if (mimpl->userName.empty() && !userAtHost.empty())
            mimpl->userName = userAtHost;
        if (mimpl->realName.empty() && !realName.empty())
            mimpl->realName = realName;
    }
}

CChatChannel *find_channel(SocketImpl *impl, const std::string &name)
{
    CChatChannel *channel = NULL;
    EnterCriticalSection(&impl->lock);
    for (size_t i = 0; i < impl->channels.size(); i++)
        if (_stricmp(impl_of(impl->channels[i])->name.c_str(), name.c_str()) == 0)
            channel = impl->channels[i];
    LeaveCriticalSection(&impl->lock);
    return channel;
}

/* PerformDelete (0x10006580), shared by PART/KICK; HandleQuitMessage
 * (0x10005b00) open-codes the same shape per channel. Posts 0xfa9 to the
 * channel (+4 member, +8/+0xc dup'd strings as given); when the member
 * is us, also posts 0xfa6 to the socket and forgets the channel. */
void perform_delete(SocketImpl *impl, CChatChannel *channel,
                    const std::string &nick, const char *param8, const char *paramC)
{
    ChannelImpl *cimpl = impl_of(channel);
    CChatMember *member = NULL;
    bool mine = false;
    for (size_t i = 0; i < cimpl->members.size(); i++) {
        if (_stricmp(impl_of(cimpl->members[i])->nick.c_str(), nick.c_str()) == 0) {
            member = cimpl->members[i];
            mine = _stricmp(nick.c_str(), impl->nick.c_str()) == 0;
            member->AddRef(); /* for the message */
            cimpl->members.erase(cimpl->members.begin() + static_cast<long>(i));
            member->Release(); /* the member list's reference */
            break;
        }
    }
    if (!member)
        return;
    cimpl->queue.post(new_message(
        CWMSG_MEMBER_LEFT, reinterpret_cast<unsigned long>(member),
        reinterpret_cast<unsigned long>(dup_ptr_or_null(param8)),
        reinterpret_cast<unsigned long>(dup_ptr_or_null(paramC))));
    if (mine) {
        channel->AddRef();
        impl->queue.post(new_message(
            CWMSG_CHANNEL_REMOVED, reinterpret_cast<unsigned long>(channel), 0, 0));
        bool held = false;
        EnterCriticalSection(&impl->lock);
        for (size_t i = 0; i < impl->channels.size(); i++)
            if (impl->channels[i] == channel) {
                impl->channels.erase(impl->channels.begin() + static_cast<long>(i));
                held = true;
                break;
            }
        LeaveCriticalSection(&impl->lock);
        if (held)
            channel->Release(); /* the channel list's reference */
    }
}

void handle_line(CChatSocket *self, SocketImpl *impl, const std::string &text)
{
    IrcLine line;
    if (!parse_line(text, &line))
        return;
    if (line.command == "PING") {
        std::string token = line.params.empty() ? impl->server : line.params[0];
        send_line(impl, "PONG :" + token);
        return;
    }
    if (line.command == "PONG") {
        std::string token = line.params.size() > 1 ? line.params[1]
                              : line.params.empty() ? std::string() : line.params[0];
        impl->queue.post(new_message(
            CWMSG_PONG,
            reinterpret_cast<unsigned long>(dup_or_null(token)), 0, 0));
        return;
    }
    if (line.command.size() == 3 && isdigit((unsigned char)line.command[0]) &&
        isdigit((unsigned char)line.command[1]) &&
        isdigit((unsigned char)line.command[2])) {
        /* HandleResultCode (0x1000c7b0): the first numeric after Login
         * adopts the echoed nick and posts 0xfa3, then dispatches. */
        int code = atoi(line.command.c_str());
        const std::vector<std::string> &pa = line.params;
        if (!impl->loggedIn && code != 800) {
            EnterCriticalSection(&impl->lock);
            impl->loggedIn = true;
            if (!pa.empty() && !pa[0].empty())
                impl->nick = pa[0];
            LeaveCriticalSection(&impl->lock);
            impl->queue.post(new_message(CWMSG_LOGGED_IN, 0, 0, 0));
        }
        switch (code) {
        case 254:
            return; /* channel count is stored but never posted */
        case 302:
        case 312:
        case 321:
            return; /* silently dropped by the original's switch */
        case 341: {
            /* HandleInviting: 0xfc8 with the invited nick; posted to the
             * channel (with +8 = 0) when we are on it, else to the socket
             * with +8 = the channel name. */
            if (pa.size() < 3)
                break;
            const char *invited = pa[1].c_str();
            if (*invited == '@' || *invited == '+')
                invited++;
            if (CChatChannel *channel = find_channel(impl, pa[2])) {
                impl_of(channel)->queue.post(new_message(
                    CWMSG_INVITING,
                    reinterpret_cast<unsigned long>(dup_ptr_or_null(invited)),
                    0, 0));
            } else {
                impl->queue.post(new_message(
                    CWMSG_INVITING,
                    reinterpret_cast<unsigned long>(dup_ptr_or_null(invited)),
                    reinterpret_cast<unsigned long>(
                        dup_ptr_or_null(pa[2].c_str())),
                    0));
            }
            return;
        }
        case 381:
            impl->queue.post(new_message(CWMSG_YOURE_OPERATOR, 0, 0, 0));
            return;
        case 311:
        case 314: {
            if (pa.size() < 6)
                break;
            std::string userAtHost = pa[2] + "@" + pa[3];
            if (!impl->whoisMemberUpdated) {
                impl->whoisMemberUpdated = true;
                fill_member_names(impl, pa[1], userAtHost, pa[5]);
            }
            impl->queue.post(new_message(
                CWMSG_WHOIS_USER,
                reinterpret_cast<unsigned long>(dup_ptr_or_null(pa[1].c_str())),
                reinterpret_cast<unsigned long>(dup_or_null(userAtHost)),
                reinterpret_cast<unsigned long>(dup_ptr_or_null(pa[5].c_str()))));
            return;
        }
        case 313:
            if (pa.size() < 2)
                break;
            impl->queue.post(new_message(
                CWMSG_WHOIS_OPERATOR,
                reinterpret_cast<unsigned long>(dup_ptr_or_null(pa[1].c_str())),
                0, 0));
            return;
        case 317:
            if (pa.size() < 3)
                break;
            impl->queue.post(new_message(
                CWMSG_WHOIS_IDLE,
                reinterpret_cast<unsigned long>(dup_ptr_or_null(pa[1].c_str())),
                static_cast<unsigned long>(atol(pa[2].c_str())), 0));
            return;
        case 318:
        case 369:
            impl->whoisMemberUpdated = false;
            if (pa.size() < 2)
                break;
            impl->queue.post(new_message(
                CWMSG_WHOIS_END,
                reinterpret_cast<unsigned long>(dup_ptr_or_null(pa[1].c_str())),
                0, 0));
            return;
        case 319:
            if (pa.size() < 3)
                break;
            impl->queue.post(new_message(
                CWMSG_WHOIS_CHANNELS,
                reinterpret_cast<unsigned long>(dup_ptr_or_null(pa[1].c_str())),
                reinterpret_cast<unsigned long>(dup_ptr_or_null(pa[2].c_str())),
                0));
            return;
        case 352: {
            if (pa.size() < 8)
                break;
            const std::string &flags = pa[6];
            size_t at = 1;
            int ircOp = 0;
            if (at < flags.size() && flags[at] == '*') {
                ircOp = 1;
                at++;
            }
            char prefix = 0;
            if (at < flags.size() && (flags[at] == '@' || flags[at] == '+'))
                prefix = flags[at];
            std::string trailing = pa[7];
            size_t space = trailing.find(' ');
            long hops = atol(trailing.c_str());
            std::string realName =
                space == std::string::npos ? "" : trailing.substr(space + 1);
            std::string userAtHost = pa[2] + "@" + pa[3];
            unsigned long *record =
                static_cast<unsigned long *>(calloc(7, 4));
            if (record) {
                record[0] = reinterpret_cast<unsigned long>(dup_or_null(userAtHost));
                std::string shownNick =
                    (prefix ? std::string(1, prefix) : "") + pa[5];
                record[1] =
                    reinterpret_cast<unsigned long>(dup_or_null(shownNick));
                record[2] =
                    reinterpret_cast<unsigned long>(dup_ptr_or_null(pa[1].c_str()));
                record[3] =
                    reinterpret_cast<unsigned long>(dup_or_null(realName));
                record[4] = flags.empty() || flags[0] != 'H' ? 1UL : 0UL;
                record[5] = static_cast<unsigned long>(ircOp);
                record[6] = static_cast<unsigned long>(hops);
            }
            if (!impl->whoMemberUpdated) {
                impl->whoMemberUpdated = true;
                fill_member_names(impl, pa[5], userAtHost, realName);
            }
            impl->queue.post(new_message(
                CWMSG_WHO_ITEM, reinterpret_cast<unsigned long>(record), 0, 0));
            return;
        }
        case 315:
            impl->whoMemberUpdated = false;
            if (pa.size() < 2)
                break;
            impl->queue.post(new_message(
                CWMSG_WHO_END,
                reinterpret_cast<unsigned long>(dup_ptr_or_null(pa[1].c_str())),
                0, 0));
            return;
        case 322:
            if (pa.size() < 3)
                break;
            impl->queue.post(new_message(
                CWMSG_LIST_ITEM,
                reinterpret_cast<unsigned long>(dup_ptr_or_null(pa[1].c_str())),
                static_cast<unsigned long>(atoi(pa[2].c_str())),
                reinterpret_cast<unsigned long>(
                    pa.size() >= 4 ? dup_ptr_or_null(pa[3].c_str()) : NULL)));
            return;
        case 323:
            impl->queue.post(new_message(CWMSG_LIST_END, 0, 0, 0));
            return;
        case 324: {
            CChatChannel *channel =
                pa.size() >= 3 ? find_channel(impl, pa[1]) : NULL;
            if (channel) {
                std::vector<std::string> args(pa.begin() + 3, pa.end());
                handle_modes(channel, pa[2], args);
            }
            return;
        }
        case 331:
        case 332: {
            if (pa.size() < 2)
                break;
            CChatChannel *channel = find_channel(impl, pa[1]);
            if (channel) {
                impl_of(channel)->topic =
                    code == 332 && pa.size() >= 3 ? pa[2] : "";
                impl_of(channel)->queue.post(
                    new_message(CWMSG_TOPIC_CHANGED, 0, 0, 0));
            }
            return;
        }
        case 353: {
            if (pa.size() < 4)
                break;
            CChatChannel *channel = find_channel(impl, pa[2]);
            if (channel) {
                std::string names = pa[3];
                size_t at = 0;
                while (at < names.size()) {
                    size_t sp = names.find(' ', at);
                    std::string nick = names.substr(
                        at, sp == std::string::npos ? sp : sp - at);
                    if (!nick.empty())
                        find_or_add_member(channel, nick);
                    at = sp == std::string::npos ? names.size() : sp + 1;
                }
            }
            return;
        }
        case 366: {
            if (pa.size() < 2)
                break;
            CChatChannel *channel = find_channel(impl, pa[1]);
            if (channel && !impl_of(channel)->gotMemberList) {
                impl_of(channel)->gotMemberList = true;
                impl_of(channel)->queue.post(
                    new_message(CWMSG_NAMES_END, 0, 0, 0));
            } else {
                impl->queue.post(new_message(
                    CWMSG_NAMES_END_UNKNOWN,
                    reinterpret_cast<unsigned long>(
                        dup_ptr_or_null(pa[1].c_str())),
                    0, 0));
            }
            return;
        }
        case 367:
            if (pa.size() < 3)
                break;
            if (CChatChannel *channel = find_channel(impl, pa[1]))
                impl_of(channel)->queue.post(new_message(
                    CWMSG_BAN_LIST_ITEM,
                    reinterpret_cast<unsigned long>(
                        dup_ptr_or_null(pa[2].c_str())),
                    0, 0));
            return;
        case 368:
            if (pa.size() < 2)
                break;
            if (CChatChannel *channel = find_channel(impl, pa[1]))
                impl_of(channel)->queue.post(
                    new_message(CWMSG_BAN_LIST_END, 0, 0, 0));
            return;
        case 372:
        case 375:
            if (pa.size() < 2)
                break;
            impl->queue.post(new_message(
                code == 372 ? CWMSG_MOTD_LINE : CWMSG_MOTD_START,
                reinterpret_cast<unsigned long>(dup_ptr_or_null(pa[1].c_str())),
                0, 0));
            return;
        case 376:
            impl->queue.post(new_message(CWMSG_MOTD_END, 0, 0, 0));
            return;
        case 800:
            impl->isIrcx = true;
            impl->queue.post(new_message(CWMSG_IRCX_REPLY, 0, 0, 0));
            return;
        case 812: {
            if (pa.size() < 6)
                break;
            unsigned long *record =
                static_cast<unsigned long *>(calloc(5, 4));
            if (record) {
                record[0] =
                    reinterpret_cast<unsigned long>(dup_ptr_or_null(pa[1].c_str()));
                record[1] =
                    reinterpret_cast<unsigned long>(dup_ptr_or_null(pa[5].c_str()));
                record[2] =
                    reinterpret_cast<unsigned long>(dup_ptr_or_null(pa[2].c_str()));
                record[3] = static_cast<unsigned long>(atoi(pa[3].c_str()));
                record[4] = static_cast<unsigned long>(atoi(pa[4].c_str()));
            }
            impl->queue.post(new_message(
                CWMSG_LISTX_ITEM, reinterpret_cast<unsigned long>(record), 0, 0));
            return;
        }
        case 813:
            if (pa.size() < 2)
                break;
            impl->queue.post(new_message(
                CWMSG_LISTX_PICS,
                reinterpret_cast<unsigned long>(dup_ptr_or_null(pa[1].c_str())),
                0, 0));
            return;
        case 816:
            impl->queue.post(new_message(CWMSG_LISTX_TRUNCATED, 0, 0, 0));
            return;
        case 817:
            impl->queue.post(new_message(CWMSG_LISTX_END, 0, 0, 0));
            return;
        case 818:
            if (pa.size() < 4)
                break;
            impl->queue.post(new_message(
                CWMSG_PROP_ITEM,
                reinterpret_cast<unsigned long>(dup_ptr_or_null(pa[1].c_str())),
                reinterpret_cast<unsigned long>(dup_ptr_or_null(pa[2].c_str())),
                reinterpret_cast<unsigned long>(dup_ptr_or_null(pa[3].c_str()))));
            return;
        case 819:
            if (pa.size() < 2)
                break;
            impl->queue.post(new_message(
                CWMSG_PROP_END,
                reinterpret_cast<unsigned long>(dup_ptr_or_null(pa[1].c_str())),
                0, 0));
            return;
        default:
            break;
        }
        /* HandleServerMessage: 0xfa1, dup of the first token or trailing
         * text after our nick, the numeric code, no extra string. */
        impl->queue.post(new_message(
            CWMSG_SERVER_MESSAGE,
            reinterpret_cast<unsigned long>(
                pa.size() >= 2 ? dup_ptr_or_null(pa[1].c_str()) : NULL),
            static_cast<unsigned long>(code), 0));
        return;
    }
    if (line.command == "INVITE" && line.params.size() >= 2) {
        /* HandleInviteMessage: 0xfae, dup(inviter), dup(channel). */
        std::string inviter = nick_of(line.prefix);
        impl->queue.post(new_message(
            CWMSG_INVITE_RECEIVED,
            reinterpret_cast<unsigned long>(dup_or_null(inviter)),
            reinterpret_cast<unsigned long>(
                dup_ptr_or_null(line.params[1].c_str())),
            0));
        return;
    }
    if (line.command == "ERROR") {
        /* HandleErrorMessage: 0xfa2 with the fixed code 0x2ee1. */
        impl->queue.post(new_message(
            CWMSG_ERROR_MESSAGE, 0x2ee1UL,
            reinterpret_cast<unsigned long>(
                line.params.empty() ? NULL
                                    : dup_ptr_or_null(line.params[0].c_str())),
            0));
        return;
    }
    if (line.command == "JOIN" && !line.params.empty()) {
        bool mine = _stricmp(nick_of(line.prefix).c_str(), impl->nick.c_str()) == 0;
        CChatChannel *channel = NULL;
        EnterCriticalSection(&impl->lock);
        for (size_t i = 0; i < impl->channels.size(); i++)
            if (_stricmp(impl_of(impl->channels[i])->name.c_str(),
                         line.params[0].c_str()) == 0)
                channel = impl->channels[i];
        LeaveCriticalSection(&impl->lock);
        if (mine && !channel) {
            channel = self->make_channel(line.params[0].c_str());
            if (channel) {
                channel->AddRef(); /* for the message payload */
                impl->queue.post(new_message(
                    CWMSG_CHANNEL_ADDED,
                    reinterpret_cast<unsigned long>(channel), 0, 0));
                /* AddChannel asks the server for the channel modes. */
                send_line(impl, "MODE " + line.params[0]);
            }
        }
        if (channel)
            find_or_add_member(channel, nick_of(line.prefix));
        return;
    }
    if (line.command == "MODE" && line.params.size() >= 2) {
        /* HandleModeMessage -> HandleModes. MODE for a user target is
         * dropped by the channel lookup, as in the original. */
        CChatChannel *channel = find_channel(impl, line.params[0]);
        if (channel) {
            std::vector<std::string> args(line.params.begin() + 2, line.params.end());
            handle_modes(channel, line.params[1], args);
        }
        return;
    }
    if (line.command == "PART" && !line.params.empty()) {
        /* HandlePartMessage: PerformDelete(channel, nick, 0, 0); any PART
         * message text is not carried. */
        CChatChannel *channel = find_channel(impl, line.params[0]);
        if (channel)
            perform_delete(impl, channel, nick_of(line.prefix), NULL, NULL);
        return;
    }
    if (line.command == "KICK" && line.params.size() >= 2) {
        /* HandleKickMessage: PerformDelete(channel, victim, kicker, reason). */
        CChatChannel *channel = find_channel(impl, line.params[0]);
        if (channel) {
            std::string kicker = nick_of(line.prefix);
            perform_delete(impl, channel, line.params[1], kicker.c_str(),
                           line.params.size() >= 3 ? line.params[2].c_str() : NULL);
        }
        return;
    }
    if (line.command == "QUIT") {
        /* HandleQuitMessage: 0xfa9 per shared channel, +8 = 0,
         * +0xc = the quit message. */
        std::string nick = nick_of(line.prefix);
        const char *reason = line.params.empty() ? NULL : line.params[0].c_str();
        std::vector<CChatChannel *> channels;
        EnterCriticalSection(&impl->lock);
        channels = impl->channels;
        LeaveCriticalSection(&impl->lock);
        for (size_t i = 0; i < channels.size(); i++)
            perform_delete(impl, channels[i], nick, NULL, reason);
        return;
    }
    if (line.command == "NICK" && !line.params.empty()) {
        /* HandleNickMessage: our own rename posts 0xfac (all-zero payload)
         * to the socket; each channel renames its member in place and posts
         * 0xfac (+4 member, +8 dup of the OLD nick). */
        std::string oldNick = nick_of(line.prefix);
        const std::string &newNick = line.params[0];
        if (_stricmp(oldNick.c_str(), impl->nick.c_str()) == 0) {
            EnterCriticalSection(&impl->lock);
            impl->nick = newNick;
            LeaveCriticalSection(&impl->lock);
            impl->queue.post(new_message(CWMSG_NICK_CHANGED, 0, 0, 0));
        }
        std::vector<CChatChannel *> channels;
        EnterCriticalSection(&impl->lock);
        channels = impl->channels;
        LeaveCriticalSection(&impl->lock);
        for (size_t i = 0; i < channels.size(); i++) {
            CChatMember *member = channels[i]->LookupMember(oldNick.c_str());
            if (!member)
                continue;
            /* LookupMember's reference becomes the message's. */
            impl_of(member)->nick = newNick;
            impl_of(channels[i])->queue.post(new_message(
                CWMSG_NICK_CHANGED, reinterpret_cast<unsigned long>(member),
                reinterpret_cast<unsigned long>(dup_ptr_or_null(oldNick.c_str())), 0));
        }
        return;
    }
    if (line.command == "TOPIC" && line.params.size() >= 2) {
        /* HandleTopicMessage with the numeric flag clear: 0xfc0 carries
         * a dup of the setter's nick (the 332 form carries 0). */
        CChatChannel *channel = find_channel(impl, line.params[0]);
        if (channel) {
            impl_of(channel)->topic = line.params[1];
            impl_of(channel)->queue.post(new_message(
                CWMSG_TOPIC_CHANGED,
                reinterpret_cast<unsigned long>(
                    dup_or_null(nick_of(line.prefix))),
                0, 0));
        }
        return;
    }
    if ((line.command == "PRIVMSG" || line.command == "NOTICE") &&
        line.params.size() >= 2) {
        const std::string &target = line.params[0];
        const std::string &body = line.params[1];
        int notice = line.command == "NOTICE" ? 2 : 0;
        std::string sender = nick_of(line.prefix);
        CChatChannel *channel = NULL;
        EnterCriticalSection(&impl->lock);
        for (size_t i = 0; i < impl->channels.size(); i++)
            if (_stricmp(impl_of(impl->channels[i])->name.c_str(), target.c_str()) == 0)
                channel = impl->channels[i];
        LeaveCriticalSection(&impl->lock);
        if (!body.empty() && body[0] == '\x01') {
            /* CTCP diverts exactly as in HandleChannelCTCP/HandleDirectCTCP:
             * CWMSG +4 points at a 0x18 payload {member, nick, recipients
             * (direct only; 0 for channel), data, len, notice}. */
            char *data = NULL;
            int dataLen = 0;
            if (!ctcp_dequote(body, &data, &dataLen))
                return;
            unsigned long *payload = static_cast<unsigned long *>(calloc(6, 4));
            if (!payload) {
                free(data);
                return;
            }
            payload[3] = reinterpret_cast<unsigned long>(data);
            payload[4] = static_cast<unsigned long>(dataLen);
            payload[5] = static_cast<unsigned long>(notice ? 1 : 0);
            if (channel) {
                CChatMember *member = channel->LookupMember(sender.c_str());
                if (member) {
                    payload[0] = reinterpret_cast<unsigned long>(member);
                } else {
                    payload[1] = reinterpret_cast<unsigned long>(dup_or_null(sender));
                }
                impl_of(channel)->queue.post(new_message(
                    CWMSG_CHANNEL_CTCP, reinterpret_cast<unsigned long>(payload), 0, 0));
            } else {
                payload[2] = reinterpret_cast<unsigned long>(
                    make_strarray(split_commas(target)));
                payload[1] = reinterpret_cast<unsigned long>(dup_or_null(sender));
                impl->queue.post(new_message(
                    CWMSG_DIRECT_CTCP, reinterpret_cast<unsigned long>(payload), 0, 0));
            }
            return;
        }
        if (channel) {
            /* HandleChannelMessage: +4 member (no auto-create), +8 text,
             * +0xc sender nick string only when the lookup fails. */
            CChatMember *member = channel->LookupMember(sender.c_str());
            impl_of(channel)->queue.post(new_message(
                static_cast<unsigned short>(CWMSG_CHANNEL_MESSAGE + notice),
                reinterpret_cast<unsigned long>(member),
                reinterpret_cast<unsigned long>(dup_or_null(body)),
                member ? 0 : reinterpret_cast<unsigned long>(dup_or_null(sender))));
        } else {
            /* HandleDirectMessage: +4 = NULL-terminated recipient string
             * array (comma-split targets), +8 sender, +0xc text. */
            impl->queue.post(new_message(
                static_cast<unsigned short>(CWMSG_DIRECT_MESSAGE + notice),
                reinterpret_cast<unsigned long>(make_strarray(split_commas(target))),
                reinterpret_cast<unsigned long>(dup_or_null(sender)),
                reinterpret_cast<unsigned long>(dup_or_null(body))));
        }
        return;
    }
}

unsigned __stdcall reader_thread(void *arg)
{
    CChatSocket *self = static_cast<CChatSocket *>(arg);
    SocketImpl *impl = impl_of(self);
    std::string pending;
    char buf[4096];
    for (;;) {
        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(impl->sock, &readSet);
        timeval tv;
        tv.tv_sec = 0;
        tv.tv_usec = 200000;
        int ready = select(0, &readSet, NULL, NULL, &tv);
        if (WaitForSingleObject(impl->stopEvent, 0) == WAIT_OBJECT_0)
            break;
        if (ready <= 0)
            continue;
        int got = recv(impl->sock, buf, sizeof buf, 0);
        if (got <= 0)
            break;
        pending.append(buf, buf + got);
        size_t at;
        while ((at = pending.find('\n')) != std::string::npos) {
            std::string line = pending.substr(0, at);
            if (!line.empty() && line[line.size() - 1] == '\r')
                line.erase(line.size() - 1);
            pending.erase(0, at + 1);
            handle_line(self, impl, line);
        }
    }
    return 0;
}

CChatMember *find_or_add_member(CChatChannel *channel, const std::string &nick)
{
    /* CChatChannel::AddMember: one leading prefix selects the status
     * ('@' -> 2, '+' -> 1, otherwise 0); re-adding with a different
     * status updates it and posts 0xfbc with the old value. */
    ChannelImpl *cimpl = impl_of(channel);
    unsigned long status = 0;
    size_t skip = 0;
    if (!nick.empty() && nick[0] == '@') {
        status = 2;
        skip = 1;
    } else if (!nick.empty() && nick[0] == '+') {
        status = 1;
        skip = 1;
    }
    std::string bare = nick.substr(skip);
    CChatMember *existing = find_member_raw(cimpl, bare);
    if (existing) {
        MemberImpl *mimpl = impl_of(existing);
        if (mimpl->status != status) {
            unsigned long oldStatus = mimpl->status;
            mimpl->status = status;
            post_member_mode(channel, existing, oldStatus);
        }
        return existing;
    }
    CChatMember *member = cimpl->socket->make_member(channel, bare.c_str());
    if (member) {
        impl_of(member)->status = status;
        cimpl->members.push_back(member);
        member->AddRef();
        cimpl->queue.post(new_message(
            CWMSG_MEMBER_JOINED, reinterpret_cast<unsigned long>(member), 0, 0));
    }
    return member;
}

} // namespace

long __cdecl ChatInitialize(void)
{
    if (InterlockedIncrement(&g_winsockUsers) == 1) {
        WSADATA data;
        if (WSAStartup(MAKEWORD(1, 1), &data) != 0) {
            InterlockedDecrement(&g_winsockUsers);
            return CHAT_E_SOCKET;
        }
    }
    return 0;
}

long __cdecl ChatTerminate(void)
{
    if (InterlockedDecrement(&g_winsockUsers) == 0)
        WSACleanup();
    return 0;
}

/* ---- CChatSocket ---- */

CChatSocket::CChatSocket(void) : m_refCount(1), m_impl(new SocketImpl()) {}

CChatSocket::~CChatSocket(void)
{
    Close("destroyed");
    SocketImpl *impl = impl_of(this);
    for (size_t i = 0; i < impl->channels.size(); i++)
        impl->channels[i]->Release();
    delete impl;
}

int CChatSocket::AddRef(void) { return (int)InterlockedIncrement(&m_refCount); }

int CChatSocket::Release(void)
{
    long count = InterlockedDecrement(&m_refCount);
    if (count == 0)
        delete this;
    return (int)count;
}

void __cdecl CChatSocket::FreeMessage(tagCWMSG *message)
{
    if (!message)
        return;
    switch (message->wType) {
    case CWMSG_PONG:
        free(reinterpret_cast<void *>(message->dwParam1));
        break;
    case CWMSG_CHANNEL_MESSAGE:
    case CWMSG_CHANNEL_MESSAGE + 2:
        if (message->dwParam1)
            reinterpret_cast<CChatMember *>(message->dwParam1)->Release();
        free(reinterpret_cast<void *>(message->dwParam2));
        free(reinterpret_cast<void *>(message->dwParam3));
        break;
    case CWMSG_DIRECT_MESSAGE:
    case CWMSG_DIRECT_MESSAGE + 2:
        free_strarray(reinterpret_cast<unsigned long *>(message->dwParam1));
        free(reinterpret_cast<void *>(message->dwParam2));
        free(reinterpret_cast<void *>(message->dwParam3));
        break;
    case CWMSG_SERVER_MESSAGE:
    case CWMSG_LIST_ITEM:
        free(reinterpret_cast<void *>(message->dwParam1));
        free(reinterpret_cast<void *>(message->dwParam3));
        break;
    case CWMSG_WHOIS_USER:
        free(reinterpret_cast<void *>(message->dwParam1));
        free(reinterpret_cast<void *>(message->dwParam2));
        free(reinterpret_cast<void *>(message->dwParam3));
        break;
    case CWMSG_WHOIS_CHANNELS:
        free(reinterpret_cast<void *>(message->dwParam1));
        free(reinterpret_cast<void *>(message->dwParam2));
        break;
    case CWMSG_WHO_ITEM: {
        unsigned long *record =
            reinterpret_cast<unsigned long *>(message->dwParam1);
        if (record) {
            for (int i = 0; i < 4; i++)
                free(reinterpret_cast<void *>(record[i]));
            free(record);
        }
        break;
    }
    case CWMSG_PROP_ITEM:
        free(reinterpret_cast<void *>(message->dwParam1));
        free(reinterpret_cast<void *>(message->dwParam2));
        free(reinterpret_cast<void *>(message->dwParam3));
        break;
    case CWMSG_LISTX_ITEM: {
        unsigned long *record =
            reinterpret_cast<unsigned long *>(message->dwParam1);
        if (record) {
            for (int i = 0; i < 3; i++)
                free(reinterpret_cast<void *>(record[i]));
            free(record);
        }
        break;
    }
    case CWMSG_PROP_END:
    case CWMSG_LISTX_PICS:
        free(reinterpret_cast<void *>(message->dwParam1));
        break;
    case CWMSG_INVITE_RECEIVED:
    case CWMSG_INVITING:
        free(reinterpret_cast<void *>(message->dwParam1));
        free(reinterpret_cast<void *>(message->dwParam2));
        break;
    case CWMSG_ERROR_MESSAGE:
        free(reinterpret_cast<void *>(message->dwParam2));
        break;
    case CWMSG_NAMES_END_UNKNOWN:
    case CWMSG_WHO_END:
    case CWMSG_TOPIC_CHANGED:
    case CWMSG_MOTD_START:
    case CWMSG_MOTD_LINE:
    case CWMSG_WHOIS_OPERATOR:
    case CWMSG_WHOIS_IDLE:
    case CWMSG_WHOIS_END:
        free(reinterpret_cast<void *>(message->dwParam1));
        break;
    case CWMSG_DIRECT_CTCP:
    case CWMSG_CHANNEL_CTCP: {
        unsigned long *payload = reinterpret_cast<unsigned long *>(message->dwParam1);
        if (payload) {
            if (payload[0])
                reinterpret_cast<CChatMember *>(payload[0])->Release();
            free(reinterpret_cast<void *>(payload[1]));
            free_strarray(reinterpret_cast<unsigned long *>(payload[2]));
            free(reinterpret_cast<void *>(payload[3]));
            free(payload);
        }
        break;
    }
    case CWMSG_CHANNEL_ADDED:
    case CWMSG_CHANNEL_REMOVED:
        if (message->dwParam1)
            reinterpret_cast<CChatChannel *>(message->dwParam1)->Release();
        break;
    case CWMSG_MEMBER_JOINED:
        if (message->dwParam1)
            reinterpret_cast<CChatMember *>(message->dwParam1)->Release();
        break;
    case CWMSG_MEMBER_LEFT:
        if (message->dwParam1)
            reinterpret_cast<CChatMember *>(message->dwParam1)->Release();
        free(reinterpret_cast<void *>(message->dwParam2));
        free(reinterpret_cast<void *>(message->dwParam3));
        break;
    case CWMSG_NICK_CHANGED:
        if (message->dwParam1)
            reinterpret_cast<CChatMember *>(message->dwParam1)->Release();
        free(reinterpret_cast<void *>(message->dwParam2));
        break;
    case CWMSG_KEY_CHANGED:
    case CWMSG_BAN_CHANGED:
    case CWMSG_BAN_LIST_ITEM:
        free(reinterpret_cast<void *>(message->dwParam1));
        break;
    case CWMSG_MEMBER_MODE:
        if (message->dwParam1)
            reinterpret_cast<CChatMember *>(message->dwParam1)->Release();
        break;
    default:
        break;
    }
    /* The struct itself is the caller's buffer (Peek/Wait copy into it). */
}

CChatChannel *CChatSocket::make_channel(const char *name)
{
    CChatChannel *channel = new CChatChannel(this);
    channel->set_impl_ptr(new ChannelImpl(this, name ? name : ""));
    SocketImpl *impl = impl_of(this);
    EnterCriticalSection(&impl->lock);
    impl->channels.push_back(channel);
    LeaveCriticalSection(&impl->lock);
    return channel;
}

CChatMember *CChatSocket::make_member(CChatChannel *channel, const char *nick)
{
    CChatMember *member = new CChatMember(channel);
    member->set_impl_ptr(new MemberImpl(channel, nick ? nick : ""));
    return member;
}

long CChatSocket::Connect(const char *server)
{
    SocketImpl *impl = impl_of(this);
    if (!server)
        return CHAT_E_INVALIDARG;
    if (g_winsockUsers == 0)
        return CHAT_E_NOTINITIALIZED;
    EnterCriticalSection(&impl->lock);
    bool already = impl->sock != INVALID_SOCKET;
    LeaveCriticalSection(&impl->lock);
    if (already)
        return CHAT_E_ALREADYCONNECTED;

    std::string host = server;
    unsigned short port = 6667;
    size_t colon = host.rfind(':');
    if (colon != std::string::npos && colon + 1 < host.size()) {
        port = static_cast<unsigned short>(atoi(host.c_str() + colon + 1));
        host.erase(colon);
    }
    addrinfo hints;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo *addrs = NULL;
    char portText[8];
    _snprintf_s(portText, sizeof portText, _TRUNCATE, "%u", port);
    if (getaddrinfo(host.c_str(), portText, &hints, &addrs) != 0 || !addrs)
        return CHAT_E_SOCKET;
    SOCKET sock = socket(addrs->ai_family, addrs->ai_socktype, addrs->ai_protocol);
    if (sock == INVALID_SOCKET || connect(sock, addrs->ai_addr,
                                           static_cast<int>(addrs->ai_addrlen)) != 0) {
        if (sock != INVALID_SOCKET)
            closesocket(sock);
        freeaddrinfo(addrs);
        return CHAT_E_SOCKET;
    }
    freeaddrinfo(addrs);

    EnterCriticalSection(&impl->lock);
    impl->sock = sock;
    impl->server = server;
    impl->loggedIn = false;
    LeaveCriticalSection(&impl->lock);
    impl->stopEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    impl->thread = reinterpret_cast<HANDLE>(
        _beginthreadex(NULL, 0, reader_thread, this, 0, NULL));
    if (!impl->thread) {
        Close("no thread");
        return CHAT_E_THREAD;
    }
    return 0;
}

long CChatSocket::Close(const char *reason)
{
    SocketImpl *impl = impl_of(this);
    EnterCriticalSection(&impl->lock);
    SOCKET sock = impl->sock;
    LeaveCriticalSection(&impl->lock);
    if (sock == INVALID_SOCKET)
        return CHAT_E_NOTCONNECTED;
    send_line(impl, std::string("QUIT :") + (reason ? reason : ""));
    if (impl->stopEvent)
        SetEvent(impl->stopEvent);
    shutdown(sock, SD_BOTH);
    closesocket(sock);
    EnterCriticalSection(&impl->lock);
    impl->sock = INVALID_SOCKET;
    impl->loggedIn = false;
    LeaveCriticalSection(&impl->lock);
    if (impl->thread) {
        WaitForSingleObject(impl->thread, 2000);
        CloseHandle(impl->thread);
        impl->thread = NULL;
    }
    if (impl->stopEvent) {
        CloseHandle(impl->stopEvent);
        impl->stopEvent = NULL;
    }
    return 0;
}

int CChatSocket::IsConnected(void)
{
    SocketImpl *impl = impl_of(this);
    EnterCriticalSection(&impl->lock);
    int yes = impl->sock != INVALID_SOCKET;
    LeaveCriticalSection(&impl->lock);
    return yes;
}

long CChatSocket::IsIRCX(void)
{
    /* 0 means "yes" (the client tests == 0 before LISTX/PROP). We do
     * not run the original's Connect-time MODE ISIRCX probe with its
     * 20-second wait; the flag latches if a server volunteers an 800. */
    return impl_of(this)->isIrcx ? 0 : 1;
}

long CChatSocket::Login(const char *nick, const char *user, const char *password,
                        const char *realName)
{
    SocketImpl *impl = impl_of(this);
    if (!IsConnected())
        return CHAT_E_NOTCONNECTED;
    if (!nick || !*nick || !user || !*user)
        return CHAT_E_INVALIDARG;
    EnterCriticalSection(&impl->lock);
    bool already = impl->loggedIn;
    LeaveCriticalSection(&impl->lock);
    if (already)
        return 0;
    if (password && *password && !send_line(impl, std::string("PASS ") + password))
        return CHAT_E_SOCKET;
    if (!send_line(impl, std::string("NICK ") + nick))
        return CHAT_E_SOCKET;
    const char *real = realName && *realName ? realName : user;
    if (!send_line(impl, std::string("USER ") + user + " . . :" + real))
        return CHAT_E_SOCKET;
    EnterCriticalSection(&impl->lock);
    impl->nick = nick;
    LeaveCriticalSection(&impl->lock);
    return 0;
}

long CChatSocket::JoinChannel(const char *channel, const char *key)
{
    if (!channel || !*channel)
        return CHAT_E_INVALIDARG;
    SocketImpl *impl = impl_of(this);
    if (!IsConnected())
        return CHAT_E_NOTCONNECTED;
    std::string line = std::string("JOIN ") + channel;
    if (key && *key)
        line += std::string(" ") + key;
    return send_line(impl, line) ? 0 : CHAT_E_SOCKET;
}

CString CChatSocket::GetNickName(void)
{
    SocketImpl *impl = impl_of(this);
    EnterCriticalSection(&impl->lock);
    CString out(impl->nick.c_str());
    LeaveCriticalSection(&impl->lock);
    return out;
}

CString CChatSocket::GetServer(void)
{
    SocketImpl *impl = impl_of(this);
    EnterCriticalSection(&impl->lock);
    CString out(impl->server.c_str());
    LeaveCriticalSection(&impl->lock);
    return out;
}

long CChatSocket::Send(void *data, unsigned long length)
{
    SocketImpl *impl = impl_of(this);
    if (!data)
        return CHAT_E_INVALIDARG;
    EnterCriticalSection(&impl->lock);
    bool ok = impl->sock != INVALID_SOCKET &&
              send(impl->sock, static_cast<const char *>(data),
                   static_cast<int>(length), 0) == static_cast<int>(length);
    LeaveCriticalSection(&impl->lock);
    return ok ? 0 : CHAT_E_SOCKET;
}

long CChatSocket::SendPrivMessage(const char *target, const char *text)
{
    if (!target || !text)
        return CHAT_E_INVALIDARG;
    return send_line(impl_of(this),
                     std::string("PRIVMSG ") + target + " :" + text)
               ? 0 : CHAT_E_SOCKET;
}

long CChatSocket::SendPrivMessageList(const char **targets, unsigned long count,
                                      const char *text)
{
    if (!targets || !text)
        return CHAT_E_INVALIDARG;
    for (unsigned long i = 0; i < count; i++) {
        long hr = SendPrivMessage(targets[i], text);
        if (hr != 0)
            return hr;
    }
    return 0;
}

long CChatSocket::SendCTCP(const char *target, void *data, unsigned long length, int)
{
    if (!target || !data)
        return CHAT_E_INVALIDARG;
    std::string body("\x01");
    body.append(static_cast<const char *>(data), length);
    body += "\x01";
    return SendPrivMessage(target, body.c_str());
}

long CChatSocket::PeekMessageA(tagCWMSG *message, unsigned short type, int remove)
{
    if (!message)
        return CHAT_E_INVALIDARG;
    return impl_of(this)->queue.take(message, type, remove) == 0 ? 0 : 1;
}

long CChatSocket::WaitForMessage(tagCWMSG *message, unsigned short type, int remove,
                                 unsigned long timeout)
{
    if (!message)
        return CHAT_E_INVALIDARG;
    return impl_of(this)->queue.wait(message, type, remove, timeout) == 0 ? 0 : 1;
}

long CChatSocket::WaitForNextMessage(unsigned long timeout, CChatChannel **channel)
{
    SocketImpl *impl = impl_of(this);
    unsigned long deadline = GetTickCount() + timeout;
    tagCWMSG scratch;
    for (;;) {
        if (impl->queue.take(&scratch, 0, FALSE) == 0) { /* peek: message stays queued */
            if (channel)
                *channel = NULL;
            FreeMessage(&scratch);
            return 0;
        }
        EnterCriticalSection(&impl->lock);
        std::vector<CChatChannel *> channels = impl->channels;
        LeaveCriticalSection(&impl->lock);
        for (size_t i = 0; i < channels.size(); i++) {
            if (impl_of(channels[i])->queue.take(&scratch, 0, FALSE) == 0) {
                if (channel) {
                    channels[i]->AddRef();
                    *channel = channels[i];
                }
                FreeMessage(&scratch);
                return 0;
            }
        }
        if (GetTickCount() >= deadline)
            return 1;
        Sleep(10);
    }
}

long CChatSocket::ChangeNick(const char *nick)
{
    if (!nick || !*nick)
        return CHAT_E_INVALIDARG;
    /* The stored nick changes when the server echoes the NICK back
     * (HandleNickMessage), not optimistically here. */
    if (!send_line(impl_of(this), std::string("NICK ") + nick))
        return CHAT_E_SOCKET;
    return 0;
}

long CChatSocket::ListChannels(const char *mask)
{
    std::string line = "LIST";
    if (mask && *mask)
        line += std::string(" ") + mask;
    return send_line(impl_of(this), line) ? 0 : CHAT_E_SOCKET;
}

long CChatSocket::ListXChannelsPICS(const char *mask)
{
    if (!impl_of(this)->isIrcx)
        return CHAT_E_NOTIRCX;
    std::string line = "LISTX";
    if (mask && *mask)
        line += std::string(" ") + mask;
    return send_line(impl_of(this), line) ? 0 : CHAT_E_SOCKET;
}

long CChatSocket::SendMOTDRequest(void)
{
    return send_line(impl_of(this), "MOTD") ? 0 : CHAT_E_SOCKET;
}

long CChatSocket::SendPropCommand(const char *target, const char *prop)
{
    if (!target || !*target || !prop || !*prop)
        return CHAT_E_INVALIDARG;
    return send_line(impl_of(this),
                     std::string("PROP ") + target + " " + prop)
               ? 0
               : CHAT_E_SOCKET;
}

long CChatSocket::WhoIs(const char *nick)
{
    if (!nick || !*nick)
        return CHAT_E_INVALIDARG;
    return send_line(impl_of(this), std::string("WHOIS ") + nick) ? 0 : CHAT_E_SOCKET;
}

/* ---- CChatChannel ---- */

CChatChannel::CChatChannel(CChatSocket *) : m_refCount(1), m_impl(NULL) {}

CChatChannel::~CChatChannel(void)
{
    ChannelImpl *impl = impl_of(this);
    if (impl) {
        for (size_t i = 0; i < impl->members.size(); i++)
            impl->members[i]->Release();
        delete impl;
    }
}

int CChatChannel::AddRef(void) { return (int)InterlockedIncrement(&m_refCount); }

int CChatChannel::Release(void)
{
    long count = InterlockedDecrement(&m_refCount);
    if (count == 0)
        delete this;
    return (int)count;
}

CString CChatChannel::GetName(void)
{
    ChannelImpl *impl = impl_of(this);
    return CString(impl ? impl->name.c_str() : "");
}

CString CChatChannel::GetTopic(void)
{
    ChannelImpl *impl = impl_of(this);
    if (!impl)
        return CString();
    SocketImpl *s = impl_of(impl->socket);
    EnterCriticalSection(&s->lock);
    CString out(impl->topic.c_str());
    LeaveCriticalSection(&s->lock);
    return out;
}

CChatMember *CChatChannel::LookupMember(const char *nick)
{
    if (!nick)
        return NULL;
    ChannelImpl *impl = impl_of(this);
    for (size_t i = 0; i < impl->members.size(); i++)
        if (_stricmp(impl_of(impl->members[i])->nick.c_str(), nick) == 0) {
            impl->members[i]->AddRef();
            return impl->members[i];
        }
    return NULL;
}

long CChatChannel::SendMessageA(const char *text)
{
    if (!text)
        return CHAT_E_INVALIDARG;
    ChannelImpl *impl = impl_of(this);
    return impl->socket->SendPrivMessage(impl->name.c_str(), text);
}

long CChatChannel::SendCTCP(void *data, unsigned long length, int flag)
{
    ChannelImpl *impl = impl_of(this);
    return impl->socket->SendCTCP(impl->name.c_str(), data, length, flag);
}

long CChatChannel::Leave(void)
{
    /* SendMessageA code 0xe in the original; the channel object is
     * dropped when the server's PART echo arrives (PerformDelete). */
    ChannelImpl *impl = impl_of(this);
    SocketImpl *s = impl_of(impl->socket);
    return send_line(s, std::string("PART ") + impl->name) ? 0 : CHAT_E_SOCKET;
}

long CChatChannel::PeekMessageA(tagCWMSG *message, unsigned short type, int remove)
{
    if (!message)
        return CHAT_E_INVALIDARG;
    return impl_of(this)->queue.take(message, type, remove) == 0 ? 0 : 1;
}

namespace {

/* DoBan: empty mask is E_INVALIDARG; the operator gate applies only
 * when our own member object exists, as in the original. */
long send_ban(CChatChannel *channel, const char *mask, int remove)
{
    if (!mask || !*mask)
        return CHAT_E_INVALIDARG;
    CChatMember *me = me_member(channel);
    if (me && impl_of(me)->status != 2)
        return CHAT_E_NOTOPERATOR;
    ChannelImpl *impl = impl_of(channel);
    std::string line = "MODE " + impl->name + (remove ? " -b " : " +b ") + mask;
    return send_line(impl_of(impl->socket), line) ? 0 : CHAT_E_SOCKET;
}

} // namespace

long CChatChannel::AddBan(const char *mask) { return send_ban(this, mask, 0); }
unsigned long CChatChannel::Get_dwMode(void) { return impl_of(this)->dwMode; }
CString CChatChannel::GetKey(void) { return CString(impl_of(this)->key.c_str()); }
unsigned long CChatChannel::GetMode(void) { return impl_of(this)->dwMode; }
unsigned long CChatChannel::GetSecurity(void) { return impl_of(this)->security; }
unsigned long CChatChannel::GetUserLimit(void) { return impl_of(this)->userLimit; }
long CChatChannel::ListBans(void)
{
    CChatMember *me = me_member(this);
    if (me && impl_of(me)->status != 2)
        return CHAT_E_NOTOPERATOR;
    ChannelImpl *impl = impl_of(this);
    return send_line(impl_of(impl->socket), "MODE " + impl->name + " b") ? 0
                                                                          : CHAT_E_SOCKET;
}
long CChatChannel::RemoveBan(const char *mask) { return send_ban(this, mask, 1); }
long CChatChannel::SetKey(const char *key)
{
    CChatMember *me = me_member(this);
    if (me && impl_of(me)->status != 2)
        return CHAT_E_NOTOPERATOR;
    ChannelImpl *impl = impl_of(this);
    std::string line = "MODE " + impl->name + " ";
    if (!key || !*key)
        line += "-k " + impl->key;
    else
        line += std::string("+k ") + key;
    return send_line(impl_of(impl->socket), line) ? 0 : CHAT_E_SOCKET;
}
long CChatChannel::SetMode(unsigned long mode)
{
    ChannelImpl *impl = impl_of(this);
    if (mode == impl->dwMode)
        return 0;
    CChatMember *me = me_member(this);
    if (me && impl_of(me)->status != 2)
        return CHAT_E_NOTOPERATOR;
    /* FUN_100073f0 appends one signed letter per changed bit, i/t/n/m. */
    unsigned long changed = mode ^ impl->dwMode;
    std::string line = "MODE " + impl->name + " ";
    const unsigned long bits[] = {8, 0x10, 0x20, 0x40};
    const char letters[] = {'i', 't', 'n', 'm'};
    for (size_t i = 0; i < 4; i++)
        if (changed & bits[i]) {
            line += (mode & bits[i]) ? '+' : '-';
            line += letters[i];
        }
    return send_line(impl_of(impl->socket), line) ? 0 : CHAT_E_SOCKET;
}
long CChatChannel::SetSecurity(unsigned long security)
{
    ChannelImpl *impl = impl_of(this);
    if (security == impl->security)
        return 0;
    CChatMember *me = me_member(this);
    if (me && impl_of(me)->status != 2)
        return CHAT_E_NOTOPERATOR;
    if (security != 1 && security != 2 && security != 3)
        return CHAT_E_INVALIDARG;
    std::string line = "MODE " + impl->name + " ";
    if (impl->security == 3)
        line += "-p";
    else if (impl->security == 2)
        line += "-s";
    if (security == 3)
        line += "+p";
    else if (security == 2)
        line += "+s";
    return send_line(impl_of(impl->socket), line) ? 0 : CHAT_E_SOCKET;
}
long CChatChannel::SetTopic(const char *topic)
{
    if (!topic)
        return CHAT_E_INVALIDARG;
    ChannelImpl *impl = impl_of(this);
    return send_line(impl_of(impl->socket),
                     std::string("TOPIC ") + impl->name + " :" + topic)
               ? 0 : CHAT_E_SOCKET;
}
long CChatChannel::SetUserLimit(unsigned long limit)
{
    ChannelImpl *impl = impl_of(this);
    if (limit == impl->userLimit)
        return 0;
    if (limit != 0xFFFFFFFFUL && limit > 0x7FFFFFFFUL)
        return CHAT_E_INVALIDARG;
    CChatMember *me = me_member(this);
    if (me && impl_of(me)->status != 2)
        return CHAT_E_NOTOPERATOR;
    std::string line = "MODE " + impl->name + " ";
    if (limit == 0xFFFFFFFFUL) {
        line += "-l";
    } else {
        char digits[16];
        _snprintf_s(digits, sizeof digits, _TRUNCATE, "%lu", limit);
        line += std::string("+l ") + digits;
    }
    return send_line(impl_of(impl->socket), line) ? 0 : CHAT_E_SOCKET;
}

/* ---- CChatMember ---- */

CChatMember::CChatMember(CChatChannel *) : m_refCount(1), m_userData(0), m_impl(NULL) {}
CChatMember::~CChatMember(void) { delete impl_of(this); }

int CChatMember::AddRef(void) { return (int)InterlockedIncrement(&m_refCount); }

int CChatMember::Release(void)
{
    long count = InterlockedDecrement(&m_refCount);
    if (count == 0)
        delete this;
    return (int)count;
}

CChatChannel *CChatMember::GetChannel(void)
{
    MemberImpl *impl = impl_of(this);
    if (impl && impl->channel)
        impl->channel->AddRef();
    return impl ? impl->channel : NULL;
}

CString CChatMember::GetNickName(void)
{
    MemberImpl *impl = impl_of(this);
    return CString(impl ? impl->nick.c_str() : "");
}

CString CChatMember::GetRealName(void) { return CString(impl_of(this)->realName.c_str()); }
ChatStatus CChatMember::GetStatus(void)
{
    return static_cast<ChatStatus>(impl_of(this)->status);
}
unsigned long CChatMember::GetUserData(void) { return m_userData; }
CString CChatMember::GetUserNameA(void) { return CString(impl_of(this)->userName.c_str()); }
long CChatMember::Kick(const char *reason)
{
    MemberImpl *impl = impl_of(this);
    if (!impl || !impl->channel)
        return CHAT_E_NOTCONNECTED;
    ChannelImpl *cimpl = impl_of(impl->channel);
    std::string line = "KICK " + cimpl->name + " " + impl->nick;
    if (reason)
        line += std::string(" :") + reason;
    return send_line(impl_of(cimpl->socket), line) ? 0 : CHAT_E_SOCKET;
}

long CChatMember::SendCTCP(void *data, unsigned long length, int flag)
{
    MemberImpl *impl = impl_of(this);
    if (!impl)
        return CHAT_E_NOTCONNECTED;
    return impl_of(impl->channel)->socket->SendCTCP(impl->nick.c_str(), data, length, flag);
}

long CChatMember::SetStatus(ChatStatus status)
{
    MemberImpl *impl = impl_of(this);
    if (!impl || !impl->channel)
        return CHAT_E_NOTCONNECTED;
    CChatMember *me = me_member(impl->channel);
    if (!me || impl_of(me)->status != 2)
        return CHAT_E_FAIL;
    /* Transition table: demoting an operator takes two MODE lines. */
    const char *first = NULL;
    const char *second = NULL;
    switch (static_cast<unsigned long>(status)) {
    case 0:
        first = impl->status == 2 ? "-o" : "-v";
        if (impl->status == 2)
            second = "-v";
        break;
    case 1:
        first = impl->status == 2 ? "-o" : "+v";
        if (impl->status == 2)
            second = "+v";
        break;
    case 2:
        first = "+o";
        break;
    default:
        return CHAT_E_FAIL;
    }
    ChannelImpl *cimpl = impl_of(impl->channel);
    SocketImpl *s = impl_of(cimpl->socket);
    if (!send_line(s, "MODE " + cimpl->name + " " + first + " " + impl->nick))
        return CHAT_E_SOCKET;
    if (second &&
        !send_line(s, "MODE " + cimpl->name + " " + second + " " + impl->nick))
        return CHAT_E_SOCKET;
    return 0;
}
void CChatMember::SetUserData(unsigned long data) { m_userData = data; }
