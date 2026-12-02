"""Lists Fallout3.exe 1.7.0.3's vanilla script commands from its static command table.

    py -3 -I tools/re/cmdtable.py <Fallout3.exe> [name ...]

The table range comes from FOSE 1.3b2 (CommandTable.cpp, FALLOUT_VERSION_1_7):
script commands 0x00F54B78..0x00F5A438, console commands 0x00F52B70..0x00F54B50.
CommandInfo is 0x28 bytes: longName, shortName, opcode, helpText, needsParent (u16),
numParams (u16), params, execute, parse, eval, flags.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # works under python -I too
from pe import Image  # noqa: E402

TABLES = {"script": (0x00F54B78, 0x00F5A438), "console": (0x00F52B70, 0x00F54B50)}


def commands(img):
    for kind, (start, end) in TABLES.items():
        for va in range(start, end, 0x28):
            yield {
                "kind": kind,
                "info": va,
                "name": img.cstr(img.u32(va)),
                "short": img.cstr(img.u32(va + 4)),
                "opcode": img.u32(va + 8),
                "needsParent": img.u16(va + 0x10),
                "numParams": img.u16(va + 0x12),
                "params": img.u32(va + 0x14),
                "execute": img.u32(va + 0x18),
                "parse": img.u32(va + 0x1C),
                "eval": img.u32(va + 0x20),
            }


def main():
    img = Image(sys.argv[1])
    wanted = {n.lower() for n in sys.argv[2:]}
    for c in commands(img):
        if wanted and (c["name"] or "").lower() not in wanted and (c["short"] or "").lower() not in wanted:
            continue
        print("%-7s %04X %-28s %-10s info %08X exec %08X eval %08X params %d%s" % (
            c["kind"], c["opcode"], c["name"], c["short"] or "", c["info"], c["execute"], c["eval"],
            c["numParams"], " (ref)" if c["needsParent"] else ""))


if __name__ == "__main__":
    main()
