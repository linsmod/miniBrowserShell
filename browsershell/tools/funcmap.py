#!/usr/bin/env python3
"""Map functions of one C file: ranges, linkage, and first-level dependencies.

用于平台边界搬迁（docs/task-platform-boundary.md）：先出清单，再按行号范围搬，
最后才删旧文件。CSV 每一行是一个函数定义或函数声明。

列：
  name        函数名
  kind        def = 有函数体；proto = 只有声明（以 ';' 结束）
  linkage     static / extern（非 static 即 extern，便于发现会被链接到外部符号的名字）
  start,end   起始/结束行（def 取函数体收尾 '}' 的行；proto 取 ';' 的行）
  lines       end-start+1
  role        seed = --seed 指定的目标；dep = seed 的一级依赖；other = 无关
  in_target   1 = 应进入目标文件；0 = 留在原文件（这是"少一步查找"的那一列）
  why         seed / dep / dep-stay / decl-of-def / unrelated
  callees     def 体内调用到的、本文件有定义的函数（一级）
  dep_of      哪些 seed 直接调用它

第二个 CSV（--extern-out）：本文件之外被调用的符号，按所属函数归属，
  class = win32（Windows API）或 other（其他外部函数/宏），用于决定平台头里要暴露什么。

用法：
  python tools/funcmap.py src/main.c --out temp/funcmap/main.csv `
      --extern-out temp/funcmap/main-extern.csv `
      --seed "WinMain,createShellWindow,paintShell" --stay "closeTab,updateStatus"
"""

import argparse
import csv
import os
import re
import sys

C_KEYWORDS = {
    "if", "for", "while", "switch", "return", "sizeof", "case", "do", "else",
    "defined", "typeof", "offsetof", "static", "const", "unsigned", "signed",
    "void", "int", "char", "short", "long", "float", "double", "struct",
    "union", "enum", "typedef", "extern", "volatile", "register", "inline",
}

# Win32 名字的判定：显式常见调用 + 前缀启发式。
WIN32_PREFIXES = (
    "Create", "Get", "Set", "Show", "Update", "Invalidate", "Post", "Send",
    "Begin", "End", "Load", "Release", "Delete", "Select", "Register",
    "Unregister", "Enum", "Track", "Open", "Close", "Map", "Unmap", "Find",
    "Client", "Screen", "Monitor", "Dwm", "Imm", "SetWindow", "GetWindow",
    "GetClient", "GetCursor", "SetCursor", "GetCapture", "SetCapture",
    "GetFocus", "SetFocus", "KillTimer", "SetTimer", "MessageBox", "DefWindow",
    "BitBlt", "GdiFlush", "CreateDIBSection", "CreateCompatible", "MulDiv",
    "IsZoomed", "IsWindow", "AdjustWindow", "RedrawWindow", "ValidateRect",
    "GetSystemMetrics", "SystemParametersInfo", "AnimateWindow", "SetLayered",
    "GetDpiForWindow", "ScreenToClient", "ClientToScreen", "GetKeyState",
    "GetKeyboardState", "TranslateMessage", "DispatchMessage", "PeekMessage",
    "PostQuitMessage", "WaitMessage", "Sleep", "GetTickCount", "QueryPerformance",
)

EXTERN_ALWAYS = {
    "MulDiv", "BitBlt", "GdiFlush", "PostQuitMessage", "DispatchMessage",
    "TranslateMessage", "PeekMessage", "GetMessageA", "GetMessageW", "Sleep",
}


def mask_source(text):
    """把注释、字符串、字符字面量、预处理指令整行替换成空格，保留换行与偏移。"""
    out = list(text)
    n = len(text)
    i = 0

    def blank(k):
        if out[k] != "\n":
            out[k] = " "

    while i < n:
        c = text[i]
        nxt = text[i + 1] if i + 1 < n else ""
        if c == "/" and nxt == "/":
            blank(i)
            blank(i + 1)
            i += 2
            while i < n and text[i] != "\n":
                blank(i)
                i += 1
            continue
        if c == "/" and nxt == "*":
            blank(i)
            blank(i + 1)
            i += 2
            while i < n and not (text[i] == "*" and i + 1 < n and text[i + 1] == "/"):
                blank(i)
                i += 1
            if i < n:
                blank(i)
                blank(i + 1)
                i += 2
            continue
        if c in ('"', "'"):
            quote = c
            blank(i)
            i += 1
            while i < n and text[i] != quote:
                if text[i] == "\\":
                    blank(i)
                    i += 1
                    if i < n:
                        blank(i)
                        i += 1
                    continue
                if text[i] == "\n":      # 未闭合的引号：不在同一行继续吞
                    break
                blank(i)
                i += 1
            if i < n and text[i] == quote:
                blank(i)
                i += 1
            continue
        i += 1

    # 预处理指令整行（含反斜杠续行）也一并屏蔽。
    lines = "".join(out).split("\n")
    k = 0
    while k < len(lines):
        head = lines[k].lstrip()
        if head.startswith("#"):
            cont = lines[k].rstrip().endswith("\\")
            lines[k] = " " * len(lines[k])
            while cont and k + 1 < len(lines):
                k += 1
                cont = lines[k].rstrip().endswith("\\")
                lines[k] = " " * len(lines[k])
        k += 1
    return "\n".join(lines)


