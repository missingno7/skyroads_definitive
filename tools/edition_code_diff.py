"""Compares the program code of SkyRoads executables, function by function.

Every executable is loaded as DOS would load it (at one fixed segment, with its
relocations applied). DIET-packed ones (the 1993 release and the Cosmonaut 2
beta) are unpacked by running their own decompression stub in an 8086
emulator (unicorn) until it jumps to the unpacked program. The code segment
(up to DGROUP, read from the C startup's `mov di,DGROUP`) is disassembled
(capstone), each instruction is reduced to a token in which addresses that
move between builds (branch targets, segment values, data offsets) are
replaced by placeholders, and the token streams are aligned against a
reference build whose link map names the functions.

Usage:
  python -I tools/edition_code_diff.py --map MAP --ref REF.EXE [--name N=EXE ...]
      [--unpack-out DIR] [--json OUT] [--context N]

The reference is the build the map belongs to (the dev tree's sky2.map is
the English Xmas SKYXMAS.EXE, entry 0000:60B9). Output: per executable, the
functions whose code differs and the differing instructions.
"""
import argparse
import difflib
import json
import os
import re
import struct
import sys

import capstone
import unicorn
from unicorn import x86_const as X

BASE_SEG = 0x1000          # load segment of the program image
PSP_SEG = BASE_SEG - 0x10
# The Borland C startup begins with `mov di,DGROUP` (`mov dx,` in others).
STARTUP = (b"\xBF", b"\xBA")


def mz_header(data):
    if data[:2] not in (b"MZ", b"ZM"):
        raise ValueError("not an MZ executable")
    (last, pages, nrel, hdr_paras, minalloc, maxalloc, ss, sp, _csum, ip, cs,
     reloc_off, _ovl) = struct.unpack_from("<13H", data, 2)
    size = pages * 512 - (512 - last if last else 0)
    relocs = [struct.unpack_from("<HH", data, reloc_off + 4 * i) for i in range(nrel)]
    return dict(size=size, hdr=hdr_paras * 16, ss=ss, sp=sp, ip=ip, cs=cs,
                relocs=relocs, minalloc=minalloc)


def load_image(data):
    """The load module relocated at BASE_SEG, as DOS loads it."""
    h = mz_header(data)
    image = bytearray(data[h["hdr"]:h["size"]])
    for off, seg in h["relocs"]:
        lin = seg * 16 + off
        w = struct.unpack_from("<H", image, lin)[0]
        struct.pack_into("<H", image, lin, (w + BASE_SEG) & 0xFFFF)
    return h, image


def is_diet(data):
    return b"dlz" in data[0x50:0x60]


