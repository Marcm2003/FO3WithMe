"""Disassembly helpers for the RE notes (needs `pip install capstone`).

    python tools/re/disasm.py <Fallout3.exe> fn <va> [max]     one function, linear, until ret + padding
    python tools/re/disasm.py <Fallout3.exe> callers <va>      every `call rel32` / `jmp rel32` to va
    python tools/re/disasm.py <Fallout3.exe> refs <value>      instructions that use value as an immediate
                                                            or displacement (globals, vtables, strings)
    python tools/re/disasm.py <Fallout3.exe> str <text>        where a string is and who pushes it

Calls to addresses in KNOWN are printed with their name, and immediates that point at a string
print the string, so one function's listing is usually enough to see what it does.
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # works under python -I too
from pe import Image  # noqa: E402

import capstone  # noqa: E402

# Everything named in docs/RE-NOTES.md, so listings read like code.
KNOWN = {
    0x00401000: "FormHeap_Allocate",
    0x00401010: "FormHeap_Free",
    0x0043CDA0: "CreateFormInstance",
    0x00444630: "DataHandler::AddForm",
    0x00455190: "LookupFormByID",
    0x00517950: "ExtractArgs",
    0x00518F70: "DisableRef",
    0x00522910: "SetPosAxis",
    0x00522B50: "SetAngleAxis",
    0x00539280: "PlaceAtMe",
    0x0061B850: "QueueUIMessage",
    0x006CE8A0: "SaveLoadGame::SaveGame",
    0x006EDBE0: "Main::Frame",
    0x006F4D30: "Actor::StopMoving",
    0x006F7BD0: "Actor::SetGhost",
    0x007010B0: "Actor::SetRestrained",
    0x00C0050A: "DynamicCast",
    0x00C0018C: "__security_check_cookie",
    0x0106CDCC: "g_dataHandler",
    0x0107A104: "g_thePlayer",
    0x0107A0D4: "g_OSGlobals",
    0x01079CA4: "g_saveLoadGame",
    0x00F46078: "RTTI_TESForm",
    0x00F47AA8: "RTTI_TESObjectREFR",
    0x00F47AC4: "RTTI_Actor",
    0x00F47C40: "RTTI_MobileObject",
    0x00F6BAB4: "RTTI_Character",
    0x00F46B24: "RTTI_TESNPC",
}


class Code:
    def __init__(self, path):
        self.img = Image(path)
        self.md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
        self.md.detail = False
        text = [s for s in self.img.sections if s[0] == ".text"][0]
        _, self.text_va, self.text_size, self.text_raw, _ = text

    def insns(self, va, count):
        return self.md.disasm(self.img.bytes(va, count * 15), va)

    def note(self, op_str):
        notes = []
        for tok in op_str.replace("[", " ").replace("]", " ").replace(",", " ").replace("+", " ").split():
            if not tok.startswith("0x"):
                continue
            try:
                v = int(tok, 16)
            except ValueError:
                continue
            if v in KNOWN:
                notes.append(KNOWN[v])
            elif v > 0x00D00000 and self.img.off(v) is not None:
                s = self.img.cstr(v, 80)
                if s and len(s) >= 3 and all(32 <= ord(c) < 127 for c in s):
                    notes.append(repr(s))
        return ("    ; " + ", ".join(notes)) if notes else ""

    def fn(self, va, limit=400):
        seen_ret = False
        for i, ins in enumerate(self.insns(va, limit)):
            if i >= limit:
                break
            if seen_ret and ins.mnemonic in ("int3", "nop"):
                break
            print("%08X  %-6s %s%s" % (ins.address, ins.mnemonic, ins.op_str, self.note(ins.op_str)))
            seen_ret = ins.mnemonic in ("ret", "retn")

    def text_bytes(self):
        return self.img.data[self.text_raw:self.text_raw + self.text_size]

    def callers(self, target):
        data = self.text_bytes()
        out = []
        for i in range(len(data) - 5):
            if data[i] in (0xE8, 0xE9):
                rel = struct.unpack_from("<i", data, i + 1)[0]
                src = self.text_va + i
                if (src + 5 + rel) & 0xFFFFFFFF == target:
                    out.append((src, "call" if data[i] == 0xE8 else "jmp"))
        return out

    def refs(self, value):
        data = self.text_bytes()
        needle = struct.pack("<I", value)
        out = []
        i = data.find(needle)
        while i != -1:
            # Try instruction starts a few bytes before the operand.
            for back in range(1, 8):
                start = self.text_va + i - back
                ins = next(self.md.disasm(self.img.bytes(start, 15), start), None)
                if ins and ins.address + ins.size >= self.text_va + i + 4 and ("0x%x" % value) in ins.op_str:
                    out.append(ins)
                    break
            i = data.find(needle, i + 1)
        return out


def main():
    code = Code(sys.argv[1])
    cmd = sys.argv[2]
    if cmd == "fn":
        code.fn(int(sys.argv[3], 16), int(sys.argv[4]) if len(sys.argv) > 4 else 400)
    elif cmd == "callers":
        for src, kind in code.callers(int(sys.argv[3], 16)):
            print("%08X  %s" % (src, kind))
    elif cmd == "refs":
        for ins in code.refs(int(sys.argv[3], 16)):
            print("%08X  %-6s %s" % (ins.address, ins.mnemonic, ins.op_str))
    elif cmd == "str":
        text = sys.argv[3].encode()
        for va in code.img.find_all(text + b"\0"):
            print("string at %08X" % va)
            for ins in code.refs(va):
                print("  %08X  %-6s %s" % (ins.address, ins.mnemonic, ins.op_str))


if __name__ == "__main__":
    main()
