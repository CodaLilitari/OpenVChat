# Live test: an agent avatar in the real V-Chat 2.0 client

HANDOFF step 3, staged 16 December 2026. Everything runs locally; never point
an agent at the Museum's public server (`msvchatsvr.webredirect.org`) without
its keepers' permission — `vchat_connect` refuses that host.

## Already proven (no install needed)

- Two `presence` Sessions through miniircd, a real IRCd: mutual places,
  avatars, say, whisper, gesture, facing (`tests/test_presence.py::RealIrcd`,
  needs `pip install miniircd`).
- The `pwChecksum` an agent must announce: 0 for `.png`, `vwp.signature`
  for `.vwp` (see [protocol.md](protocol.md)).
- A portable `innoextract` of the Museum suite does **not** run: `vchat20.exe`
  (hash-identical to the analysed 2.0.0.220) exits 0 within seconds, with or
  without its System32 DLLs beside it, and logs no Application Error. The
  installer also writes `HKLM\Software\Microsoft\V-Chat\2.0` (`Installdir`,
  `NewWorldsDir`), which no portable extract provides. Use the real install.

## Steps (Andrei at the screen for the UAC prompts)

1. Install the Museum suite as Administrator from
   `Downloads\V-Chat\originals\msvchat-museum\Microsoft V-Chat 2.0 Suite Setup.zip`
   (unzip, run the setup `.exe`). Note the install folder it chooses.
2. Start the local IRC server (no admin):
   `python -m pip install miniircd` once, then
   `python -m miniircd --listen 127.0.0.1 --ports 6667`
   (module form if `miniircd` is importable; otherwise run its `miniircd.py`).
3. Start the MCP server from `python/`: `python -m openvchat_mcp`
   (stdio) or `python -m openvchat_mcp --http 8765` (HTTP; see agents.md).
4. Agent side: `vchat_connect` to `127.0.0.1:6667`, then `vchat_join`
   `#V-ChatLobby`. Set the channel topic to include `v:{-a Lobby}` (any IRC
   client, or the first joiner as channel operator) — without it the real
   client treats the channel as chat-only and renders no world.
5. Client side: launch V-Chat, connect to server `127.0.0.1`, join
   `#V-ChatLobby`, enter the 3D view.
6. Agent side: `vchat_say`, `vchat_gesture` (wave), `vchat_walk` /
   `vchat_go_to` across the room, `vchat_whisper` to the client's nick.

## Pass bar (record each with a screenshot or log line)

- The agent's avatar is visible in the client's 3D view (not `default.png`
  fallback), moves when it walks, and plays the wave gesture.
- Chat and whisper text arrive in the client's log; client chat reaches
  `vchat_wait`/`vchat_look` events.
- Event Viewer shows no new Application Error (1000) for `vchat20.exe`
  (`0xc0000409`/`0xc0000005`) during the session.
- Note the exact topic line the client itself writes when it creates a
  channel, and how often places arrive (settles the last protocol unknowns).

File the outcome under HANDOFF step 3 with the screenshots kept outside the
repo (they contain game graphics).

## Drop-in swap test (after the stock-client pass above works)

Builds (from each `src\` folder): `vchathlp\build.bat`;
`vchcomp\build.ps1`, `vchpng\build.ps1`, `chatwrap\build.ps1`,
`vcgfx20\build.ps1`. Each produces `src\<name>\build\<name>.dll` and
runs its own checks first — never swap in a DLL whose checks are red.

One at a time, relaunches between swaps; keep the client's own copy
renamed beside it (`<name>.dll.orig` in whichever folder the install
put it — install dir or SysWOW64) so any step rolls back instantly:

1. `vchathlp.dll` — byte-verified codec; expect no visible change.
2. `vchcomp.dll`, then `vchpng.dll` — era-source rebuilds with exact
   export sets; watch avatar/world texture loads.
3. `chatwrap.dll` — the real gate. Known risks, in order: the client
   allocates chatwrap classes with **its own `sizeof`** while ours
   are pimpl-sized; `CString` values crossing the boundary pair
   allocators across CRT heaps (UCRT vs the client's MSVCRT/MFC42).
   If it crashes on connect, record the faulting module/offset from
   Event Viewer before rolling back — that offset decides whether
   the fix is layout or allocator work. If it runs, repeat step 6
   above and compare behavior (join, chat both ways, gestures).
4. `vcgfx20.dll` — **observation only**: it is a COM skeleton that
   renders nothing. Success here means the client starts, gets past
   `CreateVCGfx` and its Init call, and fails somewhere visible and
   recordable (which call, what HRESULT path) — that trace is the
   specification for renderer work. Roll back immediately after.
5. `vcgfx20` + `chatwrap` together only if each survived alone.

Also on the list for this session: the V-Worlds runtime retest
(`vworlds-revival-pub` `docs/runtime-retest-2026-12.md` — Admin
install, `vwprops` registration, Spuck/MUD/Basic-client checks).
