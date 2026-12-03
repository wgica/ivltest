#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
恢复被"双重 GBK 编码"损坏的 UTF-8 源文件（Windows 版）。

成因：文件原本 UTF-8，被 PowerShell 5.1 以 CP936 解码后按 UTF-8 重写：
      当前文本 T = decode_cp936(original_bytes)   （行尾还被并进了下一行）

逆推：
 1) 把并掉的行尾分开：损坏文本里每行的行尾 0x0D 被吃进字符，写回时还原为 CRLF
 2) 对每个"非 ASCII 字符"，用 Windows 的 MultiByteToWideChar(936) 反查它对应的
    原始 2 字节（先建全空间映射表）。ASCII 字符原样输出。
 3) 得到的字节流按 UTF-8 解码，即原始文本。

Windows 的 CP936 解码器对未映射的双字节会吐出 U+E000..U+F8FF 私有区字符，
这些在 Python 的 gbk/cp936 编码器里是不存在的，所以必须用系统 API 反查。
"""
import ctypes
import sys

k = ctypes.windll.kernel32
MB2WC = k.MultiByteToWideChar
MB2WC.restype = ctypes.c_int
MB2WC.argtypes = [ctypes.c_uint, ctypes.c_ulong, ctypes.c_char_p, ctypes.c_int,
                  ctypes.c_wchar_p, ctypes.c_int]


def decode_cp936(b: bytes) -> str:
    buf = ctypes.create_unicode_buffer(len(b) + 2)
    n = MB2WC(936, 0, b, len(b), buf, len(buf))
    return buf[:n] if n > 0 else ""


def build_reverse_table() -> dict:
    """字符 -> 原始字节：既收 2 字节序列，也收单字节（0x80 在 CP936 里是 €）"""
    table = {}
    cands = []
    for lead in range(0x80, 0xFF):
        cands.append(bytes([lead]))                    # 单字节（0x80 = €）
        for trail in range(0x40, 0xFF):
            if trail == 0x7F:
                continue
            cands.append(bytes([lead, trail]))
    for b in cands:
        s = decode_cp936(b)
        if len(s) == 1 and s not in table:
            table[s] = b
    return table


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 2

    with open(sys.argv[1], "rb") as f:
        cur = f.read().decode("utf-8")

    rev = build_reverse_table()
    sys.stderr.write(f"[info] 反查表 {len(rev)} 条\n")

    text = cur.replace("\r\n", "\n")

    # 逐行反查：行内做字节还原，行尾统一补 CRLF。
    # 关键：不要把 U+FFFD 当字符编码——它在当前文本里代表的往往就是被吃掉的
    # 行尾 0x0D，编码成 "?" 会污染后续字节流。逐行处理天然避开跨行序列问题。
    out_lines = []
    unmapped = []
    skipped = 0
    for line in text.split("\n"):
        buf = bytearray()
        for ch in line:
            o = ord(ch)
            if o < 0x80:
                buf.append(o)
            elif ch == "\uFFFD":
                skipped += 1                      # 行尾 CR 的残影，交给下面统一补
            elif ch in rev:
                buf.extend(rev[ch])
            else:
                try:
                    buf.extend(ch.encode("gbk"))
                except UnicodeEncodeError:
                    unmapped.append(ch)
                    buf.extend(b"?")
        out_lines.append(bytes(buf))

    if unmapped:
        sys.stderr.write(f"[warn] {len(unmapped)} 个字符无法映射: "
                         + ", ".join(f"U+{ord(c):04X}" for c in unmapped[:20]) + "\n")

    result = "\r\n".join(l.decode("utf-8", errors="replace") for l in out_lines)

    with open(sys.argv[2], "w", encoding="utf-8", newline="") as f:
        f.write(result)

    bad = result.count("\uFFFD")
    print(f"[OK] 还原 {sys.argv[2]}：{len(result.splitlines())} 行，"
          f"残留 U+FFFD {bad} 处，跳过行尾残影 {skipped} 处")
    return 0 if bad == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
