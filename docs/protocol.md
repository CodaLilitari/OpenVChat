# V-Chat 2.0 on IRC

How V-Chat 2.0.0.220 shows avatars, places and gestures to other users. Originally read from `vchat20.exe` and `chatwrap.dll` with Ghidra, and **live-verified on 16 December 2026 against a running 1998 `vchat20.exe` (2.0.0.220) client on Windows 11 Build 26300** interoperating with OpenVChat's 64-bit SDL3 client over local `miniircd`. [`vchatfmt.chatproto`](../python/vchatfmt/chatproto.py) and [`libvchat`](../libvchat/src/chatproto.cpp) implement it.

V-Chat runs over ordinary IRC (and Microsoft's IRCX when the server offers it). Before sending `NICK`/`USER`, stock `chatwrap.dll` probes `MODE :ISIRCX\r\n` and waits up to 20 seconds if the server does not answer (RFC-1459 servers answer `451 * :You have not registered`, allowing instant login; `miniircd` silently ignores pre-registration `MODE`, so local `miniircd` harnesses should reply `451`). A world is a channel. Everything below travels in `PRIVMSG` lines, either to the channel or to one member.

**Which world a channel shows** comes from the channel **topic**, never from the channel's name: on a topic change the client (`0x0040ed37` → `0x00417072`) looks for a `v:{` block whose `-a` token names the world's `world.adf` URL (or short name; parser `0x00414cff`, builder `0x004060ab` writes `v:{-a <url>}` or `v:{-a <url> -c}`). The block closes with `}` (`0x0046f9c8`), optionally preceded by ` -c` (`0x0046f9cc`). Live testing confirmed `vchat20.exe` (`0x00402808`) lowercases the `-a` URL, looks it up in `Worlds\artwork.map` (an MFC `CMapStringToString` mapping `world.adf` URLs to local world directories), and validates/downloads `world.adf` over plain HTTP via WinInet before entering 3D mode. With no such token the channel is chat-only. Both `python/openvchat_mcp/presence.py` and `libvchat` (`topic_world`) follow the topic the same way — extracting the world folder name from `world.adf` URLs (e.g., `http://.../worlds/lobby/world.adf` → `lobby`) as well as plain world names — keeping the channel-name guess only until a topic arrives.

## Chat and gestures

Chat is plain `PRIVMSG` text. So is a **whisper**: one `PRIVMSG` per recipient (`chatwrap.dll` `0x10006be0`); neither binary contains an IRCX `WHISPER`.

Gestures are CTCP `ACTION`s with fixed words. A V-Chat client that sees one of these words plays the matching gesture on the sender's avatar (`0x0040f064`, word table at `0x0046fe88`):

| Words | Gesture |
| --- | --- |
| `waves` | Wave |
| `smiles` | Happy |
| `flirts` | Flirt |
| `shrugs` | Shrug |
| `looks sad` | Sad |
| `is angry` | Angry |
| `does something silly` | Silly |

Any other `ACTION` shows as an action in the chat log.

## Letters

Nothing in these messages says how letters are written. `vchat20.exe` and `chatwrap.dll` are built with MFC's single-byte library (`MFC42.DLL`), so they pass bytes on, and Windows shows them in the code page of its language: 1252 in the West, 1251 where Cyrillic is written. Two original clients in different countries see each other's letters as nonsense. Today's IRC programs use UTF-8.

OpenVChat ([`letters.cpp`](../libvchat/src/letters.cpp) and [`letters.py`](../python/vchatfmt/letters.py), with [one list of examples](../libvchat/tests/letters.txt) for both) reads and writes like this:

- **Reading.** Valid UTF-8 is UTF-8; text in the old code pages is that only by rare accident. Otherwise it goes by the words. `Привет` in CP1251 is `Ïðèâåò` in CP1252: letters with accents only, capitals where a word has them, and most of them letters that are common in Russian. `café` has one among plain letters. Where the words do not tell, what the same room wrote before decides, and CP1252 if there was nothing.
- **Writing.** CP1252 if the text fits and would be read back the same; else CP1251, if somebody in the room writes that and nobody writes Cyrillic in UTF-8; else UTF-8.
- **Names.** Servers compare bytes, not letters, so nicknames and channels are sent the way they came. A portal joins its channel by the bytes in `hotlinks.txt`. The keystream of private avatars is seeded with the same bytes.

An agent or client can be told another code page (874, 1250 to 1258) for rooms where people use Greek, Central European, Thai or other old letters.

## X-VCHAT messages

Places and avatars are CTCP messages tagged `X-VCHAT`, followed by a space and binary data. The client reads them at `0x0041895a`. Every message starts with four bytes:

| Byte | Meaning |
| --- | --- |
| 0 | type: 0 place, 1 public avatar, 2 private avatar |
| 1 | protocol version, 1. The client ignores messages whose version is ten or more away from its own. |
| 2 | the letter `U` |
| 3 | checksum: the low byte of the sum of all the message's bytes, counted with this byte as 0 |

**Place** (type 0, 17 bytes, built at `0x004186d0`): x, y and z as `f32`, then a heading byte. The heading turns 2π/256 a step from east toward north: 0 east, 64 north, 128 west, 192 south. The client makes the direction (cos, 0, sin) from it (`0x004336c8`). The y value is the avatar's eye height, which the world's height limits bound.

A client broadcasts its place to the channel. Each broadcast is rate-limited, and every fifth one also sends the server a `PING`. A client also sends its place straight to a member who has just joined.

The rate limit is adaptive (session+`0xd8`, in milliseconds). It starts at 1000 on each (re)connect (`0x0040e225`); the broadcaster (`0x004186d0`) skips a place while less than the interval has passed since the last one. Every fifth broadcast — or every broadcast while the interval sits at its 8000 ms cap — also sends `PING <server>` (format at `0x004702b8`) and stamps the time. When the `PONG` comes back (chatwrap `HandlePongMessage`, event `0xfd2`, handled at `0x004188ff`), the round trip becomes the new interval: taken as-is when it shrank, averaged with the old value when it grew, and clamped to [1000, 8000] ms either way. Receivers do not interpolate: a received place is stored and handed straight to the avatar's graphics object (`0x004182a2` → `0x004330fc`), so remote avatars snap from place to place and all smoothness comes from this sender-side rate. An agent should pace places the same way — `presence.py`'s one place a second while walking matches the client's floor.

**Public avatar** (type 1, built at `0x004184cc`):

| Type | Field |
| --- | --- |
| `u32` | the sender's IPv4 address, from `gethostbyname` on its own host name (`0x00418347`). The receiver stores it and never reads it; 0 is fine. |
| string, 0-terminated | the avatar's file name, such as `Duggan.png` |
| `u16` | `LoadImage`'s `pwChecksum` for the sender's file, at avatar+`0x44` on both sides. Only the `.vwp` loader sets it (vcgfx20.dll `0x11003513` → `0x110039b9` → vchathlp.dll export #6): the signature of the file's 5-byte key, `vwp.signature`. Every other extension (`.png`, `.gif`, `.bmp`, `.jpg`) leaves it 0. The stock sender copies two bytes from a one-byte variable, so its high byte is stack junk. |

The receiver loads the named file from the world's `Avatars` folder, `Shared\Avatars` or its cache (`0x004331b6`), then demands the full received `u16` equal its own file's checksum (`0x00433501`; its own avatar and the default fallbacks are exempt). On a mismatch it falls back to `default.png`. So an agent sends `chatproto.avatar_extra(file, bytes)`: 0 for a shipped `.png` (which matches, where a stock client's junk byte often would not), or the true signature for a `.vwp`. An agent that uses one of the shipped avatars needs no file transfer.

**Private avatar** (type 2): the same fields, scrambled, plus two trailing bytes. The sender (`0x0041842b`) draws two key bytes (each 1 to 254), XORs everything after the four-byte header with a keystream seeded from the sender's nickname, the channel's name and those two bytes as a string (`0x0041838b`), appends the key bytes in the clear, and only then counts the checksum. The keystream (`0x00418bd8`, `0x00418c0a`) starts at `0x11`, adds each seed byte as a signed char, throws one step away, then steps `state = state * 0x343FD + 0x269EC3` using bits 16–23 of the state. `chatproto.encode_avatar`/`decode` implement this (they take the sender's nick and channel), with a round-trip test in `python/tests/test_presence.py`.

## Custom avatars: publish and download

Publishing an avatar ("avatar server" in the UI; recent servers kept in `MRUAvatarServers`) is an HTTP handshake around an FTP upload, all read from `vchat20.exe` and implemented as an open server in [`python/openvchat_avatar_server`](../python/openvchat_avatar_server/):

0. **Session initialization** (`?InitializeUpload`): HTTP GET `<server>?InitializeUpload` returns `FILE SERVER RESPONSE` with `Result=6`, `Cookie=<int32>`, `ServerType=<int>`, `IsStaging=<0|1>`, a banner line count, and banner text lines.
1. **Publish request** (`0x00427adf`, sent by the WinInet helper at `0x00426fc9`, `Accept: */*`): HTTP GET `<server>?Publish?FileName=<name>&Replace=0|1`, plus `&PubName=<name>&Cookie=<decimal>&Pwd=<scrambled>&NewPub=1` when publishing under a publisher name. File names and publisher names go through the `E`-hex encoder at `0x00417d44` (60 safe ASCII bytes at `0x00470230`: `0-9`, `A-D`, `F-Y`, `` ` ``, `a-y`; all other bytes including `E`, `Z`, `z` become `E<hh>` lowercase hex). `Pwd` is XOR-scrambled with `0x004178a1` using the 4-byte little-endian cookie seeded via `0x0041786c` (`state = 0x45A353BA`, per signed byte `state = ROL32(state + sb, 7)`, then ANSI LCG `state = state * 0x41C64E6D + 0x3039` at `0x00417856`) and then `E`-hex encoded (`0x004177a9`).
2. **Server reply** (`0x004285e3`): plain text after a `FILE SERVER RESPONSE` line, starting with `Result=<code>` (13-entry jump table at `0x00428a70`):
   - `0` bad/expired cookie (followed by `Cookie=<new>`)
   - `1` upload approved (`UploadSignature=<int32>`, `UploadTo=<ftp url>`)
   - `2` invalid filename
   - `3` publisher already exists (`Cookie=<new>`)
   - `4` bad password (`Cookie=<new>`)
   - `5` server error message (single message line)
   - `6` `InitializeUpload` OK (`Cookie`, `ServerType`, `IsStaging`, banner count + lines)
   - `7` upload complete without public URL (e.g. held in staging)
   - `8` file exists (`Replace=0`)
   - `9` upload published (`AvailableURL=<url>`)
   - `10` already published (optional `AvailableURL=<url>`)
   - `11` server full / quota exceeded
   - `12` extended response
3. **FTP upload** (`0x004274ac`): the `UploadTo` URL is parsed with `AfxParseURL`, opened as an anonymous WinInet FTP connection, and the file is streamed binary in 4 KB chunks to the URL's path.
4. **Completion notice**: HTTP GET `<server>?UploadComplete?UploadSignature=<decimal>`, where the signature is computed from the server's 32-bit `UploadSignature` challenge by `0x00417781` (seed `0x0041786c` on its 4 little-endian bytes, then four more calls to `0x00417856`). Staging servers hold the avatar for human validation before anyone can download it (the strings beside `0x004872e6` say so).

Downloading is the mirror image without the handshake: the client fetches an avatar file (or an avatar list, `avatars.lst`) by ordinary HTTP/FTP URL (the dialog at `0x0040ba55` gives `http://vchat.microsoft.com/avatars/avatars.lst` and `ftp://someplace.com/janedoe/avatars/JaneDoe$FirstAv.png` as its examples) into its cache, using a tick-named `VCH%04X.TMP` temporary *directory* under it (`0x00407517`). An agent never needs any of this to be seen: shipped avatar names resolve locally on receivers, as above.

## Quoting

`chatwrap.dll` quotes the whole CTCP body twice before sending it (`0x100090e0`):

1. CTCP level (`0x10009170`): `0x01` becomes `\a`, and `\` becomes `\\`.
2. Low level (`0x100091c0`): `0x00`, `0x0A`, `0x0D` and `0x10` become `0x10` followed by `0`, `n`, `r` or `0x10`.

It then wraps the body in `0x01` bytes and sends it as a `PRIVMSG` (or a `NOTICE`). A receiver undoes the low-level quoting first, then the CTCP level.

## Still unknown

- Whether any historical Microsoft `avatars.lst` format had extra metadata columns beyond one filename/URL per line (`openvchat_avatar_server` serves one filename per CRLF line, which matches the simple list dialog).
- Live confirmation against 1998 `vchat20.exe` is **complete** (see [live-test.md](live-test.md)): public avatar (`CLUCK.PNG` / `Duggan.png`), place floats + heading + double CTCP quoting, chat, whispers, and `/me waves` gestures all interoperated cleanly in both directions between stock `vchat20.exe` and 64-bit `openvchat-client.exe`.
