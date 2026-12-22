"""Letters in V-Chat's files and chat: UTF-8, and the alphabets of Windows in 1998.

The original V-Chat keeps and sends one byte a letter, in the alphabet ("code page") of its computer's
language, and nothing says which. libvchat/src/letters.cpp does the same as this file, and
libvchat/tests/letters.txt has examples that both have to get right.

    letters.read(b"\\xcf\\xf0\\xe8\\xe2\\xe5\\xf2")     # 'Привет'
    letters.write("Привет")                        # the same bytes: CP1251, as a Russian Windows has it
    letters.write("Привет 🖤")                     # UTF-8, since no old alphabet has everything in it
"""
import sys

AUTOMATIC = 0           # tell CP1252 and CP1251 apart by what is written
WESTERN = 1252
CYRILLIC = 1251
CODE_PAGES = (874, *range(1250, 1259))

_OTHER_CAPITALS = frozenset(b"\xA1\xA3\xA5\xA8\xAA\xAF\xB2\xBD\x80\x81\x8A\x8C\x8D\x8E\x8F")
_OTHER_SMALL = frozenset(b"\xA2\xB3\xB4\xB8\xBA\xBC\xBE\xBF\x83\x90\x9A\x9C\x9D\x9E\x9F")
_COMMON = frozenset("оеаинтсрвлкмдпу".encode("cp1251"))         # four letters of five in Russian
_UMLAUTS = frozenset("åäöüæøßÅÄÖÜÆØ".encode("cp1252"))         # people list these


def _alphabet(page):
    """The 128 letters from 0x80 on; bytes without a letter stand for themselves, as on Windows."""
    out = []
    for b in range(0x80, 0x100):
        try:
            out.append(bytes([b]).decode(f"cp{page}"))
        except UnicodeDecodeError:
            out.append(chr(b))
    return "".join(out)


_LETTERS = {page: _alphabet(page) for page in CODE_PAGES}
_ENCODE = {page: {**{chr(b): b for b in range(128)}, **{c: 0x80 + i for i, c in reversed(list(enumerate(high)))}}
           for page, high in _LETTERS.items()}


def decode(data: bytes, code_page: int) -> str:
    high = _LETTERS[code_page]
    return "".join(chr(b) if b < 0x80 else high[b - 0x80] for b in data)


def encode(text: str, code_page: int):
    """The bytes, or None if the text has letters that the code page does not."""
    table = _ENCODE[code_page]
    try:
        return bytes(table[c] for c in text)
    except KeyError:
        return None


def looks_cyrillic(data: bytes) -> int:
    """Would these bytes make sense in Russian and its relatives (above 0), or rather in a Western language
    (below 0)? Between them, 0: too little to go by."""
    score, i = 0, 0
    while i < len(data):
        plain = high = main = common = umlauts = capitals = 0
        strange = first_capital = False                         # strange: no letter in CP1252
        while i < len(data):
            b = data[i]
            if 0x41 <= b <= 0x5A or 0x61 <= b <= 0x7A:
                plain += 1
                i += 1
                continue
            if b < 0xC0 and b not in _OTHER_CAPITALS and b not in _OTHER_SMALL:
                break
            if 0xC0 <= b < 0xE0 or b in _OTHER_CAPITALS:
                capitals += 1
                first_capital = first_capital or high == 0
            high += 1
            main += b >= 0xC0
            strange = strange or 0xA0 <= b < 0xC0
            common += (b + 0x20 if 0xC0 <= b < 0xE0 else b) in _COMMON
            umlauts += b in _UMLAUTS
            i += 1
        i += 1
        if main == 0:
            continue
        if plain > 0 and high <= plain * 2:                     # café, été, Übergröße
            score -= high
        elif high > 1:
            if not (capitals in (0, high) or (capitals == 1 and first_capital)):
                score -= high
            elif strange:
                score += high + 1
            elif common * 2 >= high and (umlauts < high or high > 4):
                score += high
    return score


def is_utf8(data: bytes) -> bool:
    try:
        data.decode("utf-8")
        return True
    except UnicodeDecodeError:
        return False


def read(data: bytes, code_page: int = AUTOMATIC, rather_cyrillic: bool = False) -> str:
    """The text that somebody's bytes stand for: UTF-8 if they are that, else the code page. When it is up
    to the letters themselves and they do not tell, rather_cyrillic decides."""
    try:
        return data.decode("utf-8")
    except UnicodeDecodeError:
        pass
    if code_page in CODE_PAGES:
        return decode(data, code_page)
    score = looks_cyrillic(data)
    return decode(data, CYRILLIC if score > 0 or (score == 0 and rather_cyrillic) else WESTERN)


def spells(data: bytes, text: str) -> bool:
    """Are these bytes this text, in UTF-8 or any old alphabet? For passwords, which nobody should guess at."""
    return data == text.encode("utf-8", "replace") or any(encode(text, page) == data for page in CODE_PAGES)


def write(text: str, read_back: bool = True) -> bytes:
    """For names and texts in files: the first of CP1252, CP1251 and UTF-8 from which read() gets the same
    text back. An original V-Chat of the right language shows the first two properly.

    read_back=False is for passwords. Nobody has to read them, only to type them again; see spells()."""
    for page in (WESTERN, CYRILLIC):
        data = encode(text, page)
        if data is not None and (not read_back or read(data) == text):
            return data
    return text.encode("utf-8", "replace")


def print_every_letter():
    """For command line programs. When their output goes to a file or another program, Windows gives Python
    an old alphabet for it, and print() stops with an error at the first letter that is not in that."""
    for stream in (sys.stdout, sys.stderr):
        if not hasattr(stream, "reconfigure") or (stream.encoding or "").lower().startswith("utf"):
            continue
        if stream.isatty():
            stream.reconfigure(errors="backslashreplace")
        else:
            stream.reconfigure(encoding="utf-8")
