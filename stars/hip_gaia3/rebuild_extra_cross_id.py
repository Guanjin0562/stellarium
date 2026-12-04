# -*- coding: utf-8 -*-
"""Repack extra-cross-id.tsv into extra-cross-id.cat for Stellarium.

Usage (you can also just double-click the .bat):
    python rebuild_extra_cross_id.py                 # rebuild and back up the old cat
    python rebuild_extra_cross_id.py --dry-run       # validate only, write nothing
    python rebuild_extra_cross_id.py --no-backup     # do not back up the old cat
    python rebuild_extra_cross_id.py --sort          # stable-sort by (type, num) before packing
                                                     # so the resulting cat is byte-stable
                                                     # regardless of TSV row order

Format: 16 bytes per record, little-endian <QBBHI = StarId(8) + type(1) + comp(1) + pad(2) + num(4)
"""
import collections
import os
import struct
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
TSV = os.path.join(HERE, "extra-cross-id.tsv")
CAT = os.path.join(HERE, "extra-cross-id.cat")
TYPE_NAMES = {1: "Piazzi", 2: "GC", 3: "Boss", 4: "BD"}
MAX_U64 = (1 << 64) - 1
MAX_U32 = (1 << 32) - 1


def parse_args(argv):
    dry = "--dry-run" in argv
    backup = "--no-backup" not in argv
    do_sort = "--sort" in argv
    rest = [a for a in argv if not a.startswith("--")]
    tsv = rest[0] if len(rest) > 0 else TSV
    cat = rest[1] if len(rest) > 1 else CAT
    return dry, backup, do_sort, tsv, cat


def read_tsv(path):
    if not os.path.isfile(path):
        raise SystemExit("Text file not found: " + path)
    records = []
    errors = []
    with open(path, encoding="utf-8-sig") as f:
        for lineno, line in enumerate(f, 1):
            line = line.rstrip("\r\n")
            if not line.strip() or line.lstrip().startswith("#"):
                continue
            if line.startswith("StarId"):
                continue                      # header
            cols = line.split("\t")
            if len(cols) < 4:
                errors.append("line %d: fewer than 4 columns -> %r" % (lineno, line))
                continue
            try:
                sid = int(cols[0].strip())
                typ = int(cols[1].strip())
                comp = int(cols[2].strip())
                num = int(cols[3].strip())
            except ValueError as e:
                errors.append("line %d: not an integer (%s) -> %r" % (lineno, e, line))
                continue
            if not (0 <= sid <= MAX_U64):
                errors.append("line %d: StarId out of uint64 range -> %d" % (lineno, sid))
            if typ not in TYPE_NAMES:
                errors.append("line %d: type must be 1/2/3/4 -> %d" % (lineno, typ))
            if not (0 <= comp <= 255):
                errors.append("line %d: comp out of 0..255 -> %d" % (lineno, comp))
            if not (0 <= num <= MAX_U32):
                errors.append("line %d: num out of uint32 range -> %d" % (lineno, num))
            records.append((sid, typ, comp, num))
    if errors:
        for e in errors[:20]:
            print("ERROR:", e)
        if len(errors) > 20:
            print("... and %d more errors" % (len(errors) - 20))
        raise SystemExit("%d errors total; cat was not generated" % len(errors))
    return records


def main():
    dry, backup, do_sort, tsv, cat = parse_args(sys.argv[1:])
    records = read_tsv(tsv)
    if do_sort:
        # (type, num, StarId, comp): same order as reorder_extra_cross_id.py
        records.sort(key=lambda r: (r[1], r[3], r[0], r[2]))
        print("Sorted by (type, num, StarId, comp)")

    by_type = collections.Counter(r[1] for r in records)
    dup = [k for k, v in collections.Counter(records).items() if v > 1]
    keys = collections.Counter((r[0], r[1]) for r in records)
    dup_key = [k for k, v in keys.items() if v > 1]

    print("Read %d records:" % len(records),
          " ".join("%s=%d" % (TYPE_NAMES.get(t, "?"), by_type[t]) for t in sorted(by_type)))
    if dup:
        print("WARNING: %d fully duplicated records" % len(dup))
    if dup_key:
        print("NOTE: %d StarIds have multiple numbers of the same type (allowed)" % len(dup_key))

    buf = bytearray()
    for sid, typ, comp, num in records:
        buf += struct.pack("<QBBHI", sid, typ, comp, 0, num)

    print("Output %d bytes / %d records%s" % (len(buf), len(records), " (dry-run, nothing written)" if dry else ""))
    if dry:
        return

    if backup and os.path.exists(cat):
        stamp = time.strftime("%Y%m%d_%H%M%S")
        bak = cat + ".bak_" + stamp
        with open(cat, "rb") as src, open(bak, "wb") as dst:
            dst.write(src.read())
        print("Backed up previous file ->", bak)

    tmp = cat + ".tmp"
    with open(tmp, "wb") as f:
        f.write(buf)
    os.replace(tmp, cat)
    print("Wrote", cat)


if __name__ == "__main__":
    main()