IDENT_TAIL = re.compile(r"([A-Za-z_]\w*)\s*$")
CALL = re.compile(r"\b([A-Za-z_]\w*)\s*\(")


def one_line(text):
    return re.sub(r"\s+", " ", text).strip()


def header_name(header):
    """从 'static LRESULT CALLBACK foo(...)' 这类头部取出函数名；不是函数头部则返回 None。"""
    text = header.strip()
    if not text:
        return None
    if re.search(r"\btypedef\b", text):
        return None
    paren = text.find("(")
    if paren < 0:
        return None
    prefix = text[:paren]
    if "=" in prefix:                 # 初始化表达式里出现的调用，不是函数头部
        return None
    m = IDENT_TAIL.search(prefix)
    if not m:
        return None
    name = m.group(1)
    if name in C_KEYWORDS:
        return None
    return name


def match_brace(masked, open_index):
    """masked[open_index] == '{'，返回配对的 '}' 下标。"""
    depth = 0
    i = open_index
    n = len(masked)
    while i < n:
        if masked[i] == "{":
            depth += 1
        elif masked[i] == "}":
            depth -= 1
            if depth == 0:
                return i
        i += 1
    return n - 1


def parse(text, path):
    masked = mask_source(text)
    line_of = [0] * (len(masked) + 1)
    line = 1
    for idx, ch in enumerate(masked):
        line_of[idx] = line
        if ch == "\n":
            line += 1
    line_of[len(masked)] = line

    def first_line(lo, hi):
        """header 里第一个非空白字符所在行：语句起点常落在上一行的换行/空行上。"""
        k = lo
        while k < hi and masked[k] in " \t\r\n":
            k += 1
        return line_of[min(k, hi)] if hi > lo else line_of[lo]

    funcs = []
    depth = 0
    stmt_start = 0
    i = 0
    n = len(masked)

    while i < n:
        c = masked[i]
        if c == "{" and depth == 0:
            header = masked[stmt_start:i]
            name = header_name(header)
            if name:
                close = match_brace(masked, i)
                body = masked[i + 1:close]
                funcs.append({
                    "name": name,
                    "kind": "def",
                    "linkage": "static" if re.match(r"\s*static\b", header) else "extern",
                    "start": first_line(stmt_start, i),
                    "end": line_of[close],
                    "sig": one_line(header),
                    "body": body,
                })
                stmt_start = close + 1
                i = close + 1
                continue
            depth += 1
            i += 1
            continue
        if c == "{":
            depth += 1
            i += 1
            continue
        if c == "}":
            if depth > 0:
                depth -= 1
            i += 1
            continue
        if c == ";" and depth == 0:
            header = masked[stmt_start:i]
            name = header_name(header)
            if name:
                funcs.append({
                    "name": name,
                    "kind": "proto",
                    "linkage": "static" if re.match(r"\s*static\b", header) else "extern",
                    "start": first_line(stmt_start, i),
                    "end": line_of[i],
                    "sig": one_line(header),
                    "body": "",
                })
            stmt_start = i + 1
            i += 1
            continue
        i += 1

    for f in funcs:
        f["path"] = path
        f["lines"] = f["end"] - f["start"] + 1
    return funcs, masked


