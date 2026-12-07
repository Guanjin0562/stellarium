#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""
sort_catalog.py —— Stellarium 星表 JSON 按编号字段重排工具

功能：
  指定一个星表 JSON 文件，以及其中一个或几个坐标表（按表 id 或序号指定），
  按指定的编号字段（no / no1 / no2）重新排序数据行。

保证格式不变：
  - 只改变指定数据段内数据行的先后次序，不改动任何一行的内容、字段顺序、缩进
  - 行尾逗号自动处理：最后一条无逗号，其余带逗号
  - 保持 CRLF 换行、文件末尾无换行等原始字节特征
  - 未指定的表逐字节原样保留

用法示例：
  # 查看文件里有哪些表
  python sort_catalog.py 星表.json --list

  # 把「《仪象考成》黄道星表」按 no2（黄道序）重排，原地写回（自动备份）
  python sort_catalog.py 星表.json no2 --ids "《仪象考成》黄道星表"

  # 同时重排多张表，按 no（星官序）
  python sort_catalog.py 星表.json no --ids "表A" "表B"

  # 按表序号（从 1 开始，含无 id 的表）指定
  python sort_catalog.py 星表.json no1 --tables 1 3

  # 重排所有含 data 的表
  python sort_catalog.py 星表.json no2 --all

  # 只预览不写文件
  python sort_catalog.py 星表.json no2 --ids "《仪象考成》黄道星表" --dry-run

  # 输出到新文件，不覆盖原件
  python sort_catalog.py 星表.json no2 --ids "《仪象考成》黄道星表" -o 新文件.json
