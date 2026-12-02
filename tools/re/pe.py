"""Minimal read-only access to a 32-bit PE image (stdlib only), for the RE notes.

    from pe import Image
    img = Image("Fallout3.exe")
    img.u32(va), img.cstr(va), img.bytes(va, n), img.find(b"...")  # virtual addresses throughout
"""
import struct


class Image:
    def __init__(self, path):
        self.data = open(path, "rb").read()
        pe = struct.unpack_from("<I", self.data, 0x3C)[0]
        nsec = struct.unpack_from("<H", self.data, pe + 6)[0]
        optsz = struct.unpack_from("<H", self.data, pe + 20)[0]
        opt = pe + 24
        self.base = struct.unpack_from("<I", self.data, opt + 28)[0]
        self.sections = []
        for i in range(nsec):
            o = opt + optsz + i * 40
            name = self.data[o:o + 8].rstrip(b"\0").decode(errors="replace")
            vsize, va, rsize, raw = struct.unpack_from("<IIII", self.data, o + 8)
            self.sections.append((name, self.base + va, vsize, raw, rsize))

    def off(self, va):
        for _, start, vsize, raw, rsize in self.sections:
            if start <= va < start + max(vsize, rsize):
                rel = va - start
                return raw + rel if rel < rsize else None  # None: zero-filled (bss)
        return None

    def va(self, off):
        for _, start, _, raw, rsize in self.sections:
            if raw <= off < raw + rsize:
                return start + off - raw
        return None

    def bytes(self, va, n):
        o = self.off(va)
        return self.data[o:o + n] if o is not None else b"\0" * n

    def u32(self, va):
        return struct.unpack("<I", self.bytes(va, 4))[0]

    def u16(self, va):
        return struct.unpack("<H", self.bytes(va, 2))[0]

    def cstr(self, va, limit=256):
        if not va:
            return None
        o = self.off(va)
        if o is None:
            return None
        return self.data[o:o + limit].split(b"\0")[0].decode(errors="replace")

    def find_all(self, needle):
        out, i = [], self.data.find(needle)
        while i != -1:
            out.append(self.va(i))
            i = self.data.find(needle, i + 1)
        return out
