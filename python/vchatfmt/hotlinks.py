"""hotlinks.txt: web links and portals on a world's objects.

Parsing follows V-Chat's own reader (vcgfx20.dll, 0x110101ef), including its
strictness: any line it cannot read makes it drop every hotlink in the file, so
read() raises FormatError for such a line instead of skipping it.

    links = hotlinks.load("hotlinks.txt")
    links.append(hotlinks.Hotlink("portal06", hotlinks.PORTAL, server="irc.example.org",
                                  channel="#V-ChatLobby", description="Portal to the Lobby"))
    hotlinks.save(links, "hotlinks.txt")

Each field is in whatever letters it was written in (see letters.py). What it says is for people, but a
channel's name is also an address: servers know bytes, so channel_bytes keeps it as the file has it.
"""
from dataclasses import dataclass, field, replace
from typing import List, Optional, Tuple

from . import letters
from ._binary import FormatError

WEB_LINK = "URL"
PORTAL = "VCHAT"


@dataclass
class Hotlink:
    object: str
    kind: str = WEB_LINK
    address: str = ""          # web links: the URL to open
    server: str = ""           # portals: the IRC server
    channel: str = ""          # portals: the channel to join
    description: str = ""      # shown in the status bar
    editable: bool = False     # portals: a homespace's owner may change it
    walk_in: bool = False      # portals: walking into the object uses it (objects named portal<digit>)
    enabled: bool = True       # portals: when off, a click only beeps
    reach: float = 10000.0     # portals: how far away a click still works
    destination: Optional[Tuple[float, float, float, float, float, float]] = None  # x, y, z, then direction
    channel_bytes: bytes = field(default=b"", repr=False, compare=False)       # set by load()

    def spelled_channel(self) -> bytes:
        """The channel as servers know it."""
        old = self.channel_bytes
        return old if old and letters.read(old) == self.channel else self.channel.encode("utf-8", "replace")


def _field(text, delimiter):
    """One field, the way the client splits it: returns (value, rest) or raises FormatError."""
    text = text.lstrip()
    if text.startswith('"'):
        close = text.find('"', 1)
        if close < 0:
            raise FormatError("a quote is never closed")
        cut = text.find(delimiter, close + 1) if delimiter else len(text)
        if cut < 0:
            raise FormatError("a field is missing")
    else:
        cut = text.find(delimiter) if delimiter else len(text)
        if cut < 0:
            raise FormatError("a field is missing")
    value = text[:cut].strip().replace('"', "")
    return value, text[cut + 1:] if delimiter else ""


def _flag(value):
    return value == "1"


def parse_line(line) -> Hotlink:
    rest = line.rstrip("\r\n")
    name, rest = _field(rest, ",")
    kind, rest = _field(rest, ",")
    link = Hotlink(object=name.lower(), kind=kind)
    if kind == WEB_LINK:
        link.address, rest = _field(rest, ",")
        link.description, _ = _field(rest, "")
        return link
    if kind != PORTAL:
        raise FormatError(f"unknown hotlink type {kind!r}; V-Chat knows {WEB_LINK} and {PORTAL}")
    link.server, rest = _field(rest, ",")
    link.channel, rest = _field(rest, ",")
    link.description, rest = _field(rest, ",")
    flags = []
    for _ in range(3):
        value, rest = _field(rest, ",")
        flags.append(_flag(value))
    link.editable, link.walk_in, link.enabled = flags
    try:
        value, rest = _field(rest, ",")
    except FormatError:
        value, rest = _field(rest, "")
    link.reach = float(value or 0)
    numbers = []
    for i in range(6):
        try:
            value, rest = _field(rest, "," if i < 5 else "")
        except FormatError:
            break
        if not value:
            break
        numbers.append(float(value))
    if len(numbers) == 6:
        link.destination = tuple(numbers)
    return link


def read(text) -> List[Hotlink]:
    links = []
    for number, line in enumerate(text.splitlines(), 1):
        try:
            links.append(parse_line(line))
        except (FormatError, ValueError) as error:
            raise FormatError(f"line {number}: {error}. V-Chat would drop every hotlink in this file.") from None
    return links


_NAMES = ("object", "address", "server", "channel", "description")


def load(path) -> List[Hotlink]:
    # Bytes that are not ASCII stay apart from everything until the fields are: a letter of two bytes may
    # end in one that would count as a space or the end of a line.
    with open(path, "rb") as f:
        links = read(f.read().decode("ascii", "surrogateescape"))
    for link in links:
        link.channel_bytes = link.channel.encode("ascii", "surrogateescape")
        for name in _NAMES:
            setattr(link, name, letters.read(getattr(link, name).encode("ascii", "surrogateescape")))
        link.object = link.object.lower()
    return links


def _quote(value):
    if '"' in value:
        raise FormatError("a hotlink field cannot contain a double quote")
    return f'"{value}"'


def _number(value):
    return f"{value:g}"


def format_line(link: Hotlink) -> str:
    if not link.object:
        raise FormatError("a hotlink needs an object name")
    if link.kind == WEB_LINK:
        if "," in link.address:
            raise FormatError("a web address cannot contain a comma here; V-Chat would split it")
        return f"{_quote(link.object)},URL,{link.address},{_quote(link.description)}"
    if link.kind != PORTAL:
        raise FormatError(f"unknown hotlink type {link.kind!r}")
    for value in (link.server, link.channel):
        if "," in value or not value:
            raise FormatError("a portal needs a server and a channel, without commas")
    parts = [_quote(link.object), "VCHAT", link.server, link.channel, _quote(link.description),
             "1" if link.editable else "0", "1" if link.walk_in else "0", "1" if link.enabled else "0",
             _number(link.reach)]
    if link.destination is not None:
        if len(link.destination) != 6:
            raise FormatError("a destination is six numbers: x, y, z and the direction's x, y, z")
        parts += [_number(v) for v in link.destination]   # six plain fields, which the client can read back
    return ",".join(parts)


def write(links) -> str:
    return "\r\n".join(format_line(link) for link in links) + "\r\n"


def save(links, path):
    def bytes_of(link):
        # Names and descriptions as an original V-Chat can show them; addresses as today's servers want them.
        raw = {name: getattr(link, name).encode("utf-8", "replace") for name in _NAMES}
        raw.update(object=letters.write(link.object), description=letters.write(link.description),
                   channel=link.spelled_channel())
        return replace(link, **{name: data.decode("ascii", "surrogateescape") for name, data in raw.items()})

    text = write(bytes_of(link) for link in links)
    with open(path, "wb") as f:
        f.write(text.encode("ascii", "surrogateescape"))
