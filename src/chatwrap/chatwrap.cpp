/* OpenVChat drop-in for chatwrap.dll: SKELETON (plan step 2).
 *
 * Exports the 61 symbols vchat20.exe imports so the client can load this
 * DLL; nothing here talks to a network yet. Unimplemented operations
 * return E_NOTIMPL (0x80004001) rather than pretending to succeed.
 * AddRef/Release, GetUserData/SetUserData and the empty-string getters
 * behave for real because the load check exercises them; everything
 * that would need a socket, a channel list or a message queue is stubbed.
 * See docs/chatwrap-dropin-plan.md for the order the real work lands in.
 */
#include <stdlib.h>
#include "chatwrap.h"

#define CHAT_E_NOTIMPL ((long)0x80004001L)

long __cdecl ChatInitialize(void) { return CHAT_E_NOTIMPL; }
long __cdecl ChatTerminate(void) { return CHAT_E_NOTIMPL; }

/* ---- CChatSocket ---- */

CChatSocket::CChatSocket(void) : m_refCount(1) {}
CChatSocket::~CChatSocket(void) {}

int CChatSocket::AddRef(void) { return (int)++m_refCount; }

int CChatSocket::Release(void)
{
    long count = --m_refCount;
    if (count == 0)
        delete this;
    return (int)count;
}

void __cdecl CChatSocket::FreeMessage(tagCWMSG *message) { free(message); }

long CChatSocket::ChangeNick(const char *) { return CHAT_E_NOTIMPL; }
long CChatSocket::Close(const char *) { return CHAT_E_NOTIMPL; }
long CChatSocket::Connect(const char *) { return CHAT_E_NOTIMPL; }
CString CChatSocket::GetNickName(void) { return CString(); }
CString CChatSocket::GetServer(void) { return CString(); }
int CChatSocket::IsConnected(void) { return 0; }
long CChatSocket::IsIRCX(void) { return 0; }
long CChatSocket::JoinChannel(const char *, const char *) { return CHAT_E_NOTIMPL; }
long CChatSocket::ListChannels(const char *) { return CHAT_E_NOTIMPL; }
long CChatSocket::ListXChannelsPICS(const char *) { return CHAT_E_NOTIMPL; }
long CChatSocket::Login(const char *, const char *, const char *, const char *)
{
    return CHAT_E_NOTIMPL;
}
long CChatSocket::PeekMessageA(tagCWMSG *, unsigned short, int) { return CHAT_E_NOTIMPL; }
long CChatSocket::Send(void *, unsigned long) { return CHAT_E_NOTIMPL; }
long CChatSocket::SendCTCP(const char *, void *, unsigned long, int)
{
    return CHAT_E_NOTIMPL;
}
long CChatSocket::SendMOTDRequest(void) { return CHAT_E_NOTIMPL; }
long CChatSocket::SendPrivMessage(const char *, const char *) { return CHAT_E_NOTIMPL; }
long CChatSocket::SendPrivMessageList(const char **, unsigned long, const char *)
{
    return CHAT_E_NOTIMPL;
}
long CChatSocket::SendPropCommand(const char *, const char *) { return CHAT_E_NOTIMPL; }
long CChatSocket::WaitForMessage(tagCWMSG *, unsigned short, int, unsigned long)
{
    return CHAT_E_NOTIMPL;
}
long CChatSocket::WaitForNextMessage(unsigned long, CChatChannel **)
{
    return CHAT_E_NOTIMPL;
}
long CChatSocket::WhoIs(const char *) { return CHAT_E_NOTIMPL; }

/* ---- CChatChannel (objects only exist once JoinChannel works) ---- */

CChatChannel::CChatChannel(CChatSocket *) : m_refCount(1) {}
CChatChannel::~CChatChannel(void) {}

int CChatChannel::AddRef(void) { return (int)++m_refCount; }

int CChatChannel::Release(void)
{
    long count = --m_refCount;
    if (count == 0)
        delete this;
    return (int)count;
}

long CChatChannel::AddBan(const char *) { return CHAT_E_NOTIMPL; }
unsigned long CChatChannel::Get_dwMode(void) { return 0; }
CString CChatChannel::GetKey(void) { return CString(); }
unsigned long CChatChannel::GetMode(void) { return 0; }
CString CChatChannel::GetName(void) { return CString(); }
unsigned long CChatChannel::GetSecurity(void) { return 0; }
CString CChatChannel::GetTopic(void) { return CString(); }
unsigned long CChatChannel::GetUserLimit(void) { return 0; }
long CChatChannel::Leave(void) { return CHAT_E_NOTIMPL; }
long CChatChannel::ListBans(void) { return CHAT_E_NOTIMPL; }
CChatMember *CChatChannel::LookupMember(const char *) { return NULL; }
long CChatChannel::PeekMessageA(tagCWMSG *, unsigned short, int)
{
    return CHAT_E_NOTIMPL;
}
long CChatChannel::RemoveBan(const char *) { return CHAT_E_NOTIMPL; }
long CChatChannel::SendCTCP(void *, unsigned long, int) { return CHAT_E_NOTIMPL; }
long CChatChannel::SendMessageA(const char *) { return CHAT_E_NOTIMPL; }
long CChatChannel::SetKey(const char *) { return CHAT_E_NOTIMPL; }
long CChatChannel::SetMode(unsigned long) { return CHAT_E_NOTIMPL; }
long CChatChannel::SetSecurity(unsigned long) { return CHAT_E_NOTIMPL; }
long CChatChannel::SetTopic(const char *) { return CHAT_E_NOTIMPL; }
long CChatChannel::SetUserLimit(unsigned long) { return CHAT_E_NOTIMPL; }

/* ---- CChatMember ---- */

CChatMember::CChatMember(CChatChannel *) : m_refCount(1), m_userData(0) {}
CChatMember::~CChatMember(void) {}

int CChatMember::AddRef(void) { return (int)++m_refCount; }

int CChatMember::Release(void)
{
    long count = --m_refCount;
    if (count == 0)
        delete this;
    return (int)count;
}

CChatChannel *CChatMember::GetChannel(void) { return NULL; }
CString CChatMember::GetNickName(void) { return CString(); }
CString CChatMember::GetRealName(void) { return CString(); }
ChatStatus CChatMember::GetStatus(void) { return CHATSTATUS_PLACEHOLDER; }
unsigned long CChatMember::GetUserData(void) { return m_userData; }
CString CChatMember::GetUserNameA(void) { return CString(); }
long CChatMember::Kick(const char *) { return CHAT_E_NOTIMPL; }
long CChatMember::SendCTCP(void *, unsigned long, int) { return CHAT_E_NOTIMPL; }
long CChatMember::SetStatus(ChatStatus) { return CHAT_E_NOTIMPL; }
void CChatMember::SetUserData(unsigned long data) { m_userData = data; }

