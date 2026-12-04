# -*- coding: utf-8 -*-
"""Export cross-id.cat into an editable cross-id.tsv (UTF-8).

Usage (you can also just double-click the .bat):
    python export_cross_id.py                       # cat -> tsv
    python export_cross_id.py --dry-run             # count records only, write nothing
    python export_cross_id.py catpath tsvpath       # explicit input/output paths

Format: 21 bytes per record, little-endian <QBiii = StarId(8) + comp(1) + SAO(4) + HD(4) + HR(4)
    StarId : <=120416 is a HIP number, otherwise a Gaia DR3 source_id
    comp   : 0 = primary; 1=A, 2=B ...
    SAO/HD/HR : 0 means empty; all are qint32
"""
import os
import struct
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
CAT = os.path.join(HERE, "cross-id.cat")
TSV = os.path.join(HERE, "cross-id.tsv")
FMT = struct.Struct("<QBiii")

HEADER = """# Editable text form of cross-id.cat (UTF-8)
# Columns: StarId  comp  SAO  HD  HR  note
#   StarId : HIP number when <=120416, otherwise a Gaia DR3 source_id
#   comp   : component number, 0 = primary; 1=A, 2=B ...
#   SAO/HD/HR : 0 means empty; stored as qint32 in the binary file
#   note   : free-form comment, ignored when rebuilding
# Lines starting with # are comments; blank lines are ignored. After editing, run
# rebuild_cross_id.bat (or python rebuild_cross_id.py).
# Each record is 21 bytes: <QBiii = StarId(8) + comp(1) + SAO(4) + HD(4) + HR(4), little-endian
#
# Note: by default records are exported in their original cat order. If you use
#       rebuild_cross_id.py --sort, records are reordered by (StarId, comp). The
#       B-component records at the top of the custom branch would then be moved
#       into the middle, changing which record is shown for a duplicated key
#       (only the last one is displayed). Do not use --sort casually.
"""


def parse_args(argv):
    dry = "--dry-run" in argv
    rest = [a for a in argv if not a.startswith("--")]
    cat = rest[0] if len(rest) > 0 else CAT
    tsv = rest[1] if len(rest) > 1 else TSV
    return dry, cat, tsv


def main():
    dry, cat, tsv = parse_args(sys.argv[1:])
    if not os.path.isfile(cat):
        raise SystemExit("Binary file not found: " + cat)
    data = open(cat, "rb").read()
    if len(data) % FMT.size:
        raise SystemExit("File size %d is not a multiple of %d; wrong format" % (len(data), FMT.size))
    records = [FMT.unpack_from(data, i) for i in range(0, len(data), FMT.size)]

    hip_cnt = sum(1 for r in records if r[0] <= 120416)
    print("Read %d records / %d bytes (HIP keys %d, Gaia keys %d)"
          % (len(records), len(data), hip_cnt, len(records) - hip_cnt))
    if dry:
        return

    lines = [HEADER, "StarId\tcomp\tSAO\tHD\tHR\tnote"]
    for sid, comp, sao, hd, hr in records:
        lines.append("%d\t%d\t%d\t%d\t%d\t" % (sid, comp, sao, hd, hr))
    body = "\n".join(lines) + "\n"

    if os.path.exists(tsv):
        stamp = time.strftime("%Y%m%d_%H%M%S")
        bak = tsv + ".bak_" + stamp
        with open(tsv, "rb") as src, open(bak, "wb") as dst:
            dst.write(src.read())
        print("Backed up previous file ->", bak)

    tmp = tsv + ".tmp"
    with open(tmp, "w", encoding="utf-8-sig", newline="\n") as f:
        f.write(body)
    os.replace(tmp, tsv)
    print("Wrote", tsv)


if __name__ == "__main__":
    main()
