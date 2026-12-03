// ============================================================================
//  ivltable — 生成"选择要模拟的对局"的网页面板（ivltest）
//
//  读 data\stats.txt 拿队名 → 生成一个自包含的 HTML：
//    * 10x10 表格 = 10*9 = 90 场（主客双向各算一场，A-B 与 B-A 互不影响）
//    * 点格子勾选/取消，行头显示主队已选场数
//    * 一键：全选 / 反选 / 清空 / 恢复默认，实时校验赛程是否可用
//    * 直接保存 remaining_matches.txt（或复制文本）
//    * 选择存在 URL #hash 里，刷新/收藏不丢
//
//  用法:
//    ivltable                                 读 data\stats.txt + data\remaining_matches.txt
//    ivltable --data <stats> --matches <赛程> --out <面板.html>
// ============================================================================

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#  include <windows.h>
#endif

namespace {

std::string trim(const std::string& s) {
    std::size_t b = 0, e = s.size();
    while (b < e && static_cast<unsigned char>(s[b]) <= ' ') ++b;
    while (e > b && static_cast<unsigned char>(s[e - 1]) <= ' ') --e;
    return s.substr(b, e - b);
}

std::string toLowerAscii(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

std::vector<std::string> splitWhitespace(const std::string& s) {
    std::vector<std::string> out;
    std::istringstream iss(s);
    std::string tok;
    while (iss >> tok) out.push_back(tok);
    return out;
}

void stripBom(std::string& s) {
    if (s.size() >= 3 && static_cast<unsigned char>(s[0]) == 0xEF &&
        static_cast<unsigned char>(s[1]) == 0xBB && static_cast<unsigned char>(s[2]) == 0xBF) {
        s.erase(0, 3);
    }
}

bool fileExists(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return static_cast<bool>(f);
}

bool isAbsolutePath(const std::string& p) {
    if (p.size() >= 2 && p[1] == ':') return true;
    if (!p.empty() && (p[0] == '\\' || p[0] == '/')) return true;
    return false;
}

std::string parentDir(std::string p) {
    if (!p.empty() && (p.back() == '\\' || p.back() == '/')) p.pop_back();
    const std::size_t slash = p.find_last_of("\\/");
    return (slash == std::string::npos) ? std::string{} : p.substr(0, slash + 1);
}

std::string exeDir() {
#ifdef _WIN32
    char buf[MAX_PATH];
    const DWORD n = GetModuleFileNameA(nullptr, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return {};
    const std::string path(buf, n);
    const std::size_t slash = path.find_last_of("\\/");
    return (slash == std::string::npos) ? std::string{} : path.substr(0, slash + 1);
#else
    return {};
#endif
}

// ---------------------------------------------------------------------------
// 数据/产物目录解析（与 ivlsim 同一套规则）
//   共享数据住 data\：当前目录 → 当前目录\data → exe 目录及其各级父目录
//   产物（面板 HTML）默认落 cpp/out 目录
// ---------------------------------------------------------------------------
#ifndef _WIN32
#  include <sys/stat.h>
#  include <sys/types.h>
#endif

bool dirExists(const std::string& p) {
#ifdef _WIN32
    const DWORD attr = GetFileAttributesA(p.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
#else
    struct stat st {};
    return ::stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

void ensureDir(const std::string& p) {
    if (p.empty() || dirExists(p)) return;
    const std::string up = parentDir(p);
    if (!up.empty() && up != p) ensureDir(up);      // 递归补上级目录
#ifdef _WIN32
    CreateDirectoryA(p.c_str(), nullptr);
#else
    ::mkdir(p.c_str(), 0755);
#endif
}

std::string joinPath(const std::string& dir, const std::string& name) {
    if (dir.empty()) return name;
    if (dir.back() == '\\' || dir.back() == '/') return dir + name;
    return dir + "\\" + name;
}

std::string findDataDir() {
    if (dirExists("data")) return "data";
    std::string base = exeDir();
    for (int depth = 0; depth < 4 && !base.empty(); ++depth) {
        const std::string cand = joinPath(base, "data");
        if (dirExists(cand)) return cand;
        const std::string up = parentDir(base);
        if (up.empty() || up == base) break;
        base = up;
    }
    return {};
}

// 与 ivlsim 一致的查找顺序：当前目录 → 当前目录\data → exe 目录 → 向上逐级（含 data\）
std::string findUpwards(const std::string& rel) {
    if (rel.empty() || isAbsolutePath(rel)) return rel;
    if (fileExists(rel)) return rel;
    const std::string localData = joinPath("data", rel);
    if (fileExists(localData)) return localData;
    std::string base = exeDir();
    for (int depth = 0; depth < 4 && !base.empty(); ++depth) {
        const std::string cand = joinPath(base, rel);
        if (fileExists(cand)) return cand;
        const std::string candData = joinPath(joinPath(base, "data"), rel);
        if (fileExists(candData)) return candData;
        const std::string up = parentDir(base);
        if (up.empty() || up == base) break;
        base = up;
    }
    return rel;
}

std::string resolveDataFile(const std::string& rel) {
    if (rel.empty() || isAbsolutePath(rel)) return rel;
    const std::string found = findUpwards(rel);
    if (fileExists(found)) return found;
    if (rel.find('\\') != std::string::npos || rel.find('/') != std::string::npos) return rel;
    const std::string dir = findDataDir();
    return dir.empty() ? rel : joinPath(dir, rel);
}

std::string defaultOutDir() {
    const std::string ed = exeDir();
    if (ed.empty()) return {};
    std::string trimmed = ed;
    while (!trimmed.empty() && (trimmed.back() == '\\' || trimmed.back() == '/')) trimmed.pop_back();
    const std::size_t slash = trimmed.find_last_of("\\/");
    const std::string leaf = (slash == std::string::npos) ? trimmed : trimmed.substr(slash + 1);
    if (toLowerAscii(leaf) == "build") return joinPath(parentDir(ed), "out");
    return joinPath(ed, "out");
}

std::string resolveOutPath(const std::string& name) {
    if (name.empty()) return name;
    if (isAbsolutePath(name)) {
        ensureDir(parentDir(name));
        return name;
    }
    if (name.find('\\') != std::string::npos || name.find('/') != std::string::npos) {
        ensureDir(parentDir(name));
        return name;
    }
    const std::string dir = defaultOutDir();
    if (dir.empty()) return name;
    ensureDir(dir);
    return dirExists(dir) ? joinPath(dir, name) : name;
}

std::string absolutePath(const std::string& p) {
    if (p.empty() || isAbsolutePath(p)) return p;
#ifdef _WIN32
    char buf[MAX_PATH];
    const DWORD n = GetFullPathNameA(p.c_str(), MAX_PATH, buf, nullptr);
    if (n > 0 && n < MAX_PATH) return std::string(buf, n);
#endif
    return p;
}

// 队名会进 JS 字符串字面量：只允许 [A-Za-z0-9._-]
bool safeTeamName(const std::string& s) {
    if (s.empty()) return false;
    for (unsigned char c : s)
        if (!(std::isalnum(c) || c == '.' || c == '_' || c == '-')) return false;
    return true;
}

struct Args {
    std::string data = "stats.txt";
    std::string matches = "remaining_matches.txt";
    std::string out = "remaining_matches_panel.html";
};

void printUsage() {
    std::cout <<
        "ivltable — 生成选择对局的网页面板（输出 remaining_matches.txt 供 ivlsim 使用）\n"
        "\n"
        "用法: ivltable [选项]\n"
        "  --data <路径>     stats 数据文件（默认 data\\stats.txt，从中取队名）\n"
        "  --matches <路径>  现有赛程文件（默认 data\\remaining_matches.txt，作为初始勾选）\n"
        "  --out <路径>      面板输出路径（默认 cpp\\out\\remaining_matches_panel.html）\n"
        "  -h, --help        显示本帮助\n";
}

bool parseArgs(int argc, char** argv, Args& args, int& exitCode) {
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto value = [&](const char* name) -> const char* {
            if (i + 1 >= argc) { std::cerr << "选项 " << name << " 需要一个值\n"; exitCode = 2; return nullptr; }
            return argv[++i];
        };
        if (a == "--data") { const char* v = value("--data"); if (!v) return false; args.data = v; }
        else if (a == "--matches") { const char* v = value("--matches"); if (!v) return false; args.matches = v; }
        else if (a == "--out") { const char* v = value("--out"); if (!v) return false; args.out = v; }
        else if (a == "-h" || a == "--help") { printUsage(); exitCode = 0; return false; }
        else { std::cerr << "未知选项: " << a << "\n"; printUsage(); exitCode = 2; return false; }
    }
    return true;
}

// 面板主体：%TEAMS% / %DEFAULT% / %TARGET% 由 C++ 注入。
// 配色刻意走素色（无渐变、无高饱和），选中态是低饱和蓝，靠"✓ + 边框加粗"表达状态。
const char* kTemplate = R"HTML(<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>IVL 模拟对局选择</title>
<style>
    :root {
        --ink: #2f3336;
        --muted: #8b9298;
        --line: #dfe3e8;
        --panel: #ffffff;
        --page: #f4f5f7;
        --cell: #fafbfc;
        --cell-hover: #f0f2f5;
        --sel: #e8eef7;
        --sel-line: #93a8c4;
        --ok: #2f7a4f;
        --warn: #a8602a;
    }
    * { margin: 0; padding: 0; box-sizing: border-box; }
    body {
        font-family: 'Segoe UI', 'Microsoft YaHei', system-ui, sans-serif;
        background: var(--page);
        color: var(--ink);
        padding: 28px 20px 44px;
        font-size: 15px;
    }
    .wrap { max-width: 1080px; margin: 0 auto; }
    h1 { font-size: 1.35em; font-weight: 600; letter-spacing: .01em; }
    .sub { color: var(--muted); font-size: .92em; margin: 6px 0 20px; }
    .card {
        background: var(--panel);
        border: 1px solid var(--line);
        border-radius: 8px;
        padding: 18px 20px;
        margin-bottom: 16px;
    }
    .toolbar { display: flex; flex-wrap: wrap; gap: 10px; align-items: center; margin-bottom: 14px; }
    .count { font-size: .95em; color: var(--muted); }
    .count b { color: var(--ink); font-size: 1.1em; font-weight: 600; }
    .grow { flex: 1; }
    button {
        font: inherit; font-size: .9em;
        padding: 7px 14px;
        border: 1px solid var(--line);
        border-radius: 6px;
        background: #fff;
        color: var(--ink);
        cursor: pointer;
    }
    button:hover { background: var(--cell-hover); border-color: #c6ccd4; }
    button.primary { background: #41556e; border-color: #41556e; color: #fff; }
    button.primary:hover { background: #38495f; border-color: #38495f; }
    table { border-collapse: separate; border-spacing: 4px; width: 100%; table-layout: fixed; }
    th {
        font-size: .78em; font-weight: 600; color: var(--muted);
        padding: 6px 2px; text-align: center; letter-spacing: .02em;
    }
    th.rowhead {
        background: #eceef1; color: var(--ink); border-radius: 6px;
        font-size: .8em; text-align: right; padding: 6px 8px; white-space: nowrap;
    }
    th.rowhead .n { color: var(--muted); font-weight: 400; margin-left: 5px; font-size: .92em; }
    td.cell {
        height: 46px; border-radius: 6px; cursor: pointer;
        background: var(--cell); border: 1px solid var(--line);
        font-size: .82em; color: #9aa1a8; text-align: center;
        user-select: none; vertical-align: middle;
    }
    td.cell:hover { background: var(--cell-hover); border-color: #c6ccd4; }
    td.cell.on {
        background: var(--sel); border: 2px solid var(--sel-line);
        color: #33475f; font-weight: 600;
    }
    td.cell.on .mark { color: var(--sel-line); }
    td.cell .mark { display: block; font-size: .72em; line-height: 1; margin-top: 2px; color: transparent; }
    td.self { background: #f7f8fa; border: 1px dashed #e6e9ed; cursor: default; }
    td.self:hover { background: #f7f8fa; border-color: #e6e9ed; }
    .msg { border-radius: 6px; padding: 9px 12px; font-size: .9em; margin-bottom: 14px; border: 1px solid; }
    .msg.ok { background: #f2f7f3; border-color: #cfe2d5; color: var(--ok); }
    .msg.warn { background: #fbf5ef; border-color: #ead9c7; color: var(--warn); }
    textarea {
        width: 100%; height: 200px; font-family: Consolas, 'Courier New', monospace;
        font-size: .88em; line-height: 1.5; padding: 10px 12px;
        border: 1px solid var(--line); border-radius: 6px; resize: vertical;
        background: #fcfcfd; color: #33383d;
    }
    h2 { font-size: 1em; font-weight: 600; margin-bottom: 10px; }
    .hint { color: var(--muted); font-size: .86em; line-height: 1.7; margin-top: 10px; }
    code { background: #eef0f3; padding: 1px 5px; border-radius: 3px; font-size: .92em; }
    .legend { display: flex; gap: 18px; flex-wrap: wrap; color: var(--muted); font-size: .85em; margin-top: 12px; }
    .legend i { display: inline-block; width: 12px; height: 12px; border-radius: 3px;
                vertical-align: -2px; margin-right: 6px; }
    .sw-off { background: var(--cell); border: 1px solid var(--line); }
    .sw-on { background: var(--sel); border: 2px solid var(--sel-line); }
</style>
</head>
<body>
<div class="wrap">
    <h1>IVL 模拟对局选择</h1>
    <div class="sub">表格是 10×10 的主客双向对阵：点一下勾选"这场还没打、要参与模拟"，勾完保存成 remaining_matches.txt</div>

    <div class="card">
        <div id="msg"></div>
        <div class="toolbar">
            <div class="count">已选 <b id="nSel">0</b> / <b id="nAll">0</b> 场</div>
            <div class="grow"></div>
            <button onclick="pickAll()">全选</button>
            <button onclick="invert()">反选</button>
            <button onclick="restoreDefault()">恢复默认</button>
            <button onclick="clearAll()">清空</button>
        </div>
        <table id="tbl"></table>
        <div class="legend">
            <span><i class="sw-off"></i>未选（这场已打完 / 不模拟）</span>
            <span><i class="sw-on"></i>已选（要模拟）</span>
            <span>行 = 主队，列 = 客队；A-B 与 B-A 是两场不同的比赛</span>
        </div>
        <div class="toolbar" style="margin:16px 0 0;">
            <button class="primary" onclick="saveFile()">保存 remaining_matches.txt</button>
            <button onclick="copyText()">复制文本</button>
            <button onclick="applyHash()">从网址恢复选择</button>
        </div>
    </div>

    <div class="card">
        <h2>将写入 remaining_matches.txt 的内容</h2>
        <textarea id="preview" readonly></textarea>
        <div class="hint">
            把保存下来的 <code>remaining_matches.txt</code> 覆盖到：<br>
            <code>%TARGET%</code><br>
            然后运行 <code>ivlsim.exe --sim 1000000</code>：它只模拟你勾选的这些对局。<br>
            已打完的比赛请取消勾选——没勾的对局不会被模拟，也不会给任何队记胜负。
        </div>
    </div>
</div>

<script>
const TEAMS = %TEAMS%;
const DEFAULT_SEL = %DEFAULT%;
const N = TEAMS.length;
const key = (i, j) => i + '-' + j;          // 有序：i 主 j 客，A-B 与 B-A 各自独立

let sel = new Set();

function loadInitial() {
    if (location.hash.length > 1) {
        const raw = decodeURIComponent(location.hash.slice(1));
        raw.split(',').forEach(k => { if (k) sel.add(k); });
        if (sel.size > 0) return;
    }
    DEFAULT_SEL.forEach(k => sel.add(k));
}

function buildTable() {
    const t = document.getElementById('tbl');
    t.innerHTML = '';

    const hr = document.createElement('tr');
    const corner = document.createElement('th');
    corner.textContent = '主 \\ 客';
    hr.appendChild(corner);
    TEAMS.forEach(name => {
        const th = document.createElement('th');
        th.textContent = name.toUpperCase();
        hr.appendChild(th);
    });
    t.appendChild(hr);

    TEAMS.forEach((name, i) => {
        const tr = document.createElement('tr');
        const th = document.createElement('th');
        th.className = 'rowhead';
        th.innerHTML = name.toUpperCase() + '<span class="n" id="cnt' + i + '"></span>';
        tr.appendChild(th);

        TEAMS.forEach((other, j) => {
            const td = document.createElement('td');
            if (i === j) {
                td.className = 'self';
                td.textContent = '';
            } else {
                td.className = 'cell';
                td.dataset.k = key(i, j);
                td.onclick = () => toggle(key(i, j));
                td.innerHTML = other.toUpperCase() + '<span class="mark">✓</span>';
            }
            tr.appendChild(td);
        });
        t.appendChild(tr);
    });
    render();
}

function toggle(k) {
    if (sel.has(k)) sel.delete(k); else sel.add(k);
    render();
}

function render() {
    const perTeam = TEAMS.map(() => 0);

    document.querySelectorAll('td.cell').forEach(td => {
        const k = td.dataset.k;
        const on = sel.has(k);
        td.className = 'cell' + (on ? ' on' : '');
        if (on) {
            const a = Number(k.split('-')[0]);
            const b = Number(k.split('-')[1]);
            perTeam[a]++; perTeam[b]++;
        }
    });

    TEAMS.forEach((_, i) => {
        const c = document.getElementById('cnt' + i);
        if (c) c.textContent = perTeam[i] + ' 场';
    });

    document.getElementById('nSel').textContent = sel.size;
    document.getElementById('nAll').textContent = N * (N - 1);

    const miss = TEAMS.filter((_, i) => perTeam[i] === 0);
    const box = document.getElementById('msg');
    if (sel.size === 0) {
        box.className = 'msg warn';
        box.textContent = '⚠ 一场都没选：ivlsim 会报错退出。至少要勾一场。';
    } else if (miss.length) {
        box.className = 'msg warn';
        box.textContent = '⚠ 这些队在你的选择里一场都没有：' + miss.map(s => s.toUpperCase()).join('、')
            + '。它们会被当成"不再比赛"，预测会退化成 0 胜。';
    } else {
        box.className = 'msg ok';
        box.textContent = '✓ 全部 ' + N + ' 支队都有比赛，选择有效。';
    }

    renderPreview();
    history.replaceState(null, '', '#' + encodeURIComponent([...sel].sort().join(',')));
}

function renderPreview() {
    const lines = [];
    for (let i = 0; i < N; i++)
        for (let j = 0; j < N; j++)
            if (i !== j && sel.has(key(i, j))) lines.push(TEAMS[i] + ' ' + TEAMS[j]);
    document.getElementById('preview').value =
        '# IVL 剩余比赛安排（由 ivltable 面板生成）\n# 每行一场：队伍1 队伍2（前为主队）\n\n'
        + lines.join('\n') + (lines.length ? '\n' : '');
}

function pickAll() {
    sel = new Set();
    for (let i = 0; i < N; i++)
        for (let j = 0; j < N; j++)
            if (i !== j) sel.add(key(i, j));
    render();
}

function clearAll() { sel = new Set(); render(); }

function invert() {
    const next = new Set();
    for (let i = 0; i < N; i++)
        for (let j = 0; j < N; j++)
            if (i !== j && !sel.has(key(i, j))) next.add(key(i, j));
    sel = next;
    render();
}

function restoreDefault() { sel = new Set(DEFAULT_SEL); render(); }

function applyHash() {
    sel = new Set();
    if (location.hash.length > 1) {
        decodeURIComponent(location.hash.slice(1)).split(',').forEach(k => { if (k) sel.add(k); });
    }
    render();
}

function saveFile() {
    const text = document.getElementById('preview').value;
    const blob = new Blob([text], { type: 'text/plain;charset=utf-8' });
    const a = document.createElement('a');
    a.href = URL.createObjectURL(blob);
    a.download = 'remaining_matches.txt';
    document.body.appendChild(a);
    a.click();
    document.body.removeChild(a);
    setTimeout(() => URL.revokeObjectURL(a.href), 4000);
}

function copyText() {
    const ta = document.getElementById('preview');
    ta.select();
    ta.setSelectionRange(0, 999999);
    let ok = false;
    try { ok = document.execCommand('copy'); } catch (e) { ok = false; }
    if (navigator.clipboard) { navigator.clipboard.writeText(ta.value).catch(() => {}); ok = true; }
    const box = document.getElementById('msg');
    box.className = ok ? 'msg ok' : 'msg warn';
    box.textContent = ok ? '✓ 已复制到剪贴板，粘进 remaining_matches.txt 即可。'
                         : '浏览器不允许自动复制，请手动全选上面的文本框复制。';
}

loadInitial();
buildTable();
</script>
</body>
</html>
)HTML";

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif

    Args args;
    int exitCode = 0;
    if (!parseArgs(argc, argv, args, exitCode)) return exitCode;

    // 1) 队名：从 stats.txt 读（与 ivlsim 同源）
    const std::string dataPath = resolveDataFile(args.data);
    std::ifstream din(dataPath, std::ios::binary);
    if (!din) {
        std::cerr << "错误: 找不到 " << dataPath << "（stats.txt），队名要从它读\n";
        return 1;
    }

    std::vector<std::string> teams;
    std::string line;
    while (std::getline(din, line)) {
        stripBom(line);
        line = trim(line);
        if (line.empty()) continue;
        const std::vector<std::string> parts = splitWhitespace(line);
        if (parts.size() < 8) continue;
        const std::string name = toLowerAscii(parts[0]);
        if (!safeTeamName(name)) {
            std::cerr << "警告: 队名 " << name << " 含特殊字符，面板可能显示异常\n";
        }
        teams.push_back(name);
    }
    if (teams.size() < 2) {
        std::cerr << "错误: 从 " << dataPath << " 只读到 " << teams.size() << " 支队伍\n";
        return 1;
    }

    // 2) 现有赛程 → 面板初始勾选（有序对：a b 与 b a 是两场）
    const std::string matchesPath = resolveDataFile(args.matches);
    std::vector<std::pair<int, int>> preset;
    {
        std::ifstream fin(matchesPath, std::ios::binary);
        if (fin) {
            std::set<std::pair<int, int>> seen;
            std::string ml;
            while (std::getline(fin, ml)) {
                stripBom(ml);
                ml = trim(ml);
                if (ml.empty() || ml[0] == '#') continue;
                const std::vector<std::string> parts = splitWhitespace(ml);
                if (parts.size() < 2) continue;
                const std::string t1 = toLowerAscii(parts[0]);
                const std::string t2 = toLowerAscii(parts[1]);
                int a = -1, b = -1;
                for (std::size_t k = 0; k < teams.size(); ++k) {
                    if (teams[k] == t1) a = static_cast<int>(k);
                    if (teams[k] == t2) b = static_cast<int>(k);
                }
                if (a < 0 || b < 0 || a == b) continue;
                if (seen.insert(std::make_pair(a, b)).second) preset.emplace_back(a, b);
            }
        }
    }

    // 3) 注入模板
    std::ostringstream jsTeams;
    jsTeams << "[";
    for (std::size_t i = 0; i < teams.size(); ++i)
        jsTeams << (i ? ", " : "") << "\"" << teams[i] << "\"";
    jsTeams << "]";

    std::ostringstream jsDefault;
    jsDefault << "[";
    for (std::size_t i = 0; i < preset.size(); ++i)
        jsDefault << (i ? ", " : "") << "\"" << preset[i].first << "-" << preset[i].second << "\"";
    jsDefault << "]";

    std::string html = kTemplate;
    auto replaceAll = [](std::string& s, const std::string& from, const std::string& to) {
        std::size_t pos = 0;
        while ((pos = s.find(from, pos)) != std::string::npos) {
            s.replace(pos, from.size(), to);
            pos += to.size();
        }
    };
    replaceAll(html, "%TEAMS%", jsTeams.str());
    replaceAll(html, "%DEFAULT%", jsDefault.str());
    replaceAll(html, "%TARGET%", absolutePath(matchesPath));

    args.out = resolveOutPath(args.out);
    std::ofstream out(args.out, std::ios::binary);
    if (!out) {
        std::cerr << "错误: 无法写入 " << args.out << "\n";
        return 1;
    }
    out << html;
    out.close();

    std::cout << "面板已生成: " << absolutePath(args.out) << "\n"
              << "  队伍: " << teams.size() << " 支（来自 " << dataPath << "）\n"
              << "  可勾选: " << teams.size() * (teams.size() - 1) << " 场（主客双向）\n"
              << "  初始勾选: " << preset.size() << " 场（来自 " << matchesPath << "）\n"
              << "  用浏览器打开它，勾好后点\"保存 remaining_matches.txt\"，覆盖到:\n"
              << "    " << absolutePath(matchesPath) << "\n";
    return 0;
}
