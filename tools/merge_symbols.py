#!/usr/bin/env python3
"""Cross-check / fill config/game.toml [symbols] and [data] from XbSymbolDatabaseCLI output.

usage: merge_symbols.py config/game.toml analysis/xbsymdb.txt [--write]
Prints: agreements, conflicts, fills (config 0 -> db address), still-missing names, and db-only names.
"""
import re, sys
cfg_path, db_path = sys.argv[1], sys.argv[2]
db = {}
for line in open(db_path):
    m = re.match(r"(\w+?)__(\w+) = 0x([0-9a-fA-F]+)", line.strip())
    if m:
        db.setdefault(m.group(2), int(m.group(3), 16))
ALIAS = {"D3D_pDevice": "D3D_g_pDevice", "D3D_Device": "D3D_g_Device"}
lines = open(cfg_path).read().split("\n")
sec = None
agree = conflict = 0
fills, missing, used = [], [], set()
for i, l in enumerate(lines):
    m = re.match(r"\[(\w+)\]", l)
    if m:
        sec = m.group(1); continue
    if sec not in ("symbols", "data"):
        continue
    m = re.match(r"(\w+)(\s*)= (0x[0-9A-Fa-f]+|0)\b(.*)", l)
    if not m:
        continue
    name, cur = m.group(1), int(m.group(3), 16)
    cands = [name, ALIAS.get(name, name), name + "_4__LTCG_eax1", name + "_0"]
    hit = next((c for c in cands if c in db), None)
    if hit is None:
        if cur == 0: missing.append(name)
        continue
    used.add(hit)
    if cur == 0:
        fills.append((name, db[hit]))
        lines[i] = f"{name}{m.group(2)}= 0x{db[hit]:X}{m.group(4)}"
    elif cur == db[hit]:
        agree += 1
    else:
        conflict += 1
        print(f"CONFLICT {name}: config 0x{cur:X} db 0x{db[hit]:X}")
print(f"agree {agree} conflict {conflict} fills {len(fills)} missing {len(missing)}")
for n, a in fills: print(f"  fill {n} = 0x{a:X}")
print("missing:", " ".join(missing))
print("db-only:", " ".join(sorted(k for k in db if k not in used)))
if "--write" in sys.argv:
    open(cfg_path, "w").write("\n".join(lines))
