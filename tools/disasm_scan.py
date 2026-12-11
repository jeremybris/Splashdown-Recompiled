#!/usr/bin/env python3
"""Recursive-descent scan of an XBE's code: sizes up the recompilation job.

Seeds: entry point, call targets, and any 4-byte value in data sections that
points at a plausible function prologue. Reports function count, instruction
mix (x87 / MMX / SSE / privileged), jump tables, and bytes of code covered.

usage: disasm_scan.py <default.xbe> [--out analysis/scan.json]
"""
import collections
import json
import struct
import sys

import capstone
from capstone import x86 as X

sys.path.insert(0, __file__.rsplit("\\", 1)[0].rsplit("/", 1)[0])
import xbe_info  # noqa: E402


def main():
    path = sys.argv[1]
    info = xbe_info.parse(path)
    raw = open(path, "rb").read()
    secs = info["sections"]
    exec_secs = [s for s in secs if s["flags"] & 4 and not s["name"].startswith("$$")
                 and s["name"] not in (".rdata", ".data", "DOLBY", "BINKDATA")]
    # NB: XDK marks nearly everything executable; treat .rdata/.data/DOLBY/BINKDATA as data.

    def sec_of(va):
        for s in secs:
            if s["va"] <= va < s["va"] + s["vsize"]:
                return s
        return None

    def read(va, n):
        s = sec_of(va)
        if not s:
            return None
        o = va - s["va"]
        if o + n > s["rsize"]:
            return None
        return raw[s["raw"] + o:s["raw"] + o + n]

    def is_code(va):
        s = sec_of(va)
        return bool(s) and s in exec_secs and va - s["va"] < s["rsize"]

    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
    md.detail = True

    visited = {}          # insn va -> size
    funcs = set([info["entry"]])
    work = [info["entry"]]
    mix = collections.Counter()
    mnem = collections.Counter()
    jump_tables = {}
    indirect_calls = 0
    unresolved_ijmp = []

    # seed: code pointers found in data sections and in code immediates are added lazily
    def seed_data_pointers():
        n = 0
        for s in secs:
            if s["name"].startswith("$$"):
                continue
            blob = raw[s["raw"]:s["raw"] + s["rsize"]]
            is_exec = s in exec_secs
            if is_exec:
                continue
            for o in range(0, len(blob) - 3, 4):
                v, = struct.unpack_from("<I", blob, o)
                if is_code(v) and v not in funcs:
                    b = read(v, 3)
                    # common MSVC prologues
                    if b and (b[0] in (0x55, 0x53, 0x56, 0x57, 0x83, 0x81, 0x8B, 0xA1, 0x6A, 0x68,
                                       0xB8, 0x33, 0xE9, 0xFF, 0xD9, 0x51, 0x52, 0x64, 0xC3, 0xC2, 0x8A, 0x0F, 0xF3, 0xDD, 0xD8, 0x66, 0x85, 0x3B, 0x80, 0xE8, 0x50, 0xC7, 0x89, 0x8D)):
                        funcs.add(v)
                        work.append(v)
                        n += 1
        return n

    data_seeds = seed_data_pointers()

    def scan_table(va):
        tgts = []
        while True:
            b = read(va + 4 * len(tgts), 4)
            if not b:
                break
            t, = struct.unpack("<I", b)
            if not is_code(t):
                break
            tgts.append(t)
            if len(tgts) > 1024:
                break
        return tgts

    while work:
        pc = work.pop()
        while True:
            if pc in visited or not is_code(pc):
                break
            code = read(pc, 16) or read(pc, 8) or read(pc, 1)
            if not code:
                break
            ins = next(md.disasm(code, pc, 1), None)
            if ins is None:
                mix["undecodable"] += 1
                break
            visited[pc] = ins.size
            mnem[ins.mnemonic] += 1
            groups = set(ins.groups)
            if X.X86_GRP_FPU in groups:
                mix["x87"] += 1
            if X.X86_GRP_MMX in groups:
                mix["mmx"] += 1
            if X.X86_GRP_SSE1 in groups:
                mix["sse1"] += 1
            if X.X86_GRP_SSE2 in groups:
                mix["sse2"] += 1
            if X.X86_GRP_3DNOW in groups:
                mix["3dnow"] += 1
            if ins.id in (X.X86_INS_IN, X.X86_INS_OUT, X.X86_INS_CLI, X.X86_INS_STI, X.X86_INS_RDMSR,
                          X.X86_INS_WRMSR, X.X86_INS_RDTSC, X.X86_INS_CPUID, X.X86_INS_INT, X.X86_INS_INT3,
                          X.X86_INS_HLT, X.X86_INS_INSB, X.X86_INS_OUTSB, X.X86_INS_RDPMC):
                mix["priv:" + ins.mnemonic] += 1
            for op in ins.operands:
                if op.type == X.X86_OP_MEM and op.mem.segment == X.X86_REG_FS:
                    mix["fs-seg"] += 1
                    break
            nxt = pc + ins.size
            if ins.id == X.X86_INS_CALL:
                op = ins.operands[0]
                if op.type == X.X86_OP_IMM:
                    t = op.imm & 0xFFFFFFFF
                    if is_code(t) and t not in funcs:
                        funcs.add(t)
                        work.append(t)
                else:
                    indirect_calls += 1
                pc = nxt
                continue
            if ins.id == X.X86_INS_JMP:
                op = ins.operands[0]
                if op.type == X.X86_OP_IMM:
                    work.append(op.imm & 0xFFFFFFFF)
                elif op.type == X.X86_OP_MEM and op.mem.base == 0 and op.mem.index != 0 and op.mem.scale == 4:
                    tgts = scan_table(op.mem.disp & 0xFFFFFFFF)
                    jump_tables[pc] = (op.mem.disp & 0xFFFFFFFF, len(tgts))
                    work.extend(tgts)
                elif op.type == X.X86_OP_MEM and op.mem.base == 0 and op.mem.index == 0:
                    mix["jmp [abs] (import/thunk)"] += 1
                else:
                    unresolved_ijmp.append(pc)
                break
            if X.X86_GRP_JUMP in groups:  # jcc / loop / jecxz
                op = ins.operands[0]
                if op.type == X.X86_OP_IMM:
                    work.append(op.imm & 0xFFFFFFFF)
                pc = nxt
                continue
            if ins.id in (X.X86_INS_RET, X.X86_INS_RETF, X.X86_INS_IRETD, X.X86_INS_INT3, X.X86_INS_HLT):
                break
            # code pointers taken as immediates (callbacks, vtables built in code)
            for op in ins.operands:
                if op.type == X.X86_OP_IMM:
                    t = op.imm & 0xFFFFFFFF
                    if is_code(t) and t not in funcs and ins.id in (X.X86_INS_PUSH, X.X86_INS_MOV):
                        funcs.add(t)
                        work.append(t)
            pc = nxt

    covered = sum(visited.values())
    total = sum(s["rsize"] for s in exec_secs)
    per_sec = collections.Counter()
    fn_per_sec = collections.Counter()
    for va, sz in visited.items():
        per_sec[sec_of(va)["name"]] += sz
    for f in funcs:
        s = sec_of(f)
        if s:
            fn_per_sec[s["name"]] += 1

    print(f"functions discovered : {len(funcs)}  (data-pointer seeds {data_seeds})")
    print(f"instructions         : {len(visited)}")
    print(f"code bytes covered   : {covered:#x} of {total:#x} ({100 * covered / total:.1f}%)")
    print(f"jump tables          : {len(jump_tables)}   unresolved indirect jmps: {len(unresolved_ijmp)}")
    print(f"indirect calls       : {indirect_calls}")
    print("instruction classes  :", dict(mix))
    print("per-section coverage :")
    seen = set()
    for s in exec_secs:
        if s["name"] in seen:
            continue
        seen.add(s["name"])
        tot = sum(x["rsize"] for x in exec_secs if x["name"] == s["name"])
        print(f"  {s['name']:<9} {per_sec[s['name']]:#9x}/{tot:#9x}  funcs {fn_per_sec[s['name']]}")
    print("top mnemonics        :", mnem.most_common(40))
    print("rare mnemonics       :", sorted(m for m, c in mnem.items() if c <= 3))
    if "--out" in sys.argv:
        json.dump(dict(funcs=sorted(funcs), jump_tables={hex(k): v for k, v in jump_tables.items()},
                       unresolved_ijmp=unresolved_ijmp, mnemonics=dict(mnem)),
                  open(sys.argv[sys.argv.index("--out") + 1], "w"))


if __name__ == "__main__":
    main()
