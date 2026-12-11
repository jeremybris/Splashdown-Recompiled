#!/usr/bin/env python3
"""Dump the header, sections, library versions and kernel imports of an XBE.

usage: xbe_info.py <default.xbe> [--json out.json]
"""
import json
import struct
import sys

EP_RETAIL, EP_DEBUG = 0xA8FC57AB, 0x94859D4B
KT_RETAIL, KT_DEBUG = 0x5B6D40B6, 0xEFB1F152


def cstr(b, off, enc="latin-1"):
    end = b.index(b"\0", off)
    return b[off:end].decode(enc)


def parse(path):
    d = open(path, "rb").read()
    assert d[:4] == b"XBEH", "not an XBE"
    (base, hdr_size, img_size, img_hdr_size, timedate, cert_addr, nsec, sec_addr,
     init_flags, entry, tls_addr, stack_commit, heap_reserve, heap_commit, pe_base,
     pe_size, pe_csum, pe_time, dbg_path, dbg_file, dbg_ufile, kthunk, nonk_imp,
     nlibs, libs_addr, klib_addr, xapi_addr, logo_addr, logo_size) = struct.unpack_from("<29I", d, 0x104)

    def hoff(va):  # header VA -> file offset
        return va - base

    ep = entry ^ EP_RETAIL
    kt = kthunk ^ KT_RETAIL
    mode = "retail"
    if not (base <= ep < base + img_size):
        ep, kt, mode = entry ^ EP_DEBUG, kthunk ^ KT_DEBUG, "debug"

    c = hoff(cert_addr)
    cert_size, cert_time, title_id = struct.unpack_from("<III", d, c)
    title = d[c + 0xC:c + 0xC + 80].decode("utf-16-le").split("\0")[0]
    region, = struct.unpack_from("<I", d, c + 0xA0)

    sections = []
    for i in range(nsec):
        o = hoff(sec_addr) + i * 0x38
        flags, va, vsize, raw, rsize, name_addr = struct.unpack_from("<6I", d, o)
        sections.append(dict(name=cstr(d, hoff(name_addr)), va=va, vsize=vsize,
                             raw=raw, rsize=rsize, flags=flags))

    def va2off(va):
        for s in sections:
            if s["va"] <= va < s["va"] + s["rsize"]:
                return s["raw"] + va - s["va"]
        if base <= va < base + hdr_size:
            return va - base
        return None

    libs = []
    for i in range(nlibs):
        o = hoff(libs_addr) + i * 16
        name = d[o:o + 8].rstrip(b"\0").decode()
        maj, mnr, bld, fl = struct.unpack_from("<HHHH", d, o + 8)
        libs.append(dict(name=name, version=f"{maj}.{mnr}.{bld}", qfe=fl & 0x1FFF))

    imports = []
    o = va2off(kt)
    while True:
        v, = struct.unpack_from("<I", d, o)
        if v == 0:
            break
        imports.append(v & 0x7FFFFFFF)
        o += 4

    tls = None
    if tls_addr:
        o = va2off(tls_addr)
        tls = dict(zip(("data_start", "data_end", "index_addr", "callbacks", "zero_fill", "chars"),
                       struct.unpack_from("<6I", d, o)))

    return dict(mode=mode, base=base, image_size=img_size, header_size=hdr_size,
                entry=ep, kernel_thunk=kt, title=title, title_id=f"{title_id:08X}",
                region=region, timedate=timedate, init_flags=init_flags,
                stack_commit=stack_commit, heap_reserve=heap_reserve, heap_commit=heap_commit,
                debug_path=cstr(d, hoff(dbg_path)) if dbg_path else "",
                sections=sections, libs=libs, imports=imports, tls=tls)


def main():
    info = parse(sys.argv[1])
    if "--json" in sys.argv:
        json.dump(info, open(sys.argv[sys.argv.index("--json") + 1], "w"), indent=1)
    print(f"title      {info['title']!r}  id {info['title_id']}  region {info['region']:#x}  ({info['mode']})")
    print(f"base       {info['base']:#x}  image size {info['image_size']:#x}")
    print(f"entry      {info['entry']:#x}   kernel thunk table {info['kernel_thunk']:#x}")
    print(f"debug path {info['debug_path']}")
    print(f"tls        {info['tls']}")
    print("sections:")
    for s in info["sections"]:
        fl = s["flags"]
        tags = "".join(t for b, t in ((1, "W"), (2, "P"), (4, "X"), (8, "I"), (16, "H")) if fl & b)
        print(f"  {s['name']:<10} va {s['va']:#010x} vsize {s['vsize']:#9x} raw {s['raw']:#9x} rsize {s['rsize']:#9x} {tags}")
    print("libraries:")
    for l in info["libs"]:
        print(f"  {l['name']:<8} {l['version']} qfe {l['qfe']}")
    print(f"kernel imports ({len(info['imports'])}): {sorted(info['imports'])}")


if __name__ == "__main__":
    main()