def unpack_by_emulation(data):
    """Runs the packer's stub until it hands over to the unpacked program.

    Returns (image, cs, ip) with the image as loaded at BASE_SEG. The hand-over
    is the first far jump to a lower segment onto the C startup's
    `mov di,DGROUP`.
    """
    h, image = load_image(data)
    mem_size = 0xA0000
    mu = unicorn.Uc(unicorn.UC_ARCH_X86, unicorn.UC_MODE_16)
    mu.mem_map(0, mem_size)
    mu.mem_write(BASE_SEG * 16, bytes(image))
    # PSP: int 20h at 0, memory top at 2.
    psp = bytearray(256)
    psp[0:2] = b"\xCD\x20"
    struct.pack_into("<H", psp, 2, mem_size // 16)
    mu.mem_write(PSP_SEG * 16, bytes(psp))
    mu.reg_write(X.UC_X86_REG_CS, BASE_SEG + h["cs"])
    mu.reg_write(X.UC_X86_REG_IP, h["ip"])
    mu.reg_write(X.UC_X86_REG_SS, BASE_SEG + h["ss"])
    mu.reg_write(X.UC_X86_REG_SP, h["sp"])
    mu.reg_write(X.UC_X86_REG_DS, PSP_SEG)
    mu.reg_write(X.UC_X86_REG_ES, PSP_SEG)

    state = {"cs": None, "done": None, "count": 0}

    def on_code(uc, address, size, _):
        state["count"] += 1
        if state["count"] > 50_000_000:
            uc.emu_stop()
            return
        cs = uc.reg_read(X.UC_X86_REG_CS)
        # The stub runs above the image it unpacks, so the hand-over is a
        # far jump down to the C startup's `mov di,DGROUP`.
        down = state["cs"] is not None and cs < state["cs"]
        state["cs"] = cs
        if down and bytes(uc.mem_read(address, 1)) in STARTUP:
            state["done"] = (cs, uc.reg_read(X.UC_X86_REG_IP))
            uc.emu_stop()

    def on_interrupt(uc, intno, _):
        ah = (uc.reg_read(X.UC_X86_REG_AX) >> 8) & 0xFF
        if intno == 0x21 and ah == 0x30:      # DOS version 5.0
            uc.reg_write(X.UC_X86_REG_AX, 0x0005)
        elif intno == 0x21 and ah == 0x4A:    # resize memory block: always fits
            flags = uc.reg_read(X.UC_X86_REG_FLAGS)
            uc.reg_write(X.UC_X86_REG_FLAGS, flags & ~1)
        elif intno == 0x21 and ah in (0x09, 0x02):
            pass
        else:
            raise RuntimeError(f"unhandled int {intno:02X}h ah={ah:02X}")

    mu.hook_add(unicorn.UC_HOOK_CODE, on_code)
    mu.hook_add(unicorn.UC_HOOK_INTR, on_interrupt)
    start = (BASE_SEG + h["cs"]) * 16 + h["ip"]
    try:
        mu.emu_start(start, 0xFFFFFFFF)
    except unicorn.UcError as e:
        if state["done"] is None:
            raise RuntimeError(f"emulation failed: {e}")
    if state["done"] is None:
        raise RuntimeError("the stub never handed over")
    cs, ip = state["done"]
    out = bytes(mu.mem_read(BASE_SEG * 16, mem_size - BASE_SEG * 16))
    return out, cs - BASE_SEG, ip


def program(path):
    data = open(path, "rb").read()
    if is_diet(data):
        image, cs, ip = unpack_by_emulation(data)
        packed = True
    else:
        h, image = load_image(data)
        image = bytes(image)
        cs, ip = h["cs"], h["ip"]
        packed = False
    entry = cs * 16 + ip
    if image[entry:entry + 1] not in STARTUP:
        raise ValueError(f"{path}: entry does not start with mov di,DGROUP")
    dgroup = struct.unpack_from("<H", image, entry + 1)[0] - BASE_SEG
    return dict(path=path, packed=packed, cs=cs, ip=ip, dgroup=dgroup,
                code=image[: dgroup * 16], image=image)


HEX = re.compile(r"0x[0-9a-f]+")


def normalise(insn, code_len):
    """A token for an instruction with build-dependent addresses hidden."""
    m, ops = insn.mnemonic, insn.op_str
    if m in ("call", "jmp") or m.startswith("j") or m.startswith("loop"):
        if m in ("lcall", "ljmp") or ":" in ops:
            return f"{m} FAR"
        if ops.startswith("0x"):
            return f"{m} T"
    if m in ("lcall", "ljmp"):
        return f"{m} FAR"

    def mem(match):
        v = int(match.group(0), 16)
        return "M" if v >= 0x100 else match.group(0)
    # Memory displacements that are data addresses.
    ops = re.sub(r"\[[^\]]*\]", lambda b: HEX.sub(mem, b.group(0)), ops)
    return f"{m} {ops}"


def disassemble(code):
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_16)
    md.skipdata = True
    out = []
    for insn in md.disasm(code, 0):
        out.append((insn.address, insn.size, normalise(insn, len(code)),
                    f"{insn.mnemonic} {insn.op_str}".strip()))
    return out


def read_map(path):
    funcs = []
    for line in open(path, encoding="latin-1"):
        m = re.match(r"\s*0000:([0-9A-F]{4})\s+(\S+)", line)
        if m:
            funcs.append((int(m.group(1), 16), m.group(2)))
    funcs = sorted(set(funcs))
    return funcs


def func_at(funcs, addr):
    name, base = "?", 0
    for a, n in funcs:
        if a <= addr:
            name, base = n, a
        else:
            break
    return name, addr - base


NUM = re.compile(r"\b(?:0x[0-9a-f]+|\d+)\b")


def skeleton(text):
    return NUM.sub("N", text)


def numbers(text):
    return [int(n, 0) for n in NUM.findall(text)]


