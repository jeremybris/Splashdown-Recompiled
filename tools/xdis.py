#!/usr/bin/env python3
"""Disassemble guest code: dis.py <xbe> <va>[:count|:ret] ...   (default: until first ret, max 400 insns)"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import capstone, xbe_info
path = sys.argv[1]
info = xbe_info.parse(path); raw = open(path, "rb").read()
def read(va, n):
    for s in info["sections"]:
        if s["va"] <= va < s["va"] + s["rsize"]:
            o = s["raw"] + va - s["va"]; return raw[o:o + n]
    return b""
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
for arg in sys.argv[2:]:
    va, _, lim = arg.partition(":")
    va = int(va, 16); maxn = int(lim) if lim.isdigit() else 400
    print(f"--- {va:#x}")
    n = 0
    for ins in md.disasm(read(va, maxn * 8), va):
        print(f"{ins.address:06x}  {ins.mnemonic} {ins.op_str}")
        n += 1
        if n >= maxn or (not lim.isdigit() and ins.mnemonic in ("ret", "int3") ): break
