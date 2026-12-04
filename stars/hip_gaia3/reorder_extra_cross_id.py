# -*- coding: utf-8 -*-
"""把 extra-cross-id.tsv 按「Piazzi → GC → Boss → BD，组内按号升序」重排。

为什么这样排：
  · 人工核查时同一颗星的四类编号挨在一起（旧表是按 StarId 排的），
    但这与"按目录号升序"是两种视图，各有用途；
  · Stellarium 加载不看顺序（QHash 平铺读入），同星同类多号时
    "第一个进固定字段、其余进 extras"（StarMgr.cpp addNumber），
    排序后这一步变成确定性的：同类多个号里最小的那个进固定字段。

用法：
    python reorder_extra_cross_id.py --dry-run   只看统计，不写
    python reorder_extra_cross_id.py             备份并重排
    python reorder_extra_cross_id.py --by-star   同时导出按星分组视图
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
    """返回 (注释块, 列头行, [(key, 原始行, 字段)])"""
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
                raise SystemExit('列数不足：%r' % line)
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
    print('读入 %d 条（%s）' % (len(rows), ' '.join(
        '%s=%d' % (TYPE_NAMES[t], before[t]) for t in sorted(before))))

    rows.sort(key=lambda r: r[0])
    after = collections.Counter(r[2][1] for r in rows)
    if before != after:
        raise SystemExit('行内容集合不一致，拒绝写出')
    if collections.Counter(r[1] for r in rows) != lines_before:
        raise SystemExit('逐行内容有增删，拒绝写出')

    # 单调性（同类型内 num 非降）
    mono = True
    for t in sorted(TYPE_NAMES):
        nums = [r[2][3] for r in rows if r[2][1] == t]
        if any(nums[i] > nums[i + 1] for i in range(len(nums) - 1)):
            mono = False
            print('!! 类型 %s 未单调' % TYPE_NAMES[t])
        print('  %-6s %6d 条  %d → %d' % (TYPE_NAMES[t], len(nums), nums[0], nums[-1]))
    print('组内按号升序:', mono)

    if dry:
        print('dry-run，未写盘')
        return

    stamp = time.strftime('%Y%m%d_%H%M%S')
    shutil.copy2(TSV, TSV + '.bak_sort_' + stamp)
    print('备份', os.path.basename(TSV + '.bak_sort_' + stamp))

    out = list(comments)
    if header:
        out.append(header)
    out += [r[1] for r in rows]
    with open(TSV, 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(out) + '\n')
    print('已写出', TSV)

    if by_star:
        s2 = sorted(rows, key=lambda r: (r[2][0], TYPE_ORDER[r[2][1]], r[2][3], r[2][2]))
        out2 = list(comments) + ([header] if header else []) + [r[1] for r in s2]
        with open(BY_STAR, 'w', encoding='utf-8', newline='\n') as f:
            f.write('\n'.join(out2) + '\n')
        print('已写出按星视图', BY_STAR)


if __name__ == '__main__':
    main()