"""

import argparse
import os
import re
import shutil
import sys
from datetime import datetime

# 缩进风格自动识别：Tab 或空格均可（黄道表用 Tab，赤道表用 2 空格）
TABLE_START_RE = re.compile(rb'^(\s*)\{$')
DATA_RE = re.compile(rb'^\s*"data":\s*\[\s*$')
ID_RE = re.compile(rb'^\s*"id":\s*"([^"]*)"\s*,?\s*$')
ROW_RE = re.compile(rb'^(\s*)\{')
INDENT_RE = re.compile(rb'^(\s*)')


def die(msg):
    print('错误：' + msg, file=sys.stderr)
    sys.exit(1)


def parse_tables(lines):
    """扫描顶层数组，返回每个含 data 段的表的信息（行号从 0 开始）。

    自动识别缩进风格：以首个表起始行 `  {` 或 `\t{` 的缩进为基准，
    用同缩进的 `}` / `},` 作为表结束，兼容 Tab 与空格混排的文件。
    """
    tables = []
    base = None
    for l in lines:
        m = TABLE_START_RE.match(l)
        if m:
            base = m.group(1)
            break
    if base is None:
        die('未找到任何表（形如 "  {" 或 "\\t{" 的起始行）')
    end_plain, end_comma = base + b'}', base + b'},'

    i, n = 0, len(lines)
    while i < n:
        m = TABLE_START_RE.match(lines[i])
        if m and m.group(1) == base:
            j = i + 1
            tid = None
            dstart = None
            while j < n and lines[j] not in (end_plain, end_comma):
                if tid is None:
                    im = ID_RE.match(lines[j])
                    if im:
                        tid = im.group(1).decode('utf-8')
                if dstart is None and DATA_RE.match(lines[j]):
                    dstart = j
                j += 1
            if dstart is not None:
                dend = dstart + 1
                while dend < n and lines[dend].strip() != b']':
                    dend += 1
                if dend >= n:
                    die('第 %d 张表的 data 段缺少结束行' % (len(tables) + 1))
                tables.append({
                    'id': tid,
                    'start': i,
                    'data_start': dstart,
                    'data_end': dend,
                    'end': j,
                    'count': dend - dstart - 1,
                })
            i = j + 1
        else:
            i += 1
    return tables


def sort_one_table(lines, t, key):
    """对单张表的数据段排序，返回 (新数据行列表, 统计信息)。"""
    items = []
    for idx in range(t['data_start'] + 1, t['data_end']):
        ln = lines[idx]
        m = ROW_RE.match(ln)
        if not m:
            die('第 %d 行不是数据行：%r' % (idx + 1, ln[:80]))
        prefix = m.group(1)
        body = ln[m.end(1):]            # 从 '{' 开始，保留行内全部原文
        if body.endswith(b','):
            body = body[:-1]            # 去掉行尾逗号，稍后统一重排
        km = re.search(rb'"' + key.encode('ascii') + rb'"\s*:\s*(\d+)', body)
        if not km:
            die('表「%s」第 %d 行缺少整数 %s 字段：%r'
                % (t['id'] or '(无id)', idx + 1, key, body[:100]))
        items.append((int(km.group(1)), prefix, body))

    old_order = [x[2] for x in items]
    items.sort(key=lambda x: x[0])      # 稳定排序：编号相同的行保持原顺序
    new_order = [x[2] for x in items]

    new_lines = [
        prefix + body + (b',' if i < len(items) - 1 else b'')
        for i, (_, prefix, body) in enumerate(items)
    ]
    keys = [x[0] for x in items]
    stat = {
        'rows': len(items),
        'key_min': min(keys) if keys else None,
        'key_max': max(keys) if keys else None,
        'dup_keys': len(keys) - len(set(keys)),
        'moved': sum(1 for a, b in zip(old_order, new_order) if a != b),
        'changed': old_order != new_order,
    }
    return new_lines, stat


def main():
    ap = argparse.ArgumentParser(
        description='按 no / no1 / no2 对星表 JSON 中指定坐标表重新排序（保持原格式）')
    ap.add_argument('json_file', help='星表 JSON 文件路径')
    ap.add_argument('key', nargs='?', choices=['no', 'no1', 'no2'],
                    help='排序依据的编号字段：no / no1 / no2')
    ap.add_argument('--ids', nargs='+', metavar='ID',
                    help='要排序的表 id，可多个（精确匹配）')
    ap.add_argument('--tables', nargs='+', type=int, metavar='N',
                    help='要排序的表序号，从 1 开始（按文件中含 data 的表计数）')
    ap.add_argument('--all', action='store_true', help='排序所有含 data 的表')
    ap.add_argument('--list', action='store_true', help='只列出所有表及其数据条数')
    ap.add_argument('-o', '--output', help='输出文件路径；默认原地写回原文件')
    ap.add_argument('--dry-run', action='store_true', help='只预览，不写任何文件')
    ap.add_argument('--no-backup', action='store_true', help='原地写回时不生成备份')
    args = ap.parse_args()

    path = args.json_file
    if not os.path.isfile(path):
        die('找不到文件：' + path)
    raw = open(path, 'rb').read()
    lines = raw.split(b'\r\n')
    tables = parse_tables(lines)

    if args.list:
        print('文件：%s' % path)
        print('含 data 的表共 %d 张：' % len(tables))
        for i, t in enumerate(tables, 1):
            print('  [%d] id=%s  数据 %d 条' % (i, t['id'] or '(无id)', t['count']))
        return

    if not args.key:
        die('缺少排序字段 key（no / no1 / no2）；加 --list 可查看表清单')
    if not (args.ids or args.tables or args.all):
        die('请用 --ids / --tables / --all 指定要排序的表；加 --list 可查看表清单')

    # 解析目标表（序号从 1 开始）
    targets = set()
    if args.all:
        targets.update(range(len(tables)))
    if args.tables:
        for n in args.tables:
            if not (1 <= n <= len(tables)):
                die('表序号 %d 超出范围（1–%d）' % (n, len(tables)))
            targets.add(n - 1)
    if args.ids:
        by_id = {}
        for i, t in enumerate(tables):
            if t['id'] is not None:
                by_id.setdefault(t['id'], []).append(i)
        for tid in args.ids:
            if tid not in by_id:
                die('找不到 id 为「%s」的表。可用 id：\n  %s'
                    % (tid, '\n  '.join(repr(t['id']) for t in tables if t['id'])))
            targets.update(by_id[tid])

    # 自后向前替换，避免前面的行号失效
    plan = []
    for i in sorted(targets, reverse=True):
        new_lines, stat = sort_one_table(lines, tables[i], args.key)
        plan.append((tables[i], new_lines, stat))

    print('文件：%s' % path)
    print('排序字段：%s' % args.key)
    print('目标表：%d 张' % len(plan))
    for t, new_lines, stat in reversed(plan):
        print('  「%s」：%d 条，%s 范围 %s–%s，重复编号 %d，位置变动 %d 行%s'
              % (t['id'] or '(无id)', stat['rows'], args.key,
                 stat['key_min'], stat['key_max'], stat['dup_keys'], stat['moved'],
                 '' if stat['changed'] else '（原本已有序）'))

    if args.dry_run:
        print('\n[dry-run] 未写入任何文件。')
        return

    for t, new_lines, stat in plan:
        lines[t['data_start'] + 1:t['data_end']] = new_lines
    out = b'\r\n'.join(lines)

    if args.output:
        dest = args.output
        with open(dest, 'wb') as f:
            f.write(out)
        print('\n已写出：%s' % dest)
    else:
        if not args.no_backup:
            ts = datetime.now().strftime('%Y%m%d_%H%M%S')
            bak = path + '.bak_' + ts
            shutil.copy2(path, bak)
            print('\n已备份：%s' % bak)
        with open(path, 'wb') as f:
            f.write(out)
        print('已原地写回：%s' % path)


if __name__ == '__main__':
    main()
