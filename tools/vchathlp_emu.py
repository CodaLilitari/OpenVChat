#!/usr/bin/env python3
"""Runs the original vchathlp.dll in a CPU emulator, without Windows.

vchathlp.dll is V-Chat's private-avatar codec. This harness loads your own copy
of it into Unicorn, stands in for the few Windows and C-runtime functions it
imports, and calls its exports. OpenVChat uses it to check its own codec
(python/vchatfmt/vwp.py) against the original, and it will check the drop-in
replacement of vchathlp.dll the same way.

Needs: pip install unicorn
Usage: tools/vchathlp_emu.py <vchathlp.dll> <avatar.png> [<more.png> ...]
       compares the original's encoder and decoders with vchatfmt.vwp on each PNG.

OpenVChat ships no V-Chat files; use the copy extracted by extract_originals.sh.
"""
import os
import struct
import sys

from unicorn import Uc, UcError, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE, UC_PROT_ALL
from unicorn.x86_const import (UC_X86_REG_EAX, UC_X86_REG_ESP, UC_X86_REG_EIP, UC_X86_REG_GDTR,
                               UC_X86_REG_DS, UC_X86_REG_ES, UC_X86_REG_SS, UC_X86_REG_FS)

IMAGE_BASE = 0x12000000
STUB_BASE = 0x70000000
HEAP_BASE = 0x20000000
HEAP_SIZE = 0x01000000
STACK_BASE = 0x00100000
STACK_SIZE = 0x00100000
TIB_BASE = 0x00010000
GDT_BASE = 0x00020000
RETURN_TRAP = STUB_BASE + 0xFFF0

# Exports of vchathlp.dll 2.0.0.220, by ordinal (see docs/binary-notes.md).
EXPORTS = {1: 0x12001CA0, 2: 0x12001BE0, 3: 0x12001480, 4: 0x12001030, 5: 0x12001AD0, 6: 0x120012E0}


