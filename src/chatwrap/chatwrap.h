/* OpenVChat drop-in replacement for chatwrap.dll: public declarations.
 *
 * Recovered from the original's 231 mangled exports (undname) - this header
 * covers the 61 symbols vchat20.exe 2.0.0.220 actually imports, which is
 * the surface the skeleton implements. See docs/chatwrap-dropin-plan.md.
 *
 * ABI notes:
 * - All methods are __thiscall, long-returning unless noted; no exported
 *   method is virtual. Mangling follows from these declarations, so keep
 *   class names, order of types and const-ness exactly as written.
 * - CString is MFC 4.2's: one char* member pointing past a CStringData
 *   header (nRefs, nDataLength, nAllocLength). Only its layout is declared
 *   here; the skeleton's minimal implementation is in chatwrap.cpp and is
 *   NOT yet safe to hand to a real MFC42 caller beyond empty strings
 *   (allocator pairing across CRT heaps is unresolved - see the plan).
 * - ChatStatus values are recovered (member +0x2c): 0 plain, 1 from
 *   NAMES '+' / MODE +v, 2 from NAMES '@' / MODE +o. Enumerator NAMES
 *   here are ours; only the type name enters the mangling.
 * - tagCWMSG: heap messages posted to the client. Base size 0x10 (52 of
 *   the allocation sites), variants up to 0x70; wType at +0, payload
 *   dwords at +4/+8/+0xC. Freed with the static FreeMessage.
 */
#pragma once

struct tagCWMSG {
    unsigned short wType; /* 0xfa1..0xfd9, e.g. 0xfd2 = Pong */
    unsigned short wPad;
    unsigned long dwParam1;
    unsigned long dwParam2;
    unsigned long dwParam3;
};

enum ChatStatus {
    CHATSTATUS_NONE = 0,
    CHATSTATUS_VOICE = 1,    /* NAMES '+', MODE +v ("visible") */
    CHATSTATUS_OPERATOR = 2  /* NAMES '@', MODE +o */
};

class CString {
public:
    CString();
    CString(const char *text);
    CString(const CString &other);
    ~CString();
    CString &operator=(const CString &other);
    CString &operator=(const char *text);
    operator const char *() const { return m_pchData; }

private:
    char *m_pchData; /* the only member, as in MFC 4.2 */
};

class CChatSocket;
class CChatChannel;
class CChatMember;

long __cdecl ChatInitialize(void);
long __cdecl ChatTerminate(void);

class CChatSocket {
public:
    CChatSocket(void);
    int AddRef(void);
    int Release(void);
    long ChangeNick(const char *nick);
    long Close(const char *reason);
    long Connect(const char *server);
    static void __cdecl FreeMessage(tagCWMSG *message);
    CString GetNickName(void);
    CString GetServer(void);
    int IsConnected(void);
    long IsIRCX(void);
    long JoinChannel(const char *channel, const char *key);
    long ListChannels(const char *mask);
    long ListXChannelsPICS(const char *mask);
    long Login(const char *nick, const char *user, const char *password, const char *realName);
    long PeekMessageA(tagCWMSG *message, unsigned short type, int remove);
    long Send(void *data, unsigned long length);
    long SendCTCP(const char *target, void *data, unsigned long length, int flag);
    long SendMOTDRequest(void);
    long SendPrivMessage(const char *target, const char *text);
    long SendPrivMessageList(const char **targets, unsigned long count, const char *text);
    long SendPropCommand(const char *target, const char *command);
    long WaitForMessage(tagCWMSG *message, unsigned short type, int remove,
                         unsigned long timeout);
    long WaitForNextMessage(unsigned long timeout, CChatChannel **channel);
    long WhoIs(const char *nick);

    /* Drop-in internals (not in the original ABI, never exported):
     * channel/member factories, needed because their ctors are protected. */
    CChatChannel *make_channel(const char *name);
    CChatMember *make_member(CChatChannel *channel, const char *nick);

protected:
    ~CChatSocket(void);

private:
    long m_refCount;
    void *m_impl; /* struct SocketImpl in chatwrap.cpp (not the 1998 layout) */
public:
    void *impl_ptr() const { return m_impl; }
    void set_impl_ptr(void *p) { m_impl = p; }
};

class CChatChannel {
public:
    int AddRef(void);
    int Release(void);
    long AddBan(const char *mask);
    unsigned long Get_dwMode(void);
    CString GetKey(void);
    unsigned long GetMode(void);
    CString GetName(void);
    unsigned long GetSecurity(void);
    CString GetTopic(void);
    unsigned long GetUserLimit(void);
    long Leave(void);
    long ListBans(void);
    CChatMember *LookupMember(const char *nick);
    long PeekMessageA(tagCWMSG *message, unsigned short type, int remove);
    long RemoveBan(const char *mask);
    long SendCTCP(void *data, unsigned long length, int flag);
    long SendMessageA(const char *text);
    long SetKey(const char *key);
    long SetMode(unsigned long mode);
    long SetSecurity(unsigned long security);
    long SetTopic(const char *topic);
    long SetUserLimit(unsigned long limit);

protected:
    CChatChannel(CChatSocket *socket);
    ~CChatChannel(void);

private:
    long m_refCount;
    void *m_impl; /* struct ChannelImpl in chatwrap.cpp */
public:
    void *impl_ptr() const { return m_impl; }
    void set_impl_ptr(void *p) { m_impl = p; }
    friend class CChatSocket;
};

class CChatMember {
public:
    int AddRef(void);
    int Release(void);
    CChatChannel *GetChannel(void);
    CString GetNickName(void);
    CString GetRealName(void);
    ChatStatus GetStatus(void);
    unsigned long GetUserData(void);
    CString GetUserNameA(void);
    long Kick(const char *reason);
    long SendCTCP(void *data, unsigned long length, int flag);
    long SetStatus(ChatStatus status);
    void SetUserData(unsigned long data);

protected:
    CChatMember(CChatChannel *channel);
    ~CChatMember(void);

private:
    long m_refCount;
    unsigned long m_userData;
    void *m_impl; /* struct MemberImpl in chatwrap.cpp */
public:
    void *impl_ptr() const { return m_impl; }
    void set_impl_ptr(void *p) { m_impl = p; }
    friend class CChatSocket;
    friend class CChatChannel;
};
