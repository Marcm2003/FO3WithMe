"""Lists NPC_ records of a Fallout 3 master with the fields that matter for a puppet base.

    py -3 -I tools/re/esm.py <Fallout3.esm> [EDID-substring ...]

Record header (FO3): type[4] size u32 flags u32 formID u32 vc u32 (24 bytes in groups 20+4).
Compressed records (flag 0x00040000) hold u32 decompressed size + zlib data.
ACBS flags (FO3): 0x1 female, 0x2 essential, 0x4 chargen face preset, 0x8 respawn,
0x10 auto-calc stats, 0x100 use template.
"""
import struct
import sys
import zlib


def subrecords(data):
    i, big = 0, None
    while i + 6 <= len(data):
        typ = data[i:i + 4].decode(errors="replace")
        size = struct.unpack_from("<H", data, i + 4)[0]
        i += 6
        if typ == "XXXX":
            big = struct.unpack_from("<I", data, i)[0]
            i += size
            continue
        if big is not None:
            size, big = big, None
        yield typ, data[i:i + size]
        i += size


def npc_records(path):
    with open(path, "rb") as f:
        buf = f.read()
    i = 0
    # Skip the TES4 header record.
    i += 24 + struct.unpack_from("<I", buf, 4)[0]
    while i < len(buf):
        typ, size, label = buf[i:i + 4], struct.unpack_from("<I", buf, i + 4)[0], buf[i + 8:i + 12]
        if typ != b"GRUP":
            raise ValueError("expected a top-level group at %X" % i)
        if label == b"NPC_":
            j, end = i + 24, i + size
            while j < end:
                rtyp = buf[j:j + 4]
                rsize, rflags, fid = struct.unpack_from("<III", buf, j + 4)
                body = buf[j + 24:j + 24 + rsize]
                if rtyp == b"NPC_":
                    if rflags & 0x00040000:
                        body = zlib.decompress(body[4:])
                    yield fid, rflags, body
                j += 24 + rsize
            return
        i += size


def main():
    wanted = [w.lower() for w in sys.argv[2:]]
    for fid, rflags, body in npc_records(sys.argv[1]):
        fields = {}
        packages = 0
        for typ, val in subrecords(body):
            if typ == "PKID":
                packages += 1
            elif typ not in fields:
                fields[typ] = val
        edid = fields.get("EDID", b"").rstrip(b"\0").decode(errors="replace")
        if wanted and not any(w in edid.lower() for w in wanted):
            continue
        full = fields.get("FULL", b"").rstrip(b"\0").decode(errors="replace")
        acbs = struct.unpack_from("<I", fields["ACBS"])[0] if "ACBS" in fields else 0
        race = struct.unpack_from("<I", fields["RNAM"])[0] if "RNAM" in fields else 0
        script = struct.unpack_from("<I", fields["SCRI"])[0] if "SCRI" in fields else 0
        print("%08X %-36s %-24s acbs %08X race %08X script %08X packages %d%s" % (
            fid, edid, full, acbs, race, script, packages, " (deleted)" if rflags & 0x20 else ""))


if __name__ == "__main__":
    main()
