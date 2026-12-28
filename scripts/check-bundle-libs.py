#!/usr/bin/env python3
"""Check that every library and versioned symbol the rmweb bundle needs can be resolved.

  scripts/check-bundle-libs.py <bundle-dir> [--system DIR ...]

--system: copies of the tablet's library directories (/usr/lib, /lib). Works on any host: it parses
the ELF files itself, runs nothing from them, and needs only the Python standard library.

For every program and dlopen'ed module in the bundle it follows the glibc loader's rules: breadth-first
DT_NEEDED, LD_LIBRARY_PATH=<bundle>/lib first, then the system. It then looks up each undefined symbol
in the libraries loaded for that program, and each required symbol version in the library it names.
Exit status: 0 = all resolved, 1 = something is missing, 2 = usage or unreadable input.
"""
import argparse
import os
import struct
import sys
from functools import lru_cache

SHT_DYNAMIC, SHT_DYNSYM, SHT_VERDEF, SHT_VERNEED, SHT_VERSYM = 6, 11, 0x6FFFFFFD, 0x6FFFFFFE, 0x6FFFFFFF
DT_NEEDED, DT_SONAME = 1, 14
STB_WEAK = 2
EM_AARCH64 = 183


class Elf:
    def __init__(self, path):
        self.path = path
        with open(path, "rb") as f:
            d = f.read()
        if d[:6] != b"\x7fELF\x02\x01" or struct.unpack_from("<H", d, 18)[0] != EM_AARCH64:
            raise ValueError(f"{path}: not a little-endian aarch64 ELF file")
        shoff, = struct.unpack_from("<Q", d, 40)
        shentsize, shnum = struct.unpack_from("<HH", d, 58)
        # (type, offset, size, link, info)
        secs = []
        for i in range(shnum):
            _, typ, _, _, off, size, link, info = struct.unpack_from("<IIQQQQII", d, shoff + i * shentsize)
            secs.append((typ, off, size, link, info))
        by = {s[0]: s for s in secs}
        if SHT_DYNAMIC not in by or SHT_DYNSYM not in by:
            raise ValueError(f"{path}: no dynamic section headers")

        def string(sec, off):
            start = secs[sec[3]][1] + off
            return d[start:d.index(b"\0", start)].decode()

        self.needed, self.soname = [], None
        s = by[SHT_DYNAMIC]
        for o in range(s[1], s[1] + s[2], 16):
            tag, val = struct.unpack_from("<qQ", d, o)
            if tag == 0:
                break
            if tag == DT_NEEDED:
                self.needed.append(string(s, val))
            elif tag == DT_SONAME:
                self.soname = string(s, val)

        self.verdefs, need, defname = set(), {}, {}
        self.verneeds = []  # (library, version, weak)
        if SHT_VERDEF in by:
            s = by[SHT_VERDEF]
            o = s[1]
            for _ in range(s[4]):
                _, flags, ndx, _, _, aux, nxt = struct.unpack_from("<HHHHIII", d, o)
                name = string(s, struct.unpack_from("<I", d, o + aux)[0])
                defname[ndx] = name
                if not flags & 1:  # VER_FLG_BASE names the file, not a version
                    self.verdefs.add(name)
                o += nxt
        if SHT_VERNEED in by:
            s = by[SHT_VERNEED]
            o = s[1]
            for _ in range(s[4]):
                _, cnt, fil, aux, nxt = struct.unpack_from("<HHIII", d, o)
                a = o + aux
                for _ in range(cnt):
                    _, flags, other, name, anext = struct.unpack_from("<IHHII", d, a)
                    need[other] = string(s, name)
                    self.verneeds.append((string(s, fil), string(s, name), bool(flags & 2)))
                    a += anext
                o += nxt

        self.defs = {}    # name -> set of version names (None = unversioned/base)
        self.undefs = []  # (name, version or None)
        s, vs = by[SHT_DYNSYM], by.get(SHT_VERSYM)
        for i in range(1, s[2] // 24):
            name, info, _, shndx, _, _ = struct.unpack_from("<IBBHQQ", d, s[1] + i * 24)
            name = string(s, name)
            ver = struct.unpack_from("<H", d, vs[1] + i * 2)[0] if vs else 1
            if shndx == 0:
                if info >> 4 != STB_WEAK and name:
                    self.undefs.append((name, need.get(ver & 0x7FFF)))
            elif ver != 0:  # VER_NDX_LOCAL is not exported
                self.defs.setdefault(name, set()).add(defname.get(ver & 0x7FFF) if ver & 0x7FFF > 1 else None)

    def provides(self, name, ver):
        vers = self.defs.get(name)
        if not vers:
            return False
        # An unversioned reference takes any definition; an unversioned library satisfies any reference.
        return ver is None or not self.verdefs or ver in vers


load = lru_cache(maxsize=None)(Elf)


def is_elf(path):
    if not os.path.isfile(path):
        return False
    with open(path, "rb") as f:
        return f.read(4) == b"\x7fELF"


def closure(roots, dirs):
    """Load order of roots plus dependencies; returns ({soname: Elf}, [(missing library, needed by)])."""
    objs, missing, queue = {}, [], []
    for r in roots:
        e = load(r)
        objs[e.soname or os.path.basename(r)] = e
        queue.append(e)
    while queue:
        e = queue.pop(0)
        for lib in e.needed:
            if lib in objs:
                continue
            path = next((p for p in (os.path.join(x, lib) for x in dirs) if os.path.isfile(p)), None)
            if path is None:
                missing.append((lib, os.path.basename(e.path)))
                continue
            objs[lib] = load(os.path.realpath(path))
            queue.append(objs[lib])
    return objs, missing


def check(label, roots, dirs, bundle):
    objs, missing = closure(roots, dirs)
    gone = {m[0] for m in missing}
    bad_ver, bad_sym, nsym, nver = [], [], 0, 0
    order = list(objs.values())
    for e in order:
        who = os.path.basename(e.path)
        for lib, ver, weak in e.verneeds:
            nver += 1
            p = objs.get(lib)
            # glibc only warns when the library carries no version information at all.
            if lib not in gone and not weak and (p is None or (p.verdefs and ver not in p.verdefs)):
                bad_ver.append(f"{lib}: version {ver} (needed by {who})")
        for name, ver in e.undefs:
            nsym += 1
            if not any(o.provides(name, ver) for o in order):
                bad_sym.append(f"{name}{'@' + ver if ver else ''} (needed by {who})")
    ours = sum(e.path.startswith(bundle + os.sep) for e in order)
    print(f"{label}: {len(order)} files ({ours} bundled, {len(order) - ours} system), "
          f"{nsym} symbols, {nver} version requirements")
    for lib in sorted(gone):
        print(f"  MISSING LIBRARY {lib} (needed by {', '.join(sorted({w for x, w in missing if x == lib}))})")
    for b in bad_ver:
        print(f"  MISSING VERSION {b}")
    if gone:
        print(f"  {len(bad_sym)} symbols unresolved, not listed: libraries are missing")
    else:
        for b in bad_sym:
            print(f"  MISSING SYMBOL {b}")
    return not (gone or bad_ver or bad_sym)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("bundle")
    ap.add_argument("--system", action="append", default=[], metavar="DIR")
    a = ap.parse_args()
    b = os.path.realpath(a.bundle)
    app = os.path.join(b, "bin/rmweb-wpeqt")
    dirs = [os.path.join(b, "lib")] + [os.path.realpath(s) for s in a.system]
    if not os.path.isfile(app):
        ap.error(f"{app} not found")

    def elves(sub):
        d = os.path.join(b, sub)
        return [p for p in (os.path.join(d, n) for n in sorted(os.listdir(d))) if is_elf(p)] if os.path.isdir(d) else []

    ok = check("rmweb-wpeqt", [app], dirs, b)
    # Modules loaded at run time see the program's libraries too. Qt plugins are the system's own.
    plugins = [p for s in a.system for p in (os.path.join(s, "plugins/platforms/libepaper.so"),
                                             os.path.join(s, "plugins/scenegraph/libqsgepaper.so")) if is_elf(p)]
    for m in elves("lib/dri") + elves("lib/gio/modules") + elves("lib/wpe-webkit-2.0/injected-bundle") + plugins:
        ok &= check(f"rmweb-wpeqt + {os.path.basename(m)}", [app, m], dirs, b)
    for h in elves("libexec/wpe-webkit-2.0"):
        ok &= check(os.path.basename(h), [h], dirs, b)
    # Anything bundled but not reached above, so that no shipped file goes unchecked.
    for p in elves("lib"):
        if not os.path.islink(p):
            ok &= check(os.path.basename(p), [p], dirs, b)
    print("RESULT: everything resolves" if ok else "RESULT: unresolved items above")
    return 0 if ok else 1


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, struct.error) as e:
        print(f"error: {e}", file=sys.stderr)
        sys.exit(2)
