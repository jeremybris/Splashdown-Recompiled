#!/usr/bin/env python3
"""Extract (or list) the XDVDFS game partition of an original Xbox disc image.

usage: xiso_extract.py <image.iso> [--list] [-o OUTDIR]

Handles both "redump" images (game partition at 0x18300000) and
already-trimmed XISO images (partition at 0).
"""
import argparse
import os
import struct
import sys

SECTOR = 0x800
MAGIC = b"MICROSOFT*XBOX*MEDIA"
BASES = (0x18300000, 0x0, 0x0FD90000, 0x02080000)


def find_base(f):
    for base in BASES:
        f.seek(base + 0x10000)
        if f.read(20) == MAGIC:
            return base
    raise SystemExit("no XDVDFS volume descriptor found")


def walk_dir(f, base, sector, size, prefix, out):
    """Iterative walk of one directory's on-disc binary tree."""
    if size == 0:
        return
    f.seek(base + sector * SECTOR)
    table = f.read(size)
    stack = [0]
    seen = set()
    while stack:
        off = stack.pop()
        if off in seen or off + 14 > len(table):
            continue
        seen.add(off)
        left, right, start, fsize, attr, nlen = struct.unpack_from("<HHIIBB", table, off)
        if left == 0xFFFF and right == 0xFFFF:
            continue
        name = table[off + 14:off + 14 + nlen].decode("latin-1")
        if os.sep in name or "/" in name or name in ("", ".", ".."):
            raise SystemExit(f"suspicious entry name {name!r}")
        path = prefix + name
        is_dir = bool(attr & 0x10)
        out.append((path, is_dir, start, fsize))
        if is_dir:
            walk_dir(f, base, start, fsize, path + "/", out)
        if left and left != 0xFFFF:
            stack.append(left * 4)
        if right and right != 0xFFFF:
            stack.append(right * 4)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("iso")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("-o", "--out", default="game")
    a = ap.parse_args()

    with open(a.iso, "rb") as f:
        base = find_base(f)
        f.seek(base + 0x10000 + 20)
        root_sector, root_size = struct.unpack("<II", f.read(8))
        entries = []
        walk_dir(f, base, root_sector, root_size, "", entries)
        entries.sort()
        total = sum(e[3] for e in entries if not e[1])
        if a.list:
            for path, is_dir, start, size in entries:
                print(f"{'<DIR>' if is_dir else size:>12}  {path}")
            print(f"{len(entries)} entries, {total / 1e6:.1f} MB", file=sys.stderr)
            return
        out_root = os.path.abspath(a.out)
        for path, is_dir, start, size in entries:
            dst = os.path.join(out_root, *path.split("/"))
            if is_dir:
                os.makedirs(dst, exist_ok=True)
                continue
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            f.seek(base + start * SECTOR)
            with open(dst, "wb") as o:
                left = size
                while left:
                    chunk = f.read(min(left, 1 << 22))
                    if not chunk:
                        raise SystemExit(f"short read in {path}")
                    o.write(chunk)
                    left -= len(chunk)
        print(f"extracted {len(entries)} entries, {total / 1e6:.1f} MB -> {out_root}")


if __name__ == "__main__":
    main()
