// ============================================================================
//  ivlscore — 生成"编辑当前积分"的网页面板（ivltest）
//
//  读 data\stats.txt 拿队名、读 data\now_score.json 拿当前积分 → 生成自包含 HTML：
//    * 每支队一行：胜场 / 败场 / 净胜局 / 平局记录 四个输入框
//    * 实时校验（联赛总胜 == 总败、每队场次不超过赛程场数、净胜局与平局记录合计为 0）
//    * 一键：恢复原始值 / 全部置零 / 保存 now_score.json / 复制文本
//    * 也能反过来：把本地 now_score.json 拖进来回填（换电脑/改乱了可救）
//
//  用法:
//    ivlscore                                   读 data\stats.txt + data\now_score.json
//    ivlscore --data <stats> --scores <积分> --out <面板.html>
// ============================================================================

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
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

bool safeTeamName(const std::string& s) {
    if (s.empty()) return false;
    for (unsigned char c : s)
        if (!(std::isalnum(c) || c == '.' || c == '_' || c == '-')) return false;
    return true;
}

std::string escapeHtml(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        switch (ch) {
            case '&':  out += "&amp;"; break;
            case '<':  out += "&lt;"; break;
            case '>':  out += "&gt;"; break;
            case '"':  out += "&quot;"; break;
            case '\'': out += "&#39;"; break;
            default:   out += ch; break;
        }
    }
    return out;
}

// 从 JSON 文本里取 "team": [a, b, c, d]；取不到返回 false
bool parseScoreArray(const std::string& text, const std::string& team, int out[4]) {
    const std::string key = "\"" + team + "\"";
    std::size_t pos = text.find(key);
    while (pos != std::string::npos) {
        const std::size_t colon = text.find(':', pos + key.size());
        if (colon == std::string::npos) return false;
        const std::size_t open = text.find('[', colon);
        if (open == std::string::npos) return false;
        const std::size_t close = text.find(']', open);
        if (close == std::string::npos) return false;

        std::string body = text.substr(open + 1, close - open - 1);
        for (char& c : body)
            if (c == ',') c = ' ';
        const std::vector<std::string> toks = splitWhitespace(body);
        if (toks.size() == 4) {
            bool allNum = true;
            for (int i = 0; i < 4; ++i) {
                char* endp = nullptr;
                const long v = std::strtol(toks[i].c_str(), &endp, 10);
                if (endp == toks[i].c_str() || *endp != '\0') { allNum = false; break; }
                out[i] = static_cast<int>(v);
            }
            if (allNum) return true;
        }
        pos = text.find(key, pos + key.size());
    }
    return false;
}

struct Args {
    std::string data = "stats.txt";
    std::string scores = "now_score.json";
    std::string matches = "remaining_matches.txt";
    std::string out = "now_score_panel.html";
};

void printUsage() {
    std::cout <<
        "ivlscore — 生成编辑当前积分的网页面板（输出 now_score.json 供 ivlsim 使用）\n"
        "\n"
        "用法: ivlscore [选项]\n"
        "  --data <路径>     stats 数据文件（默认 data\\stats.txt，从中取队名）\n"
        "  --scores <路径>   现有积分文件（默认 data\\now_score.json，作为面板的初始值）\n"
        "  --matches <路径>  赛程文件（默认 data\\remaining_matches.txt，用于校验每队最多打几场）\n"
        "  --out <路径>      面板输出路径（默认 cpp\\out\\now_score_panel.html）\n"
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
        else if (a == "--scores") { const char* v = value("--scores"); if (!v) return false; args.scores = v; }
        else if (a == "--matches") { const char* v = value("--matches"); if (!v) return false; args.matches = v; }
        else if (a == "--out") { const char* v = value("--out"); if (!v) return false; args.out = v; }
        else if (a == "-h" || a == "--help") { printUsage(); exitCode = 0; return false; }
        else { std::cerr << "未知选项: " << a << "\n"; printUsage(); exitCode = 2; return false; }
    }
    return true;
}

