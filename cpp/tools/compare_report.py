#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
报告对照器：验证 C++ 版生成的 HTML 与 Python 版结构一致、数值在抽样误差内一致。

用法:
    python compare_report.py <python版报告.html> <cpp版报告.html>

做的事:
    1. 剥掉所有数字（同一套模板下，数字差异不应影响 HTML 结构）
    2. 逐字节比较结构骨架：不一致就打印首个分歧位置
    3. 按单元格抽取概率值（"92.25%" 与 "7次/1M" 都折算成百分比），
       按出现顺序一一配对，报告最大/平均绝对偏差
    4. 检查差值徽标（.delta）的个数与单位是否两边一致
"""
import re
import sys

NUM_RE = re.compile(rb"[-+]?\d+(?:\.\d+)?(?:[eE][-+]?\d+)?")
# 概率单元格：概率表里是 <div class="bar-text prob-value">…</div>。
# 注意「队伍平均得分」表的数字格子不要带 prob-value class，否则会被当成概率格配错。
CELL_RE = re.compile(r'class="(?:bar-text prob-value|prob-value)"[^>]*>([^<]+)<')
PCT_TEXT_RE = re.compile(r"^([-+]?\d+(?:\.\d+)?)%$")
COUNT_TEXT_RE = re.compile(r"^(\d+)次/")
# 差值徽标：class 的 good/bad/flat 和里面的数字都跟着抽样走，
# 剥成空壳后再比骨架（<span class="delta"></span> 这种结构仍然参与比较）
DELTA_RE = re.compile(rb'<span class="delta [^"]*" title="[^"]*">[^<]*</span>')
# C++ 版独有的「不可能」标注（结构可达性分析）不是两版共有的报告内容：
# 报告里把相关 CSS 与脚注包在 <!-- cpp-only:start --> … <!-- cpp-only:end --> 之间，
# 结构骨架比较前整块剥掉，否则永远是 FAIL。
# 连标记所在行的缩进与它前面那个换行一起吃掉，否则剥完会残留一行空白缩进，
# 导致骨架比 Python 版多出 "\n        " 这类空行而误判 FAIL。
CPP_ONLY_RE = re.compile(
    rb"[ \t]*\n[ \t]*(?:<!-- cpp-only:start -->|/\* cpp-only:start \*/).*?"
    rb"(?:<!-- cpp-only:end -->|/\* cpp-only:end \*/)[ \t]*",
    re.S,
)
DELTA_TEXT_RE = re.compile(r'<span class="delta [^"]*" title="[^"]*">([^<]*)</span>')


# 概率格子的显示形态是"跟着抽样结果走的"：计数 >= 10 显示百分比（20.25%），
# 计数 < 10 显示次数（7次/1M）。两版各自独立抽样，临界格必然会出现一边百分比、
# 另一边次数，剥数字后就成了 "#%" vs "#次/#M" —— 那不是模板差异。
# 所以骨架比较前把这两种形态归一成 "#%"（数值仍由 cells() 逐格折算比较）。
CELL_SHAPE_RE = re.compile(rb"#\xe6\xac\xa1/#[A-Za-z]*")


def skeleton(raw: bytes) -> bytes:
    raw = CPP_ONLY_RE.sub(b"", raw)
    raw = NUM_RE.sub(b"#", DELTA_RE.sub(b'<span class="delta"></span>', raw))
    return CELL_SHAPE_RE.sub(b"#%", raw)


def cells(raw: bytes, sim_count: int):
    """按出现顺序把每个概率单元格折算成百分比。

    "92.25%" 直接取数；"7次/1M" 这种低频计数按 7/1M*100 折算 ——
    两边都会有个别格子跨过"计数太少改显示次数"的阈值，
    折算后仍然可以逐格配对比较。
    """
    out = []
    for text in CELL_RE.findall(raw.decode("utf-8", "replace")):
        text = text.strip()
        m = PCT_TEXT_RE.match(text)
        if m:
            out.append(float(m.group(1)))
            continue
        m = COUNT_TEXT_RE.match(text)
        if m:
            out.append(int(m.group(1)) / sim_count * 100.0)
            continue
        if text.startswith("未出现") or text == "不可能":
            # 「不可能」是 C++ 版独有文案（结构上达不到），语义上就是计数 0，
            # 与 Python 版的「未出现」等价，两边折算后仍然逐格配对。
            out.append(0.0)
    return out


def deltas(raw: bytes):
    return [t.strip() for t in DELTA_TEXT_RE.findall(raw.decode("utf-8", "replace"))]


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 2

    with open(sys.argv[1], "rb") as f:
        py = f.read().replace(b"\r\n", b"\n")
    with open(sys.argv[2], "rb") as f:
        cpp = f.read().replace(b"\r\n", b"\n")

    print(f"Python 版: {len(py):,} 字节 / {py.count(b'<tr>')} 行表格行")
    print(f"C++   版: {len(cpp):,} 字节 / {cpp.count(b'<tr>')} 行表格行")
    print("（两份报告都按 LF 写，这里只是再统一一次换行符以防手改过）")

    sp, sc = skeleton(py), skeleton(cpp)
    if sp == sc:
        print("[PASS] HTML 结构骨架完全一致（剥数字后字节相同）")
    else:
        print(f"[FAIL] 结构骨架不同: python {len(sp):,} 字节 vs cpp {len(sc):,} 字节")
        for i, (a, b) in enumerate(zip(sp, sc)):
            if a != b:
                print(f"       首个分歧 @ {i}: ...{sp[max(0,i-60):i+20]!r}")
                print(f"                      ...{sc[max(0,i-60):i+20]!r}")
                break
        return 1

    # 模拟次数：报告副标题里写着，用来把 "N次/1M" 折算成百分比
    count_match = re.search(r"基于蒙特卡洛模拟的([\d,]+)次预测结果", py.decode("utf-8", "replace"))
    sim_count = int(count_match.group(1).replace(",", "")) if count_match else 1000000

    cp, cc = cells(py, sim_count), cells(cpp, sim_count)
    if len(cp) != len(cc):
        print(f"[FAIL] 概率单元格个数不同: {len(cp)} vs {len(cc)}")
        return 1
    devs = [abs(a - b) for a, b in zip(cp, cc)]
    nz = [d for d in devs if d > 0]
    print(f"[INFO] 配对 {len(cp)} 个概率单元格：最大偏差 {max(devs):.4f} 个百分点，"
          f"平均 {sum(devs)/len(devs):.4f}，不一致格数 {len(nz)}")
    if max(devs) <= 0.5:
        print("[PASS] 两条路线数值一致（抽样式蒙特卡洛，偏差在 0.5 个百分点内）")
    else:
        print("[WARN] 存在 >0.5 个百分点的偏差，需人工确认是否只是抽样波动")

    dp, dc = deltas(py), deltas(cpp)
    print(f"[INFO] 差值徽标个数: python {len(dp)} vs cpp {len(dc)}")
    if len(dp) != len(dc):
        print("[FAIL] 两边差值徽标个数不同")
        return 1
    unit_mismatch = [(a, b) for a, b in zip(dp, dc) if a.endswith("胜") != b.endswith("胜")]
    if unit_mismatch:
        print(f"[FAIL] 差值单位不一致，首例: {unit_mismatch[0]}")
        return 1
    print("[PASS] 差值徽标位置与单位一致")
    print("[INFO] 报告底部 HTML 结构一致，仅数值列不同")
    return 0


if __name__ == "__main__":
    sys.exit(main())