class VchathlpEmulator:
    def __init__(self, dll_path, tick=0x12345678):
        with open(dll_path, "rb") as f:
            self.image = f.read()
        self.tick = tick
        self.rand_state = 0
        self.files = {}            # name (bytes) -> contents, for CreateFileA
        self.handles = {}
        self.heap_top = HEAP_BASE
        self.uc = Uc(UC_ARCH_X86, UC_MODE_32)
        self._map_image()
        self.uc.mem_map(HEAP_BASE, HEAP_SIZE, UC_PROT_ALL)
        self.uc.mem_map(STACK_BASE, STACK_SIZE, UC_PROT_ALL)
        self.uc.mem_map(TIB_BASE, 0x1000, UC_PROT_ALL)
        self.uc.mem_write(TIB_BASE, struct.pack("<I", 0xFFFFFFFF))   # empty SEH chain
        self._segments()
        self.uc.hook_add(UC_HOOK_CODE, self._on_stub, begin=STUB_BASE, end=STUB_BASE + 0x10000)

    # --- loading -------------------------------------------------------------

    def _segments(self):
        """Flat code and data segments, and FS pointing at a thread information block,
        which the functions' exception-handling prologues use."""
        def entry(base, limit, access, flags):
            return struct.pack("<Q", (limit & 0xFFFF) | ((base & 0xFFFFFF) << 16) | (access << 40)
                               | (((limit >> 16) & 0xF) << 48) | (flags << 52) | (((base >> 24) & 0xFF) << 56))
        gdt = (entry(0, 0, 0, 0)
               + entry(0, 0xFFFFF, 0x9A, 0xC)          # 0x08: code
               + entry(0, 0xFFFFF, 0x92, 0xC)          # 0x10: data
               + entry(TIB_BASE, 0xFFF, 0x92, 0x4))    # 0x18: FS
        self.uc.mem_map(GDT_BASE, 0x1000, UC_PROT_ALL)
        self.uc.mem_write(GDT_BASE, gdt)
        self.uc.reg_write(UC_X86_REG_GDTR, (0, GDT_BASE, len(gdt) - 1, 0))
        for reg in (UC_X86_REG_DS, UC_X86_REG_ES, UC_X86_REG_SS):
            self.uc.reg_write(reg, 0x10)
        self.uc.reg_write(UC_X86_REG_FS, 0x18)

    def _map_image(self):
        img = self.image
        pe = struct.unpack_from("<I", img, 0x3C)[0]
        sections = struct.unpack_from("<H", img, pe + 6)[0]
        opt_size = struct.unpack_from("<H", img, pe + 20)[0]
        opt = pe + 24
        base, = struct.unpack_from("<I", img, opt + 28)
        if base != IMAGE_BASE:
            raise ValueError(f"unexpected image base {base:#x}")
        size_of_image, size_of_headers = struct.unpack_from("<II", img, opt + 56)
        self.uc.mem_map(IMAGE_BASE, (size_of_image + 0xFFF) & ~0xFFF, UC_PROT_ALL)
        self.uc.mem_write(IMAGE_BASE, img[:size_of_headers])
        self.sections = []
        for i in range(sections):
            o = opt + opt_size + i * 40
            vsize, va, rsize, raw = struct.unpack_from("<IIII", img, o + 8)
            self.sections.append((va, max(vsize, rsize), raw))
            self.uc.mem_write(IMAGE_BASE + va, img[raw:raw + min(rsize, max(vsize, rsize))])
        self.uc.mem_map(STUB_BASE, 0x10000, UC_PROT_ALL)
        self.uc.mem_write(STUB_BASE, b"\xC3" * 0x10000)
        self.stubs = {}
        imports_rva, = struct.unpack_from("<I", img, opt + 104)
        o = self._rva_to_offset(imports_rva)
        n = 0
        while True:
            ilt, _, _, name_rva, iat = struct.unpack_from("<IIIII", img, o)
            if name_rva == 0:
                break
            dll = self._cstring(name_rva).upper()
            p = self._rva_to_offset(ilt or iat)
            slot = iat
            while True:
                entry, = struct.unpack_from("<I", img, p)
                if entry == 0:
                    break
                if entry & 0x80000000:
                    name = f"#{entry & 0xFFFF}"
                else:
                    name = self._cstring(entry + 2)
                stub = STUB_BASE + 16 * n
                n += 1
                if name == "_adjust_fdiv":      # a variable, not a function
                    stub = HEAP_BASE + HEAP_SIZE - 16
                self.stubs[stub] = (dll, name)
                self.uc.mem_write(IMAGE_BASE + slot, struct.pack("<I", stub))
                p += 4
                slot += 4
            o += 20

    def _rva_to_offset(self, rva):
        for va, size, raw in self.sections:
            if va <= rva < va + size:
                return raw + rva - va
        raise ValueError(f"RVA {rva:#x} is outside every section")

    def _cstring(self, rva):
        o = self._rva_to_offset(rva)
        return self.image[o:self.image.index(b"\0", o)].decode("ascii")

    # --- the functions vchathlp.dll imports -----------------------------------

    def _arg(self, i):
        esp = self.uc.reg_read(UC_X86_REG_ESP)
        return struct.unpack("<I", self.uc.mem_read(esp + 4 + 4 * i, 4))[0]

    def _alloc(self, size):
        addr = self.heap_top
        self.heap_top = (self.heap_top + max(size, 1) + 15) & ~15
        if self.heap_top > HEAP_BASE + HEAP_SIZE - 64:
            raise MemoryError("emulated heap is full")
        return addr

    def _on_stub(self, uc, address, size, _):
        if address == RETURN_TRAP:
            uc.emu_stop()
            return
        dll, name = self.stubs.get(address, ("?", "?"))
        result, args = 0, 0                    # args: stdcall arguments to pop
        if name in ("#823", "malloc"):         # operator new, malloc
            result = self._alloc(self._arg(0))
        elif name in ("#825", "free", "#1168", "_initterm", "??1type_info@@UAE@XZ"):
            result = HEAP_BASE + HEAP_SIZE - 0x100 if name == "#1168" else 0
        elif name == "srand":
            self.rand_state = self._arg(0)
        elif name == "rand":
            self.rand_state = (self.rand_state * 214013 + 2531011) & 0xFFFFFFFF
            result = (self.rand_state >> 16) & 0x7FFF
        elif name == "GetTickCount":
            result = self.tick
        elif name == "CreateFileA":
            args = 7
            path = bytes(uc.mem_read(self._arg(0), 260)).split(b"\0")[0]
            if path in self.files:
                handle = 0x100 + len(self.handles) * 4
                self.handles[handle] = [self.files[path], 0]
                result = handle
            else:
                result = 0xFFFFFFFF
        elif name == "GetFileSize":
            args = 2
            result = len(self.handles[self._arg(0)][0])
        elif name == "SetFilePointer":
            args = 4
            handle, distance, method = self._arg(0), self._arg(1), self._arg(3)
            data, pos = self.handles[handle]
            pos = {0: 0, 1: pos, 2: len(data)}[method] + struct.unpack("<i", struct.pack("<I", distance))[0]
            self.handles[handle][1] = pos
            result = pos
        elif name == "ReadFile":
            args = 5
            handle, buf, n, done = self._arg(0), self._arg(1), self._arg(2), self._arg(3)
            data, pos = self.handles[handle]
            chunk = data[pos:pos + n]
            uc.mem_write(buf, chunk)
            self.handles[handle][1] = pos + len(chunk)
            if done:
                uc.mem_write(done, struct.pack("<I", len(chunk)))
            result = 1
        elif name == "CloseHandle":
            args = 1
            result = 1
        else:
            raise RuntimeError(f"vchathlp.dll called {dll}!{name}, which the harness does not provide")
        esp = uc.reg_read(UC_X86_REG_ESP)
        ret = struct.unpack("<I", uc.mem_read(esp, 4))[0]
        uc.reg_write(UC_X86_REG_ESP, esp + 4 + 4 * args)
        uc.reg_write(UC_X86_REG_EAX, result)
        uc.reg_write(UC_X86_REG_EIP, ret)

    # --- calling exports ------------------------------------------------------

    def call(self, ordinal, *args):
        """Calls an export (cdecl) and returns EAX as a signed HRESULT."""
        sp = STACK_BASE + STACK_SIZE - 0x1000
        frame = struct.pack("<I", RETURN_TRAP) + b"".join(struct.pack("<I", a & 0xFFFFFFFF) for a in args)
        sp -= len(frame)
        self.uc.mem_write(sp, frame)
        self.uc.reg_write(UC_X86_REG_ESP, sp)
        self.uc.emu_start(EXPORTS[ordinal], RETURN_TRAP, count=50_000_000)
        return struct.unpack("<i", struct.pack("<I", self.uc.reg_read(UC_X86_REG_EAX)))[0]

    def put(self, data):
        addr = self._alloc(len(data) + 1)
        self.uc.mem_write(addr, bytes(data) + b"\0")
        return addr

    def get(self, addr, n):
        return bytes(self.uc.mem_read(addr, n))

    def u32(self, addr):
        return struct.unpack("<I", self.get(addr, 4))[0]

    # #4: encode a buffer with a password
    def encode(self, data, password):
        src, name, size = self.put(data), self.put(password), self.put(b"\0" * 4)
        hr = self.call(4, src, len(data), name, 0, size)          # size query
        if hr:
            raise RuntimeError(f"export #4 failed: {hr & 0xFFFFFFFF:#x}")
        n = self.u32(size)
        out = self.put(b"\0" * n)
        hr = self.call(4, src, len(data), name, out, size)
        if hr:
            raise RuntimeError(f"export #4 failed: {hr & 0xFFFFFFFF:#x}")
        return self.get(out, self.u32(size))

    # #6: decode in place
    def decode_in_place(self, data):
        buf, size, sig = self.put(data), self.put(b"\0" * 4), self.put(b"\0" * 4)
        hr = self.call(6, buf, len(data), size, sig)
        if hr:
            raise RuntimeError(f"export #6 failed: {hr & 0xFFFFFFFF:#x}")
        return self.get(buf, self.u32(size)), self.u32(sig) & 0xFFFF

    # #3: decode into a new buffer
    def decode(self, data):
        src, size, sig = self.put(data), self.put(b"\0" * 4), self.put(b"\0" * 4)
        hr = self.call(3, src, len(data), 0, size, sig)            # size query
        if hr:
            raise RuntimeError(f"export #3 failed: {hr & 0xFFFFFFFF:#x}")
        out = self.put(b"\0" * self.u32(size))
        hr = self.call(3, src, len(data), out, size, sig)
        if hr:
            raise RuntimeError(f"export #3 failed: {hr & 0xFFFFFFFF:#x}")
        return self.get(out, self.u32(size)), self.u32(sig) & 0xFFFF

    # #1: the 16-bit signature of a buffer
    def signature(self, data):
        src, sig = self.put(data), self.put(b"\0" * 4)
        hr = self.call(1, src, len(data), sig)
        if hr:
            raise RuntimeError(f"export #1 failed: {hr & 0xFFFFFFFF:#x}")
        return self.u32(sig) & 0xFFFF

    # #2: the 16-bit signature of a file
    def file_signature(self, data):
        self.files[b"avatar.vwp"] = bytes(data)
        return self.call(2, self.put(b"avatar.vwp"), 1) & 0xFFFF

    # #5: does a file's password match? 0 = yes, 1 = no, negative = error
    def check_password(self, data, password):
        self.files[b"avatar.vwp"] = bytes(data)
        return self.call(5, self.put(b"avatar.vwp"), self.put(password))


