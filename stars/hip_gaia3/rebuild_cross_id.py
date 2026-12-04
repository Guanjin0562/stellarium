# -*- coding: utf-8 -*-
"""Repack cross-id.tsv into cross-id.cat for Stellarium.

Usage (you can also just double-click the .bat):
    python rebuild_cross_id.py                 # rebuild and back up the old cat
    python rebuild_cross_id.py --dry-run       # validate only, write nothing
    python rebuild_cross_id.py --no-backup     # do not back up the old cat
    python rebuild_cross_id.py --sort          # stable-sort by (StarId, comp) before packing
                                               # warning: this shuffles the B-component records
                                               # at the top of the custom branch and changes
                                               # which one is displayed; use with care

Format: 21 bytes per record, little-endian <QBiii = StarId(8) + comp(1) + SAO(4) + HD(4) + HR(4)
"""
import collections
import os
import struct
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
TSV = os.path.join(HERE, "cross-id.tsv")
CAT = os.path.join(HERE, "cross-id.cat")
FMT = struct.Struct("<QBiii")
MAX_U64 = (1 << 64) - 1
MIN_I32 = -(1 << 31)
MAX_I32 = (1 << 31) - 1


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
            if len(cols) < 5:
                errors.append("line %d: fewer than 5 columns -> %r" % (lineno, line))
                continue
            try:
                sid = int(cols[0].strip())
                comp = int(cols[1].strip())
                sao = int(cols[2].strip())
                hd = int(cols[3].strip())
                hr = int(cols[4].strip())
            except ValueError as e:
                errors.append("line %d: not an integer (%s) -> %r" % (lineno, e, line))
                continue
            if not (0 <= sid <= MAX_U64):
                errors.append("line %d: StarId out of uint64 range -> %d" % (lineno, sid))
            if not (0 <= comp <= 255):
                errors.append("line %d: comp out of 0..255 -> %d" % (lineno, comp))
            for name, val in (("SAO", sao), ("HD", hd), ("HR", hr)):
                if not (MIN_I32 <= val <= MAX_I32):
                    errors.append("line %d: %s out of int32 range -> %d" % (lineno, name, val))
            records.append((sid, comp, sao, hd, hr))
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
        # Stable sort: records with the same key keep their relative TSV order
        # (B before A is preserved when that is how they appear in the file).
        records.sort(key=lambda r: (r[0], r[1]))
        print("Stable-sorted by (StarId, comp)")

    exact_dup = sum(1 for v in collections.Counter(records).values() if v > 1)
    keys = collections.Counter((r[0], r[1]) for r in records)
    dup_key = sum(1 for v in keys.values() if v > 1)

    print("Read %d records" % len(records),
          "(HIP keys %d, Gaia keys %d)"
          % (sum(1 for r in records if r[0] <= 120416),
             sum(1 for r in records if r[0] > 120416)))
    if exact_dup:
        print("NOTE: %d groups of exact duplicate records (kept as-is)" % exact_dup)
    if dup_key:
        print("NOTE: %d groups share the same (StarId, comp) key (multi-ID / B component, kept as-is)" % dup_key)

    buf = bytearray()
    for rec in records:
        buf += FMT.pack(*rec)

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
