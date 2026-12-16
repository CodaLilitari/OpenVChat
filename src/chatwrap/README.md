# chatwrap.dll drop-in (Phase 2, socket core)

**Status: loadable; every client-imported method implemented
(plain IRC and the IRCX reply/send surface); unproven against the
real client.** This builds a 32-bit `chatwrap.dll` exporting
the 61 symbols `vchat20.exe` imports, under their exact MSVC mangled
names. `ChatInitialize`/`Terminate`, `Connect`, `Login`, `JoinChannel`,
channel/member messaging, `CWMSG` queues (`Peek`/`Wait`/`FreeMessage`),
PING/PONG, topic/member tracking, membership churn (JOIN/PART/KICK/
QUIT/NICK as `0xfa5`/`0xfa6`/`0xfa7`/`0xfa9`/`0xfac`), the numeric
reply family (login `0xfa3`, WHOIS/WHO/LIST/MOTD results, generic
`0xfa1`), channel modes
(MODE/324/367/368 in as `0xfbb`/`0xfbc`/`0xfb4`/`0xfca`/`0xfbe`/`0xfbf`;
every setter out with the original's operator gates), and the
`WhoIs`/`ListChannels`/`SendMOTDRequest`/`Kick` sends behave against
real and scripted IRC servers
(`check.exe live`/`modes`/`numerics` through miniircd and the
scripted `fakeircd.py`). The full inventory and build order are in
[docs/chatwrap-dropin-plan.md](../../docs/chatwrap-dropin-plan.md).

Not yet proven against the real client: object layouts are this
implementation's own (pimpl), and the original's Connect-time
`MODE ISIRCX` probe (with its 20-second wait) is deliberately not
replicated — `IsIRCX` latches only if a server volunteers an 800.
The CWMSG payload conventions follow the original's decompilation
exactly, cross-checked against its own copy/free switch tables:
channel `0xfc1`/`0xfc3` carry member/text/nick-on-lookup-failure,
direct `0xfc2`/`0xfc4` carry a recipient string array, sender and
text, and CTCP diverts to `0xfd1`/`0xfd0` with a
`{member, nick, recipients, data, len, notice}` payload.

## Build

```powershell
src\chatwrap\build.ps1
```

That compiles the DLL, diffs `dumpbin /exports` against
`expected-imports.txt` (the client's 61 imports, mangled), runs the
unit checks (symbol resolution, error codes `0x80040012/0F/14`,
refcounts, MFC42-layout `CString`), and — when `pip install miniircd`
has been done — the live stage: two `CChatSocket`s connect, log in,
join `#room`, exchange channel messages as `CWMSG`s both ways, look
each other up, round-trip a `PING`/`0xfd2`, and propagate a topic.

## Files

- `chatwrap.h` — the recovered declarations (61 methods across
  `CChatSocket`/`CChatChannel`/`CChatMember`, `tagCWMSG`, `ChatStatus`).
  Keep signatures byte-exact: the mangling is the ABI.
- `chatwrap.cpp` — the stubs. Real behaviour lands here in the plan's
  order (socket core against miniircd first).
- `cstring42.cpp` — the MFC 4.2-layout `CString` subset. Read its
  allocator warning before returning non-empty strings to real callers.
- `expected-exports.txt` — all 231 original exports (ordinal + name),
  for the day the skeleton grows past the client's 61.
- `expected-imports.txt` — the 61 this skeleton exports today.