def main(argv):
    if len(argv) < 1:
        print(__doc__.strip())
        return 1
    here = os.path.dirname(os.path.abspath(__file__))
    sys.path.insert(0, os.path.join(here, "..", "python"))
    from vchatfmt import letters, originals, vwp

    letters.print_every_letter()
    dll_arg = argv[0]
    avatar_args = argv[1:]
    if dll_arg.lower() == "auto" or dll_arg.lower().endswith((".png", ".vwp")):
        if dll_arg.lower().endswith((".png", ".vwp")):
            avatar_args = argv
        dll_arg = originals.find_binary("vchathlp.dll")
        if not dll_arg:
            print("error: could not locate vchathlp.dll; run 'python -m vchatfmt setup' or pass its path.", file=sys.stderr)
            return 1
    if not avatar_args:
        print(__doc__.strip())
        return 1

    failures = 0
    for i, path in enumerate(avatar_args):
        with open(path, "rb") as f:
            png = f.read()
        tick = 0x00C0FFEE + 7919 * i
        password = f"Pass{i}word"
        emu = VchathlpEmulator(dll_arg, tick=tick)
        theirs = emu.encode(png, password.encode())
        ours = vwp.encode(png, password, key=vwp.key_from_tick(tick))
        checks = {
            "encoders agree byte for byte": theirs == ours,
            "#6 decodes ours to the PNG": emu.decode_in_place(ours)[0] == png,
            "#3 decodes ours to the PNG": emu.decode(ours)[0] == png,
            "we decode theirs to the PNG": vwp.decode(theirs, password)[0] == png,
            "#1 signature matches ours": emu.signature(ours) == vwp.signature(ours),
            "#2 file signature matches ours": emu.file_signature(ours) == vwp.signature(ours),
            "#6 signature matches ours": emu.decode_in_place(ours)[1] == vwp.signature(ours),
            "#5 accepts the right password": emu.check_password(ours, password.encode()) == 0,
            "#5 rejects a wrong password": emu.check_password(ours, b"wrong") == 1,
        }
        bad = [name for name, ok in checks.items() if not ok]
        failures += bool(bad)
        print(f"{os.path.basename(path)}: " + ("all checks pass" if not bad else "FAILED: " + "; ".join(bad)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
