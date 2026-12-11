#!/usr/bin/env python3
"""Which functions of a library section does the rest of the image call directly?
usage: lib_xrefs.py <xbe> <config.toml> <xbsymdb.txt> <SECTION>
Each target is labelled: HLE (named in the config, non-zero), db (XbSymbolDatabase name only), or ? (unnamed)."""
import sys, os, re, struct, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import capstone, xbe_info
xbe, cfg, dbp, secname = sys.argv[1:5]
info = xbe_info.parse(xbe); raw = open(xbe, "rb").read()
secs = info["sections"]
lib = [s for s in secs if s["name"] == secname]
def in_lib(va): return any(s["va"] <= va < s["va"] + s["vsize"] for s in lib)
names = {}
for l in open(dbp):
    m = re.match(r"\w+?__(\w+) = 0x([0-9a-fA-F]+)", l.strip())
    if m: names.setdefault(int(m.group(2), 16), ("db", m.group(1)))
for l in open(cfg):
    m = re.match(r"(\w+)\s*= (0x[0-9A-Fa-f]+)\b", l)
    if m and int(m.group(2), 16): names[int(m.group(2), 16)] = ("HLE", m.group(1))
calls = collections.Counter()
code_secs = [s for s in secs if s["flags"] & 4 and s["name"] not in (".rdata", ".data", "DOLBY", "BINKDATA") and not s["name"].startswith("$$")]
for s in code_secs:
    if s["name"] == secname: continue
    blob = raw[s["raw"]:s["raw"] + s["rsize"]]
    for m in re.finditer(rb"[\xe8\xe9]", blob):       # call/jmp rel32 candidates
        o = m.start()
        if o + 5 > len(blob): continue
        t = (s["va"] + o + 5 + struct.unpack_from("<i", blob, o + 1)[0]) & 0xFFFFFFFF
        if in_lib(t): calls[t] += 1
# keep only targets that are function starts per the recompiler's mapping, if available
gen = os.path.join(os.path.dirname(cfg), "..", "generated", "game", "x86_func_mapping.cpp")
starts = set(int(x, 16) for x in re.findall(r"sub_([0-9A-F]{8})", open(gen).read())) if os.path.exists(gen) else None
rows = []
for t, n in calls.items():
    if starts is not None and t not in starts: continue
    kind, name = names.get(t, ("?", ""))
    rows.append((kind, t, n, name))
for kind in ("HLE", "db", "?"):
    sel = sorted(r for r in rows if r[0] == kind)
    print(f"== {kind}: {len(sel)}")
    print("  " + "  ".join(f"{t:X}:{name or ''}({n})" for _, t, n, name in sel))
