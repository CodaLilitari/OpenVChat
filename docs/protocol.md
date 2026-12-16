# V-Chat 2.0 on IRC

How V-Chat 2.0.0.220 shows avatars, places and gestures to other users. It was read from `vchat20.exe` and `chatwrap.dll` with Ghidra. **It has not yet been tried against a running V-Chat client.** [`vchatfmt.chatproto`](../python/vchatfmt/chatproto.py) implements it.

V-Chat runs over ordinary IRC (and Microsoft's IRCX when the server offers it). A world is a channel. Everything below travels in `PRIVMSG` lines, either to the channel or to one member.

## Chat and gestures

Chat is plain `PRIVMSG` text.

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

**Public avatar** (type 1, built at `0x004184cc`):

| Type | Field |
| --- | --- |
| `u32` | the sender's IPv4 address, from `gethostbyname` on its own host name (`0x00418347`). Its purpose is not known yet. 0 is likely fine. |
| string, 0-terminated | the avatar's file name, such as `Duggan.png` |
| `u16` | a byte from the avatar object (offset `0x44`) and a byte of stack junk |

The receiver loads the named file from the world's `Avatars` folder, `Shared\Avatars` or its cache (`0x004331b6`). An agent that uses one of the shipped avatars needs no file transfer.

**Private avatar** (type 2): the same fields plus two more bytes. They are scrambled with a keystream seeded from the sender's nickname and the channel's name (`0x0041838b`, `0x00417edf`). Not decoded yet.

## Quoting

`chatwrap.dll` quotes the whole CTCP body twice before sending it (`0x100090e0`):

1. CTCP level (`0x10009170`): `0x01` becomes `\a`, and `\` becomes `\\`.
2. Low level (`0x100091c0`): `0x00`, `0x0A`, `0x0D` and `0x10` become `0x10` followed by `0`, `n`, `r` or `0x10`.

It then wraps the body in `0x01` bytes and sends it as a `PRIVMSG` (or a `NOTICE`). A receiver undoes the low-level quoting first, then the CTCP level.

## Still unknown

- **Which world a channel shows.** The Museum's portals lead to channels named `#V-Chat` plus the world's name (`#V-ChatLobby`, `#V-ChatRedDen`), and the presence draft assumes that. How the client itself decides has not been found. `world.adf` files, which come with downloaded worlds, may be involved.
- How often clients broadcast places (the interval at offset `0xd8` of the session object) and how smoothly receivers move avatars between places.
- How custom avatars travel: the `VCH%04X.TMP` files, `MRUAvatarServers` and `UploadSignature` point to an avatar server.
- The private-avatar keystream.
- Whispers: whether V-Chat sends them as `PRIVMSG` to the member or uses IRCX `WHISPER`.