// 面板主体：%TEAMS% / %SCORES% / %MAXGAMES% 由 C++ 注入。
// 素色配色（无渐变）：输入框浅灰底、聚焦描边、校验提示用低饱和橙/绿。
const char* kTemplate = R"HTML(<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>IVL 当前积分编辑</title>
<style>
    :root {
        --ink: #2f3336;
        --muted: #8b9298;
        --line: #dfe3e8;
        --panel: #ffffff;
        --page: #f4f5f7;
        --field: #fafbfc;
        --focus: #93a8c4;
        --ok: #2f7a4f;
        --warn: #a8602a;
        --bad: #a3413a;
    }
    * { margin: 0; padding: 0; box-sizing: border-box; }
    body {
        font-family: 'Segoe UI', 'Microsoft YaHei', system-ui, sans-serif;
        background: var(--page); color: var(--ink);
        padding: 28px 20px 44px; font-size: 15px;
    }
    .wrap { max-width: 1040px; margin: 0 auto; }
    h1 { font-size: 1.35em; font-weight: 600; }
    .sub { color: var(--muted); font-size: .92em; margin: 6px 0 20px; }
    .card {
        background: var(--panel); border: 1px solid var(--line);
        border-radius: 8px; padding: 18px 20px; margin-bottom: 16px;
    }
    .toolbar { display: flex; flex-wrap: wrap; gap: 10px; align-items: center; margin-bottom: 14px; }
    .grow { flex: 1; }
    button {
        font: inherit; font-size: .9em; padding: 7px 14px;
        border: 1px solid var(--line); border-radius: 6px;
        background: #fff; color: var(--ink); cursor: pointer;
    }
    button:hover { background: #f0f2f5; border-color: #c6ccd4; }
    button.primary { background: #41556e; border-color: #41556e; color: #fff; }
    button.primary:hover { background: #38495f; border-color: #38495f; }
    table { border-collapse: separate; border-spacing: 0; width: 100%; }
    th, td { text-align: center; padding: 7px 4px; }
    thead th {
        font-size: .82em; font-weight: 600; color: var(--ink);
        background: #eceef1; border-bottom: 1px solid var(--line);
    }
    thead th:first-child, tbody td:first-child {
        text-align: left; padding-left: 12px; width: 108px;
        position: sticky; left: 0; background: var(--panel);
    }
    tbody td:first-child { font-weight: 600; }
    tbody tr:nth-child(even) td { background: #fbfcfd; }
    tbody tr:nth-child(even) td:first-child { background: #fbfcfd; }
    tbody td { border-bottom: 1px solid #eef0f3; }
    input[type=number] {
        width: 74px; padding: 6px 8px; font: inherit; font-size: .92em;
        text-align: center; color: var(--ink); background: var(--field);
        border: 1px solid var(--line); border-radius: 5px;
    }
    input[type=number]:focus {
        outline: none; border-color: var(--focus);
        box-shadow: 0 0 0 2px rgba(147,168,196,.18); background: #fff;
    }
    input.bad { border-color: #d8b4b1; background: #fbf4f3; }
    .hint-unit { font-size: .8em; color: var(--muted); }
    .msg { border-radius: 6px; padding: 9px 12px; font-size: .9em; margin-bottom: 14px;
           border: 1px solid; line-height: 1.7; }
    .msg.ok { background: #f2f7f3; border-color: #cfe2d5; color: var(--ok); }
    .msg.warn { background: #fbf5ef; border-color: #ead9c7; color: var(--warn); }
    .msg.bad { background: #fbf3f2; border-color: #e6cbc7; color: var(--bad); }
    textarea {
        width: 100%; height: 240px; font-family: Consolas, 'Courier New', monospace;
        font-size: .88em; line-height: 1.5; padding: 10px 12px;
        border: 1px solid var(--line); border-radius: 6px; resize: vertical;
        background: #fcfcfd; color: #33383d;
    }
    h2 { font-size: 1em; font-weight: 600; margin-bottom: 10px; }
    .hint { color: var(--muted); font-size: .86em; line-height: 1.7; margin-top: 10px; }
    code { background: #eef0f3; padding: 1px 5px; border-radius: 3px; font-size: .92em; }
    .totals { color: var(--muted); font-size: .86em; margin-top: 10px; }
    label.file { display: inline-block; }
    input[type=file] { font: inherit; font-size: .85em; }
</style>
</head>
<body>
<div class="wrap">
    <h1>IVL 当前积分编辑</h1>
    <div class="sub">改完点"保存 now_score.json"，覆盖到 <code>%TARGET%</code>；ivlsim 下次运行就用这份积分</div>

    <div class="card">
        <div class="sub" style="margin:0 0 12px;">%UNKNOWNWARN%</div>
        <div id="msg"></div>
        <div class="toolbar">
            <button onclick="restoreOriginal()">恢复原始值</button>
            <button onclick="zeroAll()">全部置零</button>
            <div class="grow"></div>
            <label class="file">回填文件：<input type="file" id="picker" accept=".json,application/json"></label>
        </div>
        <table>
            <thead>
                <tr>
                    <th>队伍</th>
                    <th>胜场</th>
                    <th>败场</th>
                    <th>净胜局</th>
                    <th>平局记录</th>
                </tr>
            </thead>
            <tbody id="rows"></tbody>
        </table>
        <div class="totals" id="totals"></div>
        <div class="toolbar" style="margin:16px 0 0;">
            <button class="primary" onclick="saveFile()">保存 now_score.json</button>
            <button onclick="copyText()">复制文本</button>
        </div>
    </div>

    <div class="card">
        <h2>将写入 now_score.json 的内容</h2>
        <textarea id="preview" readonly></textarea>
        <div class="hint">
            每队一个 <code>[胜场, 败场, 净胜局, 平局记录]</code>（与 ivlsim / Python 版读写顺序一致）。<br>
            校验规则：所有队的胜场合计应等于败场合计；净胜局与平局记录的联赛合计都应为 0；
            每队场次不超过赛程里的 <b>%MAXGAMES%</b> 场。<br>
            想改回自动/命令行输入，把积分文件删掉或改名即可（ivlsim 会回落到全 0 并提示你输入）。
        </div>
    </div>
</div>

<script>
const TEAMS = %TEAMS%;
const ORIGINAL = %SCORES%;
const MAXGAMES = %MAXGAMES%;

let values = {};

function cloneOriginal() {
    const o = {};
    TEAMS.forEach((t, i) => { o[t] = ORIGINAL[i].slice(); });
    return o;
}

function buildRows() {
    const tb = document.getElementById('rows');
    tb.innerHTML = '';
    TEAMS.forEach(t => {
        const tr = document.createElement('tr');
        const th = document.createElement('td');
        th.textContent = t.toUpperCase();
        tr.appendChild(th);
        for (let c = 0; c < 4; c++) {
            const td = document.createElement('td');
            const inp = document.createElement('input');
            inp.type = 'number';
            inp.step = '1';
            inp.dataset.team = t;
            inp.dataset.col = String(c);
            inp.value = values[t][c];
            inp.oninput = () => {
                const n = parseInt(inp.value, 10);
                values[t][c] = isNaN(n) ? 0 : n;
                render();
            };
            td.appendChild(inp);
            tr.appendChild(td);
        }
        tb.appendChild(tr);
    });
}

function render() {
    // 同步输入框回显（用户直接输入时不做强制覆盖，只标红异常）
    document.querySelectorAll('#rows input').forEach(inp => {
        const t = inp.dataset.team, c = Number(inp.dataset.col);
        if (String(values[t][c]) !== inp.value && document.activeElement !== inp) {
            inp.value = values[t][c];
        }
        const v = values[t][c];
        let bad = false;
        if (c === 0 || c === 1) bad = (v < 0 || v > MAXGAMES);
        if (c === 2) bad = (Math.abs(v) > 2 * MAXGAMES);
        if (c === 3) bad = (Math.abs(v) > 3 * MAXGAMES);
        inp.classList.toggle('bad', bad);
    });

    let wSum = 0, lSum = 0, nwSum = 0, dSum = 0;
    TEAMS.forEach(t => { wSum += values[t][0]; lSum += values[t][1]; nwSum += values[t][2]; dSum += values[t][3]; });
    document.getElementById('totals').textContent =
        '合计：胜场 ' + wSum + '，败场 ' + lSum + '，净胜局 ' + nwSum + '，平局记录 ' + dSum
        + '　（每队最多 ' + MAXGAMES + ' 场）';

    const problems = [];
    if (wSum !== lSum) problems.push('胜场合计(' + wSum + ')与败场合计(' + lSum + ')不相等——每次比赛必有一胜一负');
    if (nwSum !== 0) problems.push('净胜局合计为 ' + nwSum + '，理论上应为 0（优势必伴随等量劣势）');
    if (dSum !== 0) problems.push('平局记录合计为 ' + dSum + '，理论上应为 0（一方多一次平局必对应另一方少一次）');
    TEAMS.forEach(t => {
        const games = values[t][0] + values[t][1];
        if (games > MAXGAMES) problems.push(t.toUpperCase() + ' 打了 ' + games + ' 场，超过赛程里的 ' + MAXGAMES + ' 场');
        if (values[t][2] > 0 && values[t][0] === 0) problems.push(t.toUpperCase() + ' 净胜局为正但一场未胜，疑似填错');
        if (values[t][2] < 0 && values[t][1] === 0) problems.push(t.toUpperCase() + ' 净胜局为负但一场未败，疑似填错');
    });

    const box = document.getElementById('msg');
    if (problems.length === 0) {
        box.className = 'msg ok';
        box.textContent = '✓ 数据自洽：总胜 = 总败，净胜局与平局记录合计都是 0，各队场次都在 ' + MAXGAMES + ' 场以内。';
    } else if (problems.length <= 3) {
        box.className = 'msg warn';
        box.textContent = '⚠ ' + problems.join('；');
    } else {
        box.className = 'msg bad';
        box.textContent = '⚠ ' + problems.slice(0, 3).join('；') + '；等共 ' + problems.length + ' 处待确认。';
    }

    renderPreview();
    history.replaceState(null, '', '#' + encodeURIComponent(JSON.stringify(values)));
}

function renderPreview() {
    const lines = ['{'];
    TEAMS.forEach((t, i) => {
        const v = values[t];
        lines.push('  "' + t + '": [');
        lines.push('    ' + v[0] + ',');
        lines.push('    ' + v[1] + ',');
        lines.push('    ' + v[2] + ',');
        lines.push('    ' + v[3]);
        lines.push('  ]' + (i === TEAMS.length - 1 ? '' : ','));
    });
    lines.push('}');
    document.getElementById('preview').value = lines.join('\n');
}

function restoreOriginal() { values = cloneOriginal(); buildRows(); render(); }

function zeroAll() {
    TEAMS.forEach(t => { values[t] = [0, 0, 0, 0]; });
    buildRows();
    render();
}

function applyHash() {
    if (location.hash.length <= 1) return false;
    try {
        const obj = JSON.parse(decodeURIComponent(location.hash.slice(1)));
        let hit = 0;
        TEAMS.forEach(t => {
            if (Array.isArray(obj[t]) && obj[t].length === 4) { values[t] = obj[t].map(Number); hit++; }
        });
        return hit > 0;
    } catch (e) {
        return false;
    }
}

function saveFile() {
    const blob = new Blob([document.getElementById('preview').value + '\n'],
                          { type: 'application/json;charset=utf-8' });
    const a = document.createElement('a');
    a.href = URL.createObjectURL(blob);
    a.download = 'now_score.json';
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
    box.textContent = ok ? '✓ 已复制到剪贴板，粘进 now_score.json 即可。'
                         : '浏览器不允许自动复制，请手动全选上面的文本框复制。';
}

// 把本地 now_score.json 拖/选进来回填（换电脑、改乱了可以救）
document.getElementById('picker').addEventListener('change', ev => {
    const f = ev.target.files[0];
    if (!f) return;
    const fr = new FileReader();
    fr.onload = () => {
        try {
            const obj = JSON.parse(fr.result);
            let hit = 0;
            TEAMS.forEach(t => {
                if (Array.isArray(obj[t]) && obj[t].length === 4) { values[t] = obj[t].map(Number); hit++; }
            });
            const box = document.getElementById('msg');
            if (hit === 0) {
                box.className = 'msg bad';
                box.textContent = '⚠ 这个文件里没有识别到任何队伍（队名要和 stats.txt 一致）';
            } else {
                buildRows();
                render();
                const box2 = document.getElementById('msg');
                box2.className = hit === TEAMS.length ? 'msg ok' : 'msg warn';
                box2.textContent = '已从 ' + f.name + ' 回填 ' + hit + ' / ' + TEAMS.length + ' 支队'
                    + (hit === TEAMS.length ? '。' : '，缺失的队保持原值。');
            }
        } catch (e) {
            const box = document.getElementById('msg');
            box.className = 'msg bad';
            box.textContent = '⚠ 不是合法 JSON：' + e.message;
        }
    };
    fr.readAsText(f, 'utf-8');
});

values = cloneOriginal();
if (applyHash()) { /* 网址里带着上次的编辑 */ }
buildRows();
render();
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
        teams.push_back(toLowerAscii(parts[0]));
    }
    if (teams.empty()) {
        std::cerr << "错误: 从 " << dataPath << " 没读到任何队伍\n";
        return 1;
    }

    // 2) 现有积分（读不到就全 0）
    const std::string scoresPath = resolveDataFile(args.scores);
    std::string scoreText;
    {
        std::ifstream sin(scoresPath, std::ios::binary);
        if (sin) {
            std::ostringstream ss;
            ss << sin.rdbuf();
            scoreText = ss.str();
        }
    }
    std::vector<std::array<int, 4>> scores(teams.size(), {0, 0, 0, 0});
    int loaded = 0;
    for (std::size_t i = 0; i < teams.size(); ++i) {
        int v[4] = {0, 0, 0, 0};
        if (!scoreText.empty() && parseScoreArray(scoreText, teams[i], v)) {
            for (int c = 0; c < 4; ++c) scores[i][c] = v[c];
            ++loaded;
        }
    }

    // 积分文件里出现但 stats.txt 里没有的队名（某队改过名，两边用了新旧两个名字）：
    // 这种情况面板认不出来，白名单外的那份积分会被忽略，必须显式提示否则很迷惑。
    std::vector<std::string> unknownTeams;
    {
        int depth = 0;
        bool inStr = false, esc = false;
        std::string cur;
        for (std::size_t i = 0; i < scoreText.size(); ++i) {
            const char ch = scoreText[i];
            if (inStr) {
                if (esc) {
                    esc = false;
                    cur += ch;
                } else if (ch == '\\') {
                    esc = true;
                } else if (ch == '"') {
                    inStr = false;
                    if (depth == 1) {
                        std::size_t j = i + 1;
                        while (j < scoreText.size() &&
                               static_cast<unsigned char>(scoreText[j]) <= ' ') {
                            ++j;
                        }
                        if (j < scoreText.size() && scoreText[j] == ':') {
                            const std::string keyLower = toLowerAscii(cur);
                            bool known = false;
                            for (const std::string& t : teams) {
                                if (t == keyLower) { known = true; break; }
                            }
                            if (!known && !cur.empty() &&
                                std::find(unknownTeams.begin(), unknownTeams.end(), cur) == unknownTeams.end()) {
                                unknownTeams.push_back(cur);
                            }
                        }
                    }
                } else {
                    cur += ch;
                }
            } else if (ch == '"') {
                inStr = true;
                cur.clear();
            } else if (ch == '{' || ch == '[') {
                ++depth;
            } else if (ch == '}' || ch == ']') {
                --depth;
            }
        }
    }

    // 3) 赛程场数上限（每队最多打几场 = 已打场次 + 剩余赛程场次）——用于校验
    int maxGames = 2 * (static_cast<int>(teams.size()) - 1);
    {
        std::vector<int> perTeamRem(teams.size(), 0);
        const std::string matchesPath = resolveDataFile(args.matches);
        std::ifstream minp(matchesPath, std::ios::binary);
        if (minp) {
            std::string ml;
            while (std::getline(minp, ml)) {
                stripBom(ml);
                ml = trim(ml);
                if (ml.empty() || ml[0] == '#') continue;
                const std::vector<std::string> parts = splitWhitespace(ml);
                if (parts.size() < 2) continue;
                const std::string t1 = toLowerAscii(parts[0]);
                const std::string t2 = toLowerAscii(parts[1]);
                for (std::size_t k = 0; k < teams.size(); ++k) {
                    if (teams[k] == t1) perTeamRem[k]++;
                    if (teams[k] == t2) perTeamRem[k]++;
                }
            }
        }
        int maxTotal = 0;
        for (std::size_t k = 0; k < teams.size(); ++k) {
            const int played = scores[k][0] + scores[k][1];
            maxTotal = std::max(maxTotal, played + perTeamRem[k]);
        }
        if (maxTotal > 0) maxGames = maxTotal;
    }

    // 4) 注入模板
    std::ostringstream jsTeams, jsScores;
    jsTeams << "[";
    for (std::size_t i = 0; i < teams.size(); ++i)
        jsTeams << (i ? ", " : "") << "\"" << (safeTeamName(teams[i]) ? teams[i] : std::string("team") + std::to_string(i)) << "\"";
    jsTeams << "]";

    jsScores << "[";
    for (std::size_t i = 0; i < scores.size(); ++i) {
        jsScores << (i ? ", " : "") << "[" << scores[i][0] << ", " << scores[i][1] << ", "
                 << scores[i][2] << ", " << scores[i][3] << "]";
    }
    jsScores << "]";

    std::string html = kTemplate;
    auto replaceAll = [](std::string& s, const std::string& from, const std::string& to) {
        std::size_t pos = 0;
        while ((pos = s.find(from, pos)) != std::string::npos) {
            s.replace(pos, from.size(), to);
            pos += to.size();
        }
    };
    replaceAll(html, "%TEAMS%", jsTeams.str());
    replaceAll(html, "%SCORES%", jsScores.str());
    replaceAll(html, "%MAXGAMES%", std::to_string(maxGames));

    std::string unknownWarn;
    if (!unknownTeams.empty()) {
        unknownWarn = "⚠ 积分文件里有 " + std::to_string(unknownTeams.size())
                    + " 个队名不在 stats.txt 中，已忽略：";
        for (std::size_t i = 0; i < unknownTeams.size(); ++i)
            unknownWarn += (i ? "、" : "") + unknownTeams[i];
        unknownWarn += "。请确认队名是否已改名（改名单或改 stats.txt 保持两边一致）。";
    }
    replaceAll(html, "%UNKNOWNWARN%", escapeHtml(unknownWarn));
    replaceAll(html, "%TARGET%", escapeHtml(absolutePath(scoresPath)));

    args.out = resolveOutPath(args.out);
    std::ofstream out(args.out, std::ios::binary);
    if (!out) {
        std::cerr << "错误: 无法写入 " << args.out << "\n";
        return 1;
    }
    out << html;
    out.close();

    std::cout << "积分面板已生成: " << absolutePath(args.out) << "\n"
              << "  队伍: " << teams.size() << " 支（来自 " << dataPath << "）\n"
              << "  已载入积分: " << loaded << "/" << teams.size()
              << "（来自 " << scoresPath << "）\n";
    if (!unknownTeams.empty()) {
        std::cout << "  警告: 积分文件里这些队名不在 stats.txt 中，已忽略:";
        for (const std::string& t : unknownTeams) std::cout << " " << t;
        std::cout << "\n";
    }
    std::cout << "  每队最多场次: " << maxGames << "（按 " << args.matches << " 统计）\n"
              << "  用浏览器打开它，改好后点\"保存 now_score.json\"，覆盖到:\n"
              << "    " << absolutePath(scoresPath) << "\n";
    return 0;
}
