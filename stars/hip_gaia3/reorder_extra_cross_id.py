# -*- coding: utf-8 -*-
"""Reorder extra-cross-id.tsv as Piazzi -> GC -> Boss -> BD, then by catalog number ascending.

Why this order:
  * For manual checking, the four catalog numbers of one star sit together
    (the original table is sorted by StarId), but this is a different view
    from "ascending by catalog number"; both have their uses.
  * Stellarium ignores the order when loading (flat QHash). When one star has
    several numbers of the same type, "the first goes into the fixed field and
    the rest into extras" (StarMgr.cpp addNumber). Sorting makes this
    deterministic: the smallest number of the group lands in the fixed field.

Usage:
    python reorder_extra_cross_id.py --dry-run    statistics only, write nothing
    python reorder_extra_cross_id.py              back up and reorder
    python reorder_extra_cross_id.py --by-star    also export a by-star view
"""
import collections
import os
import shutil
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
TSV = os.path.join(HERE, 'extra-cross-id.tsv')
BY_STAR = os.path.join(HERE, 'extra-cross-id_by_star.tsv')
TYPE_ORDER = {1: 0, 2: 1, 3: 2, 4: 3}          # Piazzi, GC, Boss, BD
TYPE_NAMES = {1: 'Piazzi', 2: 'GC', 3: 'Boss', 4: 'BD'}


def load(path):
    """Return (comment block, header line, [(key, raw line, fields)])"""
    comments, header, rows = [], None, []
    with open(path, encoding='utf-8-sig') as f:
        for line in f:
            line = line.rstrip('\r\n')
            if not line.strip():
                continue
            if line.lstrip().startswith('#'):
                comments.append(line)
                continue
            if line.startswith('StarId'):
                header = line
                continue
            c = line.split('\t')
            if len(c) < 4:
                raise SystemExit('fewer than 4 columns: %r' % line)
            sid, typ, comp, num = (int(c[0]), int(c[1]), int(c[2]), int(c[3]))
            rows.append(((TYPE_ORDER[typ], num, sid, comp), line,
                         (sid, typ, comp, num)))
    return comments, header, rows


def main():
    dry = '--dry-run' in sys.argv
    by_star = '--by-star' in sys.argv

    comments, header, rows = load(TSV)
    lines_before = collections.Counter(r[1] for r in rows)
    before = collections.Counter(r[2][1] for r in rows)
    print('Read %d records (%s)' % (len(rows), ' '.join(
        '%s=%d' % (TYPE_NAMES[t], before[t]) for t in sorted(before))))

    rows.sort(key=lambda r: r[0])
    after = collections.Counter(r[2][1] for r in rows)
    if before != after:
        raise SystemExit('row content set changed; refusing to write')
    if collections.Counter(r[1] for r in rows) != lines_before:
        raise SystemExit('row-by-row content changed; refusing to write')

    # Monotonic check (num non-decreasing within a type)
    mono = True
    for t in sorted(TYPE_NAMES):
        nums = [r[2][3] for r in rows if r[2][1] == t]
        if any(nums[i] > nums[i + 1] for i in range(len(nums) - 1)):
            mono = False
            print('!! type %s is not monotonic' % TYPE_NAMES[t])
        print('  %-6s %6d rows  %d -> %d' % (TYPE_NAMES[t], len(nums), nums[0], nums[-1]))
    print('ascending within group:', mono)

    if dry:
        print('dry-run, nothing written')
        return

    stamp = time.strftime('%Y%m%d_%H%M%S')
    shutil.copy2(TSV, TSV + '.bak_sort_' + stamp)
    print('backup', os.path.basename(TSV + '.bak_sort_' + stamp))

    out = list(comments)
    if header:
        out.append(header)
    out += [r[1] for r in rows]
    with open(TSV, 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(out) + '\n')
    print('wrote', TSV)

    if by_star:
        s2 = sorted(rows, key=lambda r: (r[2][0], TYPE_ORDER[r[2][1]], r[2][3], r[2][2]))
        out2 = list(comments) + ([header] if header else []) + [r[1] for r in s2]
        with open(BY_STAR, 'w', encoding='utf-8', newline='\n') as f:
            f.write('\n'.join(out2) + '\n')
        print('wrote by-star view', BY_STAR)


if __name__ == '__main__':
    main()
