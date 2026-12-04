# -*- coding: utf-8 -*-
"""把 extra-cross-id.tsv 重新打包成 Stellarium 用的 extra-cross-id.cat。

用法（双击 bat 也可）：
    python rebuild_extra_cross_id.py                 # 正常重建并备份旧 cat
    python rebuild_extra_cross_id.py --dry-run       # 只校验，不写文件
    python rebuild_extra_cross_id.py --no-backup     # 不备份旧 cat
    python rebuild_extra_cross_id.py --sort          # 打包前按 (type, num) 稳定排序
                                                     # 这样 TSV 顺序怎么变，cat 字节都不漂

格式：16 字节/条，小端 <QBBHI = StarId(8) + type(1) + comp(1) + pad(2) + num(4)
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
        raise SystemExit("找不到文本文件: " + path)
    records = []
    errors = []
    with open(path, encoding="utf-8-sig") as f:
        for lineno, line in enumerate(f, 1):
            line = line.rstrip("\r\n")
            if not line.strip() or line.lstrip().startswith("#"):
                continue
            if line.startswith("StarId"):
                continue                      # 表头
            cols = line.split("\t")
            if len(cols) < 4:
                errors.append("第%d行: 列数不足 4 -> %r" % (lineno, line))
                continue
            try:
                sid = int(cols[0].strip())
                typ = int(cols[1].strip())
                comp = int(cols[2].strip())
                num = int(cols[3].strip())
            except ValueError as e:
                errors.append("第%d行: 不是整数 (%s) -> %r" % (lineno, e, line))
                continue
            if not (0 <= sid <= MAX_U64):
                errors.append("第%d行: StarId 超出 uint64 -> %d" % (lineno, sid))
            if typ not in TYPE_NAMES:
                errors.append("第%d行: type 必须是 1/2/3/4 -> %d" % (lineno, typ))
            if not (0 <= comp <= 255):
                errors.append("第%d行: comp 超出 0..255 -> %d" % (lineno, comp))
            if not (0 <= num <= MAX_U32):
                errors.append("第%d行: num 超出 uint32 -> %d" % (lineno, num))
            records.append((sid, typ, comp, num))
    if errors:
        for e in errors[:20]:
            print("错误:", e)
        if len(errors) > 20:
            print("... 还有 %d 个错误" % (len(errors) - 20))
        raise SystemExit("共 %d 处错误，未生成 cat" % len(errors))
    return records


def main():
    dry, backup, do_sort, tsv, cat = parse_args(sys.argv[1:])
    records = read_tsv(tsv)
    if do_sort:
        # (type, num, StarId, comp)：与 reorder_extra_cross_id.py 同一套序
        records.sort(key=lambda r: (r[1], r[3], r[0], r[2]))
        print("已按 (type, num, StarId, comp) 排序")

    by_type = collections.Counter(r[1] for r in records)
    dup = [k for k, v in collections.Counter(records).items() if v > 1]
    keys = collections.Counter((r[0], r[1]) for r in records)
    dup_key = [k for k, v in keys.items() if v > 1]

    print("读入 %d 条:" % len(records),
          " ".join("%s=%d" % (TYPE_NAMES.get(t, "?"), by_type[t]) for t in sorted(by_type)))
    if dup:
        print("警告: %d 条完全重复记录" % len(dup))
    if dup_key:
        print("提示: %d 个 StarId 在同类里有多条编号（一星多号，允许）" % len(dup_key))

    buf = bytearray()
    for sid, typ, comp, num in records:
        buf += struct.pack("<QBBHI", sid, typ, comp, 0, num)

    print("输出 %d 字节 / %d 条%s" % (len(buf), len(records), "（dry-run，未写）" if dry else ""))
    if dry:
        return

    if backup and os.path.exists(cat):
        stamp = time.strftime("%Y%m%d_%H%M%S")
        bak = cat + ".bak_" + stamp
        with open(cat, "rb") as src, open(bak, "wb") as dst:
            dst.write(src.read())
        print("已备份旧文件 ->", bak)

    tmp = cat + ".tmp"
    with open(tmp, "wb") as f:
        f.write(buf)
    os.replace(tmp, cat)
    print("已写出", cat)


if __name__ == "__main__":
    main()