def classify_extern(name):
    if name in EXTERN_ALWAYS:
        return "win32"
    if name.isupper():                      # 全大写更像宏
        return "other"
    for p in WIN32_PREFIXES:
        if name.startswith(p) and (len(name) > len(p)) and name[len(p)].isupper():
            return "win32"
    if name[0].isupper():
        return "win32"
    return "other"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("source", help="要分析的 .c 文件")
    ap.add_argument("--out", required=True, help="函数清单 CSV")
    ap.add_argument("--extern-out", help="外部被调用符号 CSV")
    ap.add_argument("--seed", default="", help="目标函数名，逗号分隔")
    ap.add_argument("--stay", default="", help="依赖但决定留在原文件的函数名，逗号分隔")
    ap.add_argument("--emit-out", help="把 in_target=1 的函数逐字拼成一个新文件")
    args = ap.parse_args()

    with open(args.source, "r", encoding="utf-8", errors="replace") as fh:
        text = fh.read()

    funcs, masked = parse(text, args.source)

    seeds = [s.strip() for s in args.seed.split(",") if s.strip()]
    stay = {s.strip() for s in args.stay.split(",") if s.strip()}

    by_name = {}
    for f in funcs:
        by_name.setdefault(f["name"], []).append(f)

    defined = {name for name, rows in by_name.items() if any(r["kind"] == "def" for r in rows)}

    # 一级依赖
    dep_of = {}
    for f in funcs:
        calls = []
        if f["kind"] == "def":
            for m in CALL.finditer(f["body"]):
                name = m.group(1)
                if name in defined and name != f["name"] and name not in calls:
                    calls.append(name)
        f["callees"] = calls
        if f["name"] in seeds:
            for name in calls:
                dep_of.setdefault(name, []).append(f["name"])

    # 外部被调用符号
    extern_rows = []
    if args.extern_out:
        for f in funcs:
            if f["kind"] != "def":
                continue
            seen = []
            for m in CALL.finditer(f["body"]):
                name = m.group(1)
                if name in by_name or name in C_KEYWORDS or name in seen:
                    continue
                seen.append(name)
                extern_rows.append({
                    "owner": f["name"],
                    "symbol": name,
                    "class": classify_extern(name),
                })

    # 每个名字的结论（CSV 与 emit 共用）
    decision = {}
    for name in by_name:
        if name in seeds:
            decision[name] = ("seed", 1, "seed")
        elif name in dep_of:
            if name in stay:
                decision[name] = ("dep", 0, "dep-stay")
            else:
                decision[name] = ("dep", 1, "dep")
        else:
            decision[name] = ("other", 0, "unrelated")

    # 输出
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, "w", newline="", encoding="utf-8") as fh:
        w = csv.writer(fh)
        w.writerow(["name", "kind", "linkage", "start", "end", "lines", "role",
                    "in_target", "why", "sig", "callees", "dep_of"])
        for f in funcs:
            name = f["name"]
            role, target, why = decision[name]
            if f["kind"] == "proto" and any(r["kind"] == "def" for r in by_name[name]):
                why = why + "+decl" if why != "seed" else "seed+decl"
            w.writerow([name, f["kind"], f["linkage"], f["start"], f["end"],
                        f["lines"], role, target, why, f["sig"],
                        ";".join(f["callees"]), ";".join(dep_of.get(name, []))])

    if args.emit_out:
        lines = text.split("\n")
        moved = [f for f in funcs
                 if f["kind"] == "def" and decision[f["name"]][1] == 1]
        moved.sort(key=lambda f: f["start"])
        os.makedirs(os.path.dirname(os.path.abspath(args.emit_out)), exist_ok=True)
        with open(args.emit_out, "w", encoding="utf-8", newline="\n") as fh:
            fh.write("/* 由 tools/funcmap.py 从 %s 逐字抽出（未改逻辑）。\n"
                     " * 块顺序 = 源文件顺序；注释里的行号指向源文件。 */\n\n"
                     % args.source.replace("\\", "/"))
            fh.write("/* ---- forward declarations ---- */\n")
            for f in moved:
                fh.write("%s;\n" % f["sig"])
            fh.write("\n")
            for f in moved:
                fh.write("\n/* ---- %s  (%s:%d-%d, %d lines) ---- */\n"
                         % (f["name"], os.path.basename(args.source), f["start"],
                            f["end"], f["lines"]))
                fh.write("\n".join(lines[f["start"] - 1:f["end"]]) + "\n")
        print("emitted: %d defs, %d lines -> %s" % (
            len(moved), sum(f["lines"] for f in moved), args.emit_out))

    if args.extern_out:
        os.makedirs(os.path.dirname(os.path.abspath(args.extern_out)), exist_ok=True)
        with open(args.extern_out, "w", newline="", encoding="utf-8") as fh:
            w = csv.DictWriter(fh, fieldnames=["owner", "symbol", "class"])
            w.writeheader()
            w.writerows(extern_rows)

    defs = sum(1 for f in funcs if f["kind"] == "def")
    protos = sum(1 for f in funcs if f["kind"] == "proto")
    print("functions: %d defs, %d protos -> %s" % (defs, protos, args.out))
    if args.extern_out:
        print("extern calls: %d -> %s" % (len(extern_rows), args.extern_out))
    if seeds:
        missing = [s for s in seeds if s not in by_name]
        picked = [f for f in funcs if f["name"] in seeds]
        deps = [n for n in dep_of if n not in seeds]
        dep_lines = sum(f["lines"] for f in funcs if f["name"] in deps)
        print("seeds: %d (missing: %s)" % (len(picked), ",".join(missing) if missing else "-"))
        print("deps: %d names, %d lines; seeds+moved deps = %d lines" % (
            len(deps), dep_lines,
            sum(f["lines"] for f in funcs
                if f["name"] in seeds or (f["name"] in deps and f["name"] not in stay)
                and f["kind"] == "def")))
        stay_hit = sorted(n for n in dep_of if n in stay)
        if stay_hit:
            print("deps kept behind (stay): %s" % ", ".join(stay_hit))
    return 0


if __name__ == "__main__":
    sys.exit(main())
