# chatwrap.dll drop-in: inventory and plan

Phase 2's fourth module, scoped 16 December 2026 from `dumpbin`, `pefile`
and the symbol map. Steps 1–3 below are done: [`src/chatwrap`](../src/chatwrap/)
holds the recovered header and a loadable DLL exporting the client's
61 symbols with exact mangled names, with the plain-IRC socket core
working against miniircd (remaining methods still `E_NOTIMPL`).
Step 4's plain-IRC membership handlers (Nick, Part/Kick/Quit, join
notifications) and the WhoIs/List/MOTD/Kick sends are also done, as
are channel modes end to end: `HandleModes` (dwMode bits, security,
user limit, key/ban/member-mode sub-handlers posting `0xfbb`/`0xfbc`/
`0xfb4`/`0xfca` with pre-change payloads), ban-list numerics, the
`ChatStatus` values (0/1/2 from NAMES prefixes and `+v`/`+o`), and
every mode setter with the original's operator gates and wire
strings — verified by `check.exe modes` against the scripted
`fakeircd.py` (miniircd speaks only `±k`). What remains of step 4 is
the numeric-result family (WHOIS/WHO replies, LIST, MOTD bodies,
errors) and IRCX. `chatwrap.dll` (81,408 bytes,
2.0.0.220) is V-Chat's IRC/IRCX engine: three C++ classes exported by
mangled name, **231 exports** in total. It imports only KERNEL32 (17),
USER32 (1), MFC42 (39) and MSVCRT (16); sockets come from MFC's
`CAsyncSocket` lineage inside MFC42, not from a direct Winsock import.

## What a drop-in must actually satisfy

`vchat20.exe` imports **61** of the 231 exports (counted with pefile):
the `CChatSocket` constructor, `ChatInitialize`/`ChatTerminate`, and

- **CChatSocket (24):** AddRef, ChangeNick, Close, Connect, FreeMessage,
  GetNickName, GetServer, IsConnected, IsIRCX, JoinChannel, ListChannels,
  ListXChannelsPICS, Login, PeekMessageA, Release, Send, SendCTCP,
  SendMOTDRequest, SendPrivMessage, SendPrivMessageList, SendPropCommand,
  WaitForMessage, WaitForNextMessage, WhoIs
- **CChatChannel (21):** AddBan, AddRef, Get_dwMode, GetKey, GetMode,
  GetName, GetSecurity, GetTopic, GetUserLimit, Leave, ListBans,
  LookupMember, PeekMessageA, Release, RemoveBan, SendCTCP, SendMessageA,
  SetKey, SetMode, SetSecurity, SetTopic, SetUserLimit
- **CChatMember (12):** AddRef, GetChannel, GetNickName, GetRealName,
  GetStatus, GetUserData, GetUserNameA, Kick, Release, SendCTCP,
  SetStatus, SetUserData

The loader only needs those 61 to resolve, but a faithful drop-in should
export all 231 names (scripting hosts use more of the surface) with the
unimplemented remainder returning the original's error codes, never
silently succeeding. The symbol map names 515 functions; the largest are
`HandleNickMessage` (1309 B), `Connect` (1173 B) and `HandleResultCode`
(1162 B), which is where the IRCX behaviour lives.

## ABI constraints (the hard part, all observed)

- **C++ mangled names + `__thiscall`.** Declare the classes in C++ with
  the same public signatures (`undname` recovers them, e.g.
  `long __thiscall CChatSocket::Connect(char const *)`) and the MSVC
  mangling follows. No `.def` tricks needed beyond exporting.
- **MFC42 `CString` crosses the boundary.** Several imports return
  `CString` by value (`GetRealName`, `GetNickName`, `GetServer`, …) or
  take `CString&`. The caller constructs those objects with MFC42's own
  constructor, so the drop-in must speak MFC 4.2's layout: one
  `char*` member pointing past a `CStringData` header
  (`nRefs`, `nDataLength`, `nAllocLength` — client code reads the length
  at `data-8`, e.g. `0x004186d0`). Modern MFC/ATL `CString` is a
  different ABI, so **do not link modern MFC**: implement the small
  `CString` subset chatwrap uses (39 MFC42 imports to inventory first,
  mostly CString, CAsyncSocket, CPtrList/CMap helpers) inside the
  drop-in, layout-compatible where it crosses the boundary.
- **`tagCWMSG` message structs** are heap-allocated by chatwrap, posted
  to the client's window/message queue and freed with the static
  `FreeMessage`. The client reads fixed offsets: type `u16` at +0
  (e.g. `0xfd2` = Pong, posted by `HandlePongMessage`), payload pointers
  at +4/+8/+0xC/+0x10 (see the dispatch in `vchat20.exe` `0x0040e843`).
  Recover the full layout and every message-type constant from the
  decompilation before writing the socket core.
- **Reference counting, not destruction:** the client never imports the
  destructors; objects die through `Release`. Internal layouts of
  `CChatSocket`/`CChatChannel`/`CChatMember` only matter where the
  client reads members directly — inventory those offsets from
  `vchat20.exe` before freezing class layouts.
- **No COM evidence in the client link.** The README's "COM IDispatch
  wrappers" line is unconfirmed: there is no `chatwrap.tlb` in the
  workbench and no Dispatch/`CVC*` symbols in the client map. Treat
  COM as out of scope until a consumer shows up.

## Suggested order

1. Headers: demangle all 231 exports; recover `tagCWMSG`, message-type
   constants and the direct member offsets the client touches.
2. Skeleton DLL exporting all 231, the 61 imported ones returning
   honest errors; prove `vchat20.exe` loads it beside the exe.
3. Socket core (`ChatInitialize`, `Connect`, `Login`, message pump)
   against miniircd, using [`presence.py`](../python/openvchat_mcp/presence.py)
   as the oracle peer — the same harness as `tests/test_presence.py`.
4. Channel/member state and handlers in symbol-size order
   (Nick, ResultCode, Who, Modes, WhoIs…), IRCX (`IsIRCX`, `ACCESS`/
   `PROP` via `SendPropCommand`) after plain IRC passes.
5. Live swap check with the real client (HANDOFF step 3 session).
