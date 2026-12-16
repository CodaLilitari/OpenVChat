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