def address_map(pairs):
    """The data-address shift between two builds, learned from aligned
    instructions that differ only in numbers.

    Strings and tables of different lengths move the data that follows
    them, so a data address moves by the same amount as its neighbours. A
    pair (a -> b) counts as a moved address when b is what a maps to
    everywhere and another address near a (within 0x100 for numbers below
    0x100, else 0x800) moved by the same amount. A changed constant (a
    speed, a ground height, a line number) has no such neighbours and stays
    a difference.
    """
    counts = {}
    for a, b in pairs:
        counts.setdefault(a, {}).setdefault(b, 0)
        counts[a][b] += 1
    dominant = {a: max(bs, key=bs.get) for a, bs in counts.items()}
    deltas = sorted((a, b - a) for a, b in dominant.items() if a != b)
    moved = set()
    for a, d in deltas:
        # Small numbers are as likely constants as addresses: they need a
        # close neighbour; larger ones (tables, buffers) one within 0x800.
        reach = 0x800 if a >= 0x100 else 0x100
        if any(a2 != a and d2 == d and abs(a2 - a) <= reach for a2, d2 in deltas):
            moved.add(a)
    return {a: dominant[a] for a in moved}


def compare(ref, other, funcs, context):
    a = [t[2] for t in ref["insns"]]
    b = [t[2] for t in other["insns"]]
    sm = difflib.SequenceMatcher(None, a, b, autojunk=False)
    ops = [op for op in sm.get_opcodes() if op[0] != "equal"]

    # Learn the address shift from same-shape instruction pairs.
    pairs = []
    for tag, i1, i2, j1, j2 in ops:
        if i2 - i1 == j2 - j1:
            for x, y in zip(ref["insns"][i1:i2], other["insns"][j1:j2]):
                if skeleton(x[3]) == skeleton(y[3]):
                    pairs += [(p, q) for p, q in zip(numbers(x[3]), numbers(y[3])) if p != q]
    moved = address_map(pairs)

    def address_only(x, y):
        if skeleton(x[3]) != skeleton(y[3]):
            return False
        return all(p == q or moved.get(p) == q for p, q in zip(numbers(x[3]), numbers(y[3])))

    by_func = {}
    for tag, i1, i2, j1, j2 in ops:
        rx, oy = ref["insns"][i1:i2], other["insns"][j1:j2]
        if len(rx) == len(oy) and all(address_only(x, y) for x, y in zip(rx, oy)):
            continue
        anchor = ref["insns"][min(i1, len(a) - 1)][0]
        name, _ = func_at(funcs, anchor)
        hunk = {
            "ref_at": f"{anchor:04X}",
            "other_at": f"{other['insns'][min(j1, len(b) - 1)][0]:04X}",
            "ref": [f"{t[0]:04X} {t[3]}" for t in rx],
            "other": [f"{t[0]:04X} {t[3]}" for t in oy],
        }
        by_func.setdefault(name, []).append(hunk)
    return sm.ratio(), by_func


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--map", required=True)
    ap.add_argument("--ref", required=True)
    ap.add_argument("--name", action="append", default=[], help="NAME=PATH")
    ap.add_argument("--unpack-out")
    ap.add_argument("--json")
    ap.add_argument("--context", type=int, default=0)
    ap.add_argument("--only", help="print hunks only for these functions (comma list)")
    args = ap.parse_args()

    funcs = read_map(args.map)
    ref = program(args.ref)
    ref["insns"] = disassemble(ref["code"])
    print(f"ref {args.ref}: code {len(ref['code'])} B, {len(ref['insns'])} insns, entry {ref['cs']:04X}:{ref['ip']:04X}")
    report = {}
    only = set(args.only.split(",")) if args.only else None
    for item in args.name:
        name, path = item.split("=", 1)
        p = program(path)
        if args.unpack_out and p["packed"]:
            os.makedirs(args.unpack_out, exist_ok=True)
            open(os.path.join(args.unpack_out, name + ".bin"), "wb").write(p["code"])
        p["insns"] = disassemble(p["code"])
        ratio, by_func = compare(ref, p, funcs, args.context)
        print(f"\n=== {name}: {path}{' (unpacked)' if p['packed'] else ''}; code {len(p['code'])} B, "
              f"entry {p['cs']:04X}:{p['ip']:04X}, similarity {ratio:.4f}, {len(by_func)} functions differ")
        for fn, hunks in by_func.items():
            n = sum(max(len(h["ref"]), len(h["other"])) for h in hunks)
            print(f"  {fn:28s} {len(hunks):3d} hunks {n:5d} insns")
            if only is not None and fn in only:
                for h in hunks:
                    print(f"    @ref {h['ref_at']} / {h['other_at']}")
                    for l in h["ref"]:
                        print(f"      - {l}")
                    for l in h["other"]:
                        print(f"      + {l}")
        report[name] = {"path": path, "similarity": ratio, "functions": by_func}
    if args.json:
        json.dump(report, open(args.json, "w"), indent=1)


if __name__ == "__main__":
    main()
