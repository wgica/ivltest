// ============================================================================
//  ivlsim — IVL 联赛排名预测（ivltest/ivl_merged.py 的 C++ 重写版）
//
//  语义、输入文件、命令行参数、输出产物全部与 Python 版对齐：
//    get_prob / sim_round / sim_bo3 / 抽样排名 / format_prob / HTML 报告 / 控制台摘要
//
//  相对 Python 版的增强：
//    * 多线程：模拟任务按块分发给 worker，各线程局部累加后归并（默认吃满核心）
//    * 自校验：--selftest 覆盖概率归一、累积分布、可复现性、统计收敛、赛程校验
//    * 交互向导：双击 exe 也能把没给的参数问出来，设置记住下次沿用
//    * 零依赖：概率公式与 HTML 报告全部手写，不需要 numpy/numba/任何第三方库
//    * 赛程来自 data\remaining_matches.txt（由 cpp\build\ivltable.exe 生成），代码里不再写死对局
// ============================================================================

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <conio.h>
#  include <tlhelp32.h>
#else
#  include <unistd.h>
#endif

namespace ivl {

// ---------------------------------------------------------------------------
// 常量：矩阵维度按联赛固定 10 队；队名/统计不写死，运行时从 stats.txt 读
// ---------------------------------------------------------------------------
constexpr int kTeams       = 10;
constexpr int kNb          = 2;    // 大场胜负
constexpr int kRounds      = 5;    // 净胜局（下标 0..4 对应 -2..+2）
constexpr int kDetails     = 7;    // 平局记录（下标 0..6 对应 -3..+3）
constexpr int kDetailCount = kNb * kRounds * kDetails;   // 70

const double kFactorials[6] = {1.0, 1.0, 2.0, 6.0, 24.0, 120.0};
const int kDiffs[14] = {-10, -7, -5, -4, -3, -2, 0, 0, 2, 3, 4, 5, 7, 10};
const int kRoundScores[5][2] = {{0, 5}, {1, 3}, {2, 2}, {3, 1}, {5, 0}};
const int kRoundTotals[14][2] = {{0, 10}, {1, 8}, {2, 7}, {2, 6}, {3, 6}, {3, 5},
                                 {4, 4}, {5, 5}, {5, 3}, {6, 3}, {6, 2}, {7, 2},
                                 {8, 1}, {10, 0}};

using MatchResult = double[kNb][kRounds][kDetails];
using ResultTable = MatchResult[kTeams][kTeams];
using CumTable    = double[kTeams][kTeams][kDetailCount];
using MatchList   = std::vector<std::pair<int, int>>;
using ScoreArray  = int[kTeams][4];
using RankMatrix  = std::int64_t[kTeams][kTeams];
using ReachTable  = bool[kTeams][kTeams];     // [队][名次(0-based)] 是否结构可达

// 「队伍平均得分」表的列数：前 12 列场均，中 12 列同口径得失比，后 12 列场均净胜分（stats.txt 每行 36 个数）
constexpr int kStatCols  = 12;               // 每套视图的列数（表头、热力色分组都按它）
constexpr int kStatCells = 36;               // stats.txt 每行真正保留的数值个数（12 场均 + 12 得失比 + 12 场均净胜分）

constexpr int kChunk = 4096;        // 每个模拟任务块的大小（影响可复现粒度）
constexpr std::size_t kReachStateCap = 2000000;  // 可达性枚举的胜场向量上限（超了就保守跳过）
const char* const kDefaultData = "stats.txt";
const char* const kDefaultMatches = "remaining_matches.txt";
const char* const kDefaultScore = "now_score.json";
const char* const kDefaultReport = "ivl_prediction_report.html";

// ---------------------------------------------------------------------------
// 模拟次数档位。C++ 版比 Python 版多开放 1 亿 / 10 亿（本机 1B 约 2 分钟；
// Python 版跑 1B 要几小时，所以那边不加）。概率格子里 "3次/1B" 用的是 shortLabel。
// ---------------------------------------------------------------------------
struct SimChoice {
    std::int64_t count;
    const char* cnLabel;      // 10万 / 100万 / 1000万 / 1亿 / 10亿
    const char* shortLabel;   // 100k / 1M / 10M / 100M / 1B
    const char* suffix;       // 默认报告名后缀（只在文件名还是默认名时才跟着换）
    const char* timeHint;     // 向导里的耗时提示（本机 32 线程实测）
};

const SimChoice kSimChoices[] = {
    {100000,     "10万",   "100k", "",      "约0.02秒"},
    {1000000,    "100万",  "1M",   "_1M",   "约0.2秒"},
    {10000000,   "1000万", "10M",  "_10M",  "约2秒"},
    {100000000,  "1亿",    "100M", "_100M", "约25秒"},
    {1000000000, "10亿",   "1B",   "_1B",   "约4分钟"},
};
constexpr int kSimChoiceCount = static_cast<int>(sizeof(kSimChoices) / sizeof(kSimChoices[0]));

const SimChoice* findSimChoice(std::int64_t sim) {
    for (const SimChoice& c : kSimChoices)
        if (c.count == sim) return &c;
    return nullptr;
}

bool isSupportedSim(std::int64_t sim) { return findSimChoice(sim) != nullptr; }

std::string simLabelOf(std::int64_t sim) {
    const SimChoice* c = findSimChoice(sim);
    return c ? c->cnLabel : std::to_string(sim);
}

std::string simShortLabel(std::int64_t sim) {
    const SimChoice* c = findSimChoice(sim);
    return c ? c->shortLabel : std::to_string(sim);
}

std::string simChoicesHelp() {
    std::ostringstream os;
    for (int i = 0; i < kSimChoiceCount; ++i) {
        if (i) os << " / ";
        os << kSimChoices[i].count;
    }
    return os.str();
}

// ---------------------------------------------------------------------------
// 小工具
// ---------------------------------------------------------------------------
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

std::string upper(const std::string& s) {
    std::string r = s;
    for (char& c : r)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return r;
}

// 去掉 UTF-8 BOM（记事本写出的文件常见）
void stripBom(std::string& s) {
    if (s.size() >= 3 && static_cast<unsigned char>(s[0]) == 0xEF &&
        static_cast<unsigned char>(s[1]) == 0xBB && static_cast<unsigned char>(s[2]) == 0xBF) {
        s.erase(0, 3);
    }
}

std::vector<std::string> splitWhitespace(const std::string& s) {
    std::vector<std::string> out;
    std::istringstream iss(s);
    std::string tok;
    while (iss >> tok) out.push_back(tok);
    return out;
}

bool fileExists(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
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
// 数据/产物目录解析
//   共享数据住 data\（stats.txt / remaining_matches.txt / now_score.json）。
//   查找顺序：当前目录 → 当前目录\data → exe 目录及其各级父目录（每级先看裸名，
//   再看 data\）。这样在仓库根、cpp\、cpp\build\ 里跑都能找到同一份数据。
//   产物（面板 HTML / 报告）默认落 cpp\out\，不再撒在当前目录。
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

// data\ 目录定位（文件还不存在时决定写到哪儿）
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

// 数据文件：找现存的那份；都不存在时按 data\ 落位（免得新文件撒在当前目录）
std::string resolveDataFile(const std::string& rel) {
    if (rel.empty() || isAbsolutePath(rel)) return rel;
    const std::string found = findUpwards(rel);
    if (fileExists(found)) return found;
    if (rel.find('\\') != std::string::npos || rel.find('/') != std::string::npos) return rel;
    const std::string dir = findDataDir();
    return dir.empty() ? rel : joinPath(dir, rel);
}

// 产物目录：exe 在 build 里时用同级 out（即 cpp/out），否则用 exe 目录下的 out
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

// 裸文件名 → out\ 下；带路径或绝对路径的按用户说的算（父目录不存在就顺手建出来）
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

// 给人类看的绝对路径（打印 + 面板里提示"保存到哪儿"用）
std::string absolutePath(const std::string& p) {
    if (p.empty() || isAbsolutePath(p)) return p;
#ifdef _WIN32
    char buf[MAX_PATH];
    const DWORD n = GetFullPathNameA(p.c_str(), MAX_PATH, buf, nullptr);
    if (n > 0 && n < MAX_PATH) return std::string(buf, n);
#endif
    return p;
}

// stdout 用 UTF-8 输出中文（cmd 默认 GBK 会乱码）
void enableUtf8Console() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
}

bool stdinIsConsole() {
#ifdef _WIN32
    DWORD mode = 0;
    return GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode) != 0;
#else
    return isatty(0) != 0;
#endif
}

bool consoleWindowVisible() {
#ifdef _WIN32
    const HWND hwnd = GetConsoleWindow();
    if (hwnd == nullptr) return false;
    HMODULE hUser32 = GetModuleHandleA("user32.dll");
    if (!hUser32) hUser32 = LoadLibraryA("user32.dll");
    if (!hUser32) return false;
    using IsWindowVisibleFn = BOOL (WINAPI*)(HWND);
    auto fn = reinterpret_cast<IsWindowVisibleFn>(
        reinterpret_cast<void*>(GetProcAddress(hUser32, "IsWindowVisible")));
    return fn != nullptr && fn(hwnd) != 0;
#else
    return stdinIsConsole();
#endif
}

// 父进程是 explorer.exe / cmd.exe —— 双击或从命令行启动的特征（决定跑完是否等按键）
bool launchedFromShell() {
#ifdef _WIN32
    const DWORD myPid = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    DWORD parentPid = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == myPid) { parentPid = pe.th32ParentProcessID; break; }
        } while (Process32NextW(snap, &pe));
    }

    bool fromShell = false;
    if (parentPid != 0) {
        PROCESSENTRY32W pp{};
        pp.dwSize = sizeof(pp);
        if (Process32FirstW(snap, &pp)) {
            do {
                if (pp.th32ProcessID == parentPid) {
                    fromShell = (_wcsicmp(pp.szExeFile, L"explorer.exe") == 0 ||
                                 _wcsicmp(pp.szExeFile, L"cmd.exe") == 0);
                    break;
                }
            } while (Process32NextW(snap, &pp));
        }
    }
    CloseHandle(snap);
    return fromShell;
#else
    return false;
#endif
}

void waitForKeypress() {
    if (!stdinIsConsole()) {          // 重定向/脚本调用时没人按键，直接跳过
        std::cout << "\n";
        return;
    }
    std::cout << "\n按任意键关闭窗口 ..." << std::flush;
#ifdef _WIN32
    while (_kbhit()) _getch();
    _getch();
#else
    std::getchar();
#endif
    std::cout << "\n";
}

// ---------------------------------------------------------------------------
// 联赛数据（stats.txt 是唯一权威：队名、队数、统计都从它来）
// ---------------------------------------------------------------------------
struct League {
    std::vector<std::string> names;
    std::vector<std::array<double, 6>> stats;
    // stats.txt 每行的 36 个数字原样保留（报告里的「队伍平均得分」表要用）：
    //   [0..11]  场均：G1S G2S G3S AVGS | G1H G2H G3H AVGH | G1 G2 G3 AVG
    //   [12..23] 同口径的得失比（总得分 ÷ 总失分，由 tools/update_stats.mjs 写入）
    //   [24..35] 同口径的场均净胜分（(总得分 − 总失分) ÷ 半场数，由 tools/update_stats.mjs 写入）
    // 老文件只有 12 或 24 个数字时缺失列按 0 处理，报告会显示 "--"。
    std::vector<std::array<double, kStatCells>> full;
    bool hasNet = false;
    int count() const { return static_cast<int>(names.size()); }
    bool has(int i) const { return i >= 0 && i < count(); }
};

League loadLeague(const std::string& filepath) {
    League league;
    std::ifstream in(filepath, std::ios::binary);
    if (!in) return league;

    std::string line;
    while (std::getline(in, line)) {
        stripBom(line);
        line = trim(line);
        if (line.empty()) continue;
        const std::vector<std::string> parts = splitWhitespace(line);
        if (parts.size() < 8) continue;

        std::vector<double> nums;
        nums.reserve(parts.size() - 1);
        for (std::size_t i = 1; i < parts.size(); ++i)
            nums.push_back(std::strtod(parts[i].c_str(), nullptr));
        if (nums.size() < 7) continue;
        // Python: [nums[0], nums[1], nums[2], nums[4], nums[5], nums[6]]
        league.names.push_back(toLowerAscii(parts[0]));
        league.stats.push_back({nums[0], nums[1], nums[2], nums[4], nums[5], nums[6]});
        // 报告用的完整 36 列：文件里少于 36 个数值时补 0（模拟只用上面那 6 列，不受影响）
        if (nums.size() >= static_cast<std::size_t>(kStatCells)) league.hasNet = true;
        std::array<double, kStatCells> full{};
        for (std::size_t k = 0; k < full.size() && k < nums.size(); ++k) full[k] = nums[k];
        league.full.push_back(full);
    }
    return league;
}

const League* gLeague = nullptr;
int teamCount() { return gLeague ? gLeague->count() : 0; }
std::string teamName(int i) {
    return (gLeague && gLeague->has(i)) ? gLeague->names[static_cast<std::size_t>(i)] : std::string{};
}

int findTeam(const League& league, const std::string& name) {
    for (int i = 0; i < league.count(); ++i)
        if (league.names[static_cast<std::size_t>(i)] == name) return i;
    return -1;
}

MatchList allPossibleMatches(const League& league) {
    MatchList m;
    for (int i = 0; i < league.count(); ++i)
        for (int j = i + 1; j < league.count(); ++j) m.emplace_back(i, j);
    return m;
}

// ---- 赛程文件：要参与模拟的对局清单（唯一来源，代码里不再写死） ----------
struct MatchLoadReport {
    MatchList matches;
    std::vector<std::string> unknownTeams;
    std::vector<std::pair<std::string, std::string>> selfMatches;
    std::vector<std::pair<std::string, std::string>> duplicates;
    bool fileFound = false;
    bool fileKnown() const { return fileFound; }
};

MatchLoadReport loadMatchFile(const std::string& filepath, const League& league) {
    MatchLoadReport rep;
    std::ifstream in(filepath, std::ios::binary);
    if (!in) return rep;
    rep.fileFound = true;

    std::set<std::pair<int, int>> seen;
    std::string line;
    while (std::getline(in, line)) {
        stripBom(line);
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        const std::vector<std::string> parts = splitWhitespace(line);
        if (parts.size() < 2) continue;

        const std::string t1 = toLowerAscii(parts[0]);
        const std::string t2 = toLowerAscii(parts[1]);
        const int i = findTeam(league, t1);
        const int j = findTeam(league, t2);

        if (i < 0 || j < 0) { rep.unknownTeams.push_back((i < 0) ? t1 : t2); continue; }
        if (i == j) { rep.selfMatches.emplace_back(t1, t2); continue; }

        // 去重按"有序对"：`act gr` 与 `gr act` 是两场不同的比赛，都要模拟
        // （BO3 模型本身对称，两场分布相同，但各自独立抽样、各记一次胜负）。
        // 查表下标则归一化成 i<j —— resall 只填了上三角那一半。
        const std::pair<int, int> dedupKey = (i < j) ? std::make_pair(i, j) : std::make_pair(j, i);
        const bool repeated = !seen.insert(std::make_pair(i, j)).second;
        if (repeated) { rep.duplicates.emplace_back(t1, t2); continue; }
        rep.matches.push_back(dedupKey);
    }
    return rep;
}

// ---------------------------------------------------------------------------
// RNG：SplitMix64 播种 + xoshiro256**；每个 worker 独立流，同参结果可复现
// ---------------------------------------------------------------------------
struct Rng {
    std::uint64_t s[4];

    static std::uint64_t splitmix64(std::uint64_t& x) {
        std::uint64_t z = (x += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }

    explicit Rng(std::uint64_t seed) {
        std::uint64_t x = seed ? seed : 0x2545F4914F6CDD1Dull;
        for (int i = 0; i < 4; ++i) s[i] = splitmix64(x);
    }

    static std::uint64_t rotl(std::uint64_t x, int k) { return (x << k) | (x >> (64 - k)); }

    // 官方 xoshiro256** 递推（Blackman & Vigna, 2018）。
    // 注意：这里必须照抄官方形式，之前自创的变体导致状态退化成极短周期。
    std::uint64_t next() {
        const std::uint64_t result = rotl(s[1] * 5, 7) * 9;
        const std::uint64_t t = s[1] << 17;
        s[2] ^= s[0];
        s[3] ^= s[1];
        s[1] ^= s[2];
        s[0] ^= s[3];
        s[2] ^= t;
        s[3] = rotl(s[3], 45);
        return result;
    }

    double uniform() { return static_cast<double>(next() >> 11) * (1.0 / 9007199254740992.0); }
};

// ---------------------------------------------------------------------------
// 模型：get_prob（单局比分）→ sim_round（14 种小分）→ sim_bo3（70 维大场分布）
// ---------------------------------------------------------------------------
void getProb(double mA, double mB, double out[5]) {
    double raw[5];
    double sRaw = 0.0;
    for (int i = 0; i < 5; ++i) {
        const int pA = kRoundScores[i][0];
        const int pB = kRoundScores[i][1];
        const double a = (mA == 0.0) ? (pA == 0 ? 1.0 : 0.0)
                                     : std::pow(mA, pA) * std::exp(-mA) / kFactorials[pA];
        const double b = (mB == 0.0) ? (pB == 0 ? 1.0 : 0.0)
                                     : std::pow(mB, pB) * std::exp(-mB) / kFactorials[pB];
        raw[i] = a * b;
        sRaw += raw[i];
    }
    if (sRaw > 0.0) {
        for (int i = 0; i < 5; ++i) out[i] = raw[i] / sRaw;
    } else {
        for (int i = 0; i < 5; ++i) out[i] = 0.2;   // Python 里是 0.2
    }
}

void simRound(const double p1[5], const double p2[5], double out[14]) {
    out[0]  = p1[0] * p2[0];
    out[1]  = p1[0] * p2[1] + p1[1] * p2[0];
    out[2]  = p1[0] * p2[2] + p1[2] * p2[0];
    out[3]  = p1[1] * p2[1];
    out[4]  = p1[0] * p2[3] + p1[3] * p2[0];
    out[5]  = p1[1] * p2[2] + p1[2] * p2[1];
    out[6]  = p1[1] * p2[3] + p1[2] * p2[2] + p1[3] * p2[1];
    out[7]  = p1[0] * p2[4] + p1[4] * p2[0];
    out[8]  = p1[2] * p2[3] + p1[3] * p2[2];
    out[9]  = p1[1] * p2[4] + p1[4] * p2[1];
    out[10] = p1[3] * p2[3];
    out[11] = p1[2] * p2[4] + p1[4] * p2[2];
    out[12] = p1[3] * p2[4] + p1[4] * p2[3];
    out[13] = p1[4] * p2[4];
}

void simBo3(const double statA[6], const double statB[6], MatchResult& res) {
    std::memset(res, 0, sizeof(MatchResult));

    double pg[3][14];
    for (int r = 1; r <= 3; ++r) {
        const double sA = statA[r - 1], hA = statA[r + 2];
        const double sB = statB[r - 1], hB = statB[r + 2];
        double pa[5], pb[5];
        getProb(sA, hB, pa);
        getProb(hA, sB, pb);
        simRound(pa, pb, pg[r - 1]);
    }

    struct St2 { int sd; int nw; int dc; double p; };
    std::vector<St2> st2;
    st2.reserve(14 * 14);

    for (int i = 0; i < 14; ++i) {
        if (pg[0][i] == 0.0) continue;
        const int d1  = kDiffs[i];
        const int nw1 = (d1 > 0) ? 1 : (d1 < 0 ? -1 : 0);
        const int dc1 = (d1 == 0) ? 1 : 0;
        for (int j = 0; j < 14; ++j) {
            if (pg[1][j] == 0.0) continue;
            const int d2  = kDiffs[j];
            const int nw2 = nw1 + ((d2 > 0) ? 1 : (d2 < 0 ? -1 : 0));
            const int dc2 = dc1 + ((d2 == 0) ? 1 : 0);
            const double pCurr = pg[0][i] * pg[1][j];

            if (nw2 == 2) {
                res[1][4][3] += pCurr;            // 2:0 提前结束
            } else if (nw2 == -2) {
                res[0][0][3] += pCurr;
            } else {
                st2.push_back({d1 + d2, nw2, dc2, pCurr});
            }
        }
    }

    for (const St2& st : st2) {
        for (int k = 0; k < 14; ++k) {
            if (pg[2][k] == 0.0) continue;
            const int d3 = kDiffs[k];
            const int finalSd = st.sd + d3;
            const int finalNw = st.nw + ((d3 > 0) ? 1 : (d3 < 0 ? -1 : 0));
            const int finalDc = st.dc + ((d3 == 0) ? 1 : 0);
            const double finalP = st.p * pg[2][k];

            if (finalNw > 0) {
                res[1][finalNw + 2][-finalDc + 3] += finalP;
            } else if (finalNw < 0) {
                res[0][finalNw + 2][finalDc + 3] += finalP;
            } else if (finalSd > 0) {
                res[1][2][-finalDc + 3] += finalP;
            } else if (finalSd < 0) {
                res[0][2][finalDc + 3] += finalP;
            } else {
                res[1][2][-finalDc + 3] += finalP / 2;
                res[0][2][finalDc + 3] += finalP / 2;
            }
        }
    }
}

// 摊平成前缀和：热点里一次比较即可抽样（若传入 i > j，对称映射上三角 res[j][i]，杜绝读到全零下三角）
void flattenCumulative(const ResultTable& res, const MatchList& matches, CumTable out) {
    for (const auto& m : matches) {
        const int i = m.first, j = m.second;
        int idx = 0;
        double acc = 0.0;
        if (i <= j) {
            for (int a = 0; a < kNb; ++a)
                for (int b = 0; b < kRounds; ++b)
                    for (int c = 0; c < kDetails; ++c) {
                        acc += res[i][j][a][b][c];
                        out[i][j][idx++] = acc;
                    }
        } else {
            for (int a = 0; a < kNb; ++a)
                for (int b = 0; b < kRounds; ++b)
                    for (int c = 0; c < kDetails; ++c) {
                        acc += res[j][i][1 - a][(kRounds - 1) - b][(kDetails - 1) - c];
                        out[i][j][idx++] = acc;
                    }
        }
    }
}

// 压缩掉 60 个零概率槽（保持原下标顺序），消除热点扫描、整数除模与浮点尾差越界
struct CompactMatch {
    int i = 0;
    int j = 0;
    int n = 0;
    double cdf[16]{};
    std::int8_t winner[16]{};
    std::int8_t nw[16]{};
    std::int8_t dc[16]{};
};

std::vector<CompactMatch> buildCompactMatches(const CumTable cum, const MatchList& matches) {
    std::vector<CompactMatch> out;
    out.reserve(matches.size());
    for (const auto& m : matches) {
        CompactMatch cm;
        cm.i = m.first;
        cm.j = m.second;
        const double* c = cum[cm.i][cm.j];
        for (int idx = 0; idx < kDetailCount; ++idx) {
            const bool nonzero = (idx == 0) ? (c[0] > 0.0) : (c[idx] > c[idx - 1]);
            if (!nonzero) continue;
            if (cm.n >= 16) break;
            cm.cdf[cm.n]    = c[idx];
            cm.winner[cm.n] = static_cast<std::int8_t>(idx / (kRounds * kDetails));
            cm.nw[cm.n]     = static_cast<std::int8_t>(((idx % (kRounds * kDetails)) / kDetails) - 2);
            cm.dc[cm.n]     = static_cast<std::int8_t>((idx % kDetails) - 3);
            ++cm.n;
        }
        if (cm.n == 0) {
            cm.n = 1;
            cm.cdf[0] = 2.0;
        } else {
            // 末项设为 2.0 哨兵：消除浮点累加误差导致 r >= acc 时越界，同时省去循环边界检查
            cm.cdf[cm.n - 1] = 2.0;
        }
        out.push_back(cm);
    }
    return out;
}

// ---------------------------------------------------------------------------
// 热点：一次模拟（紧凑查表 + int64 排序键 + 直接原地累加）
// ---------------------------------------------------------------------------
inline void oneTestCompact(const CompactMatch* matches,
                           int nMatches,
                           const ScoreArray nowScore,
                           Rng& rng,
                           RankMatrix rankTable,
                           std::int64_t& winnerSum2,
                           std::int64_t& aSum2,
                           std::int64_t& bSum2)
{
    int score[kTeams][4];
    std::memcpy(score, nowScore, sizeof(score));

    for (int m = 0; m < nMatches; ++m) {
        const CompactMatch& cm = matches[m];
        const double r = rng.uniform();
        int k = 0;
        while (r >= cm.cdf[k]) ++k;

        const int i = cm.i;
        const int j = cm.j;
        const int winner = cm.winner[k];
        const int nw     = cm.nw[k];
        const int dc     = cm.dc[k];

        if (winner == 1) {
            score[i][0] += 1;
            score[j][1] += 1;
        } else {
            score[i][1] += 1;
            score[j][0] += 1;
        }
        score[i][2] += nw;
        score[j][2] -= nw;
        score[i][3] += dc;
        score[j][3] -= dc;
    }

    // 排序键：放大权值用 int64 计算，消除 float 强转且杜绝净平局差 >= 100 时的串位
    std::int64_t key[kTeams];
    for (int t = 0; t < kTeams; ++t) {
        key[t] = -static_cast<std::int64_t>(score[t][0]) * 1000000LL
                 - static_cast<std::int64_t>(score[t][2]) * 1000LL
                 - static_cast<std::int64_t>(score[t][3]);
    }

    int idx[kTeams];
    for (int t = 0; t < kTeams; ++t) idx[t] = t;
    for (int a = 1; a < kTeams; ++a) {          // 插入排序：n=10
        const int cur = idx[a];
        const std::int64_t kv = key[cur];
        int b = a - 1;
        while (b >= 0 && key[idx[b]] > kv) { idx[b + 1] = idx[b]; --b; }
        idx[b + 1] = cur;
    }

    for (int p = 0; p < kTeams; ++p) rankTable[idx[p]][p] += 1;
    winnerSum2 += static_cast<std::int64_t>(score[idx[3]][0]) + score[idx[4]][0];
    aSum2      += static_cast<std::int64_t>(score[idx[5]][0]) + score[idx[6]][0];
    bSum2      += static_cast<std::int64_t>(score[idx[7]][0]) + score[idx[8]][0];
}

// ---------------------------------------------------------------------------
// 模拟主体：两阶段累加
// ---------------------------------------------------------------------------
struct SimOutput {
    RankMatrix rankTable{};
    double winnerLine = 0.0;
    double playoffALine = 0.0;
    double playoffBLine = 0.0;
};

// 无剩余比赛时的确定性排名（对应 numpy.lexsort((-平局记录, -净胜局, -胜场))）
void deterministicRanks(const ScoreArray nowScore, int* rankOut) {
    std::int64_t key[kTeams];
    for (int t = 0; t < kTeams; ++t) {
        key[t] = -static_cast<std::int64_t>(nowScore[t][0]) * 1000000LL
                 - static_cast<std::int64_t>(nowScore[t][2]) * 1000LL
                 - static_cast<std::int64_t>(nowScore[t][3]);
    }
    int idx[kTeams];
    for (int t = 0; t < kTeams; ++t) idx[t] = t;
    for (int a = 1; a < kTeams; ++a) {
        const int cur = idx[a];
        const std::int64_t kv = key[cur];
        int b = a - 1;
        while (b >= 0 && key[idx[b]] > kv) { idx[b + 1] = idx[b]; --b; }
        idx[b + 1] = cur;
    }
    for (int p = 0; p < kTeams; ++p) rankOut[p] = idx[p];
}

// ---------------------------------------------------------------------------
// 结构可达性：哪些名次在剩余赛程里是数学上根本达不到的
//   分三层联合判定（严格保守：只把数学上绝对不可能的标成「不可能」，绝不误杀可达格）：
//   * 层次 1：胜场向量 DP + 每场 BO3 合法 (nw, dc) 的精确上下界，收紧同胜场小分比较
//   * 层次 2：对「主模拟未命中但层次 1 认为可达」的灰区格，枚举同胜场内部交手的零和耦合
//   * 层次 3：当状态数超过 200 万上限（如赛季初）时，退化为 57 节点 Dinic 最大流 + 小分界兜底
// ---------------------------------------------------------------------------
enum class ReachMode {
    None,
    Exact,
    WinTieBounds,
    MaxFlowBounds
};

struct ReachResult {
    ReachTable reach{};          // [队][名次 0..kTeams-1]
    bool analyzed = false;       // false = 未分析（报告里不标「不可能」）
    ReachMode mode = ReachMode::None;
    std::size_t states = 0;      // 去重后的胜场向量个数（MaxFlow 模式为 0）
    int refinedImpossible = 0;   // 层次 2 额外消掉的灰区不可达格数
};

namespace reach_detail {

// BO3 胜方 5 种合法 (净胜局, 平局记录) 对应的 lex = 1000*nw + dc 增量
constexpr std::int64_t kWinLex[5] = {2000, 1000, 998, -1, -3};
constexpr std::int64_t kWinLexMin  = -3;
constexpr std::int64_t kWinLexMax  = 2000;
constexpr std::int64_t kLoseLexMin = -2000;
constexpr std::int64_t kLoseLexMax = 3;

inline std::int64_t baseLex(const ScoreArray nowScore, int t) {
    return 1000LL * static_cast<std::int64_t>(nowScore[t][2]) +
           static_cast<std::int64_t>(nowScore[t][3]);
}

// 严格单射小分排序键（与插入排序 key[u] == key[t] 时队号小的 u<t 靠前完全等价）：
// w[u] == w[t] 时，u 排在 t 前面 <=> tieKey(u) > tieKey(t)
inline std::int64_t tieKeyFromLex(std::int64_t lex, int t) {
    return 16LL * lex + static_cast<std::int64_t>(kTeams - 1 - t);
}

inline std::int64_t tieKeyMin(const ScoreArray nowScore, int t, int rw, int rl) {
    const std::int64_t lex = baseLex(nowScore, t) +
                             kWinLexMin * static_cast<std::int64_t>(rw) +
                             kLoseLexMin * static_cast<std::int64_t>(rl);
    return tieKeyFromLex(lex, t);
}

inline std::int64_t tieKeyMax(const ScoreArray nowScore, int t, int rw, int rl) {
    const std::int64_t lex = baseLex(nowScore, t) +
                             kWinLexMax * static_cast<std::int64_t>(rw) +
                             kLoseLexMax * static_cast<std::int64_t>(rl);
    return tieKeyFromLex(lex, t);
}

struct Dinic {
    struct Edge { int to; int rev; int cap; };
    std::vector<std::vector<Edge>> adj;
    std::vector<int> level;
    std::vector<int> it;

    explicit Dinic(int n) : adj(static_cast<std::size_t>(n)), level(static_cast<std::size_t>(n)),
                            it(static_cast<std::size_t>(n)) {}

    void addEdge(int u, int v, int cap) {
        adj[static_cast<std::size_t>(u)].push_back({v, static_cast<int>(adj[static_cast<std::size_t>(v)].size()), cap});
        adj[static_cast<std::size_t>(v)].push_back({u, static_cast<int>(adj[static_cast<std::size_t>(u)].size()) - 1, 0});
    }

    bool bfs(int s, int t) {
        std::fill(level.begin(), level.end(), -1);
        int q[64];
        int qh = 0, qt = 0;
        level[static_cast<std::size_t>(s)] = 0;
        q[qt++] = s;
        while (qh < qt) {
            const int u = q[qh++];
            for (const Edge& e : adj[static_cast<std::size_t>(u)]) {
                if (e.cap > 0 && level[static_cast<std::size_t>(e.to)] < 0) {
                    level[static_cast<std::size_t>(e.to)] = level[static_cast<std::size_t>(u)] + 1;
                    q[qt++] = e.to;
                }
            }
        }
        return level[static_cast<std::size_t>(t)] >= 0;
    }

    int dfs(int u, int t, int f) {
        if (u == t || f == 0) return f;
        for (int& i = it[static_cast<std::size_t>(u)];
             i < static_cast<int>(adj[static_cast<std::size_t>(u)].size()); ++i) {
            Edge& e = adj[static_cast<std::size_t>(u)][static_cast<std::size_t>(i)];
            if (e.cap > 0 && level[static_cast<std::size_t>(e.to)] == level[static_cast<std::size_t>(u)] + 1) {
                const int d = dfs(e.to, t, std::min(f, e.cap));
                if (d > 0) {
                    e.cap -= d;
                    adj[static_cast<std::size_t>(e.to)][static_cast<std::size_t>(e.rev)].cap += d;
                    return d;
                }
            }
        }
        return 0;
    }

    int maxFlow(int s, int t) {
        int flow = 0;
        constexpr int kInf = 1000000000;
        while (bfs(s, t)) {
            std::fill(it.begin(), it.end(), 0);
            while (int f = dfs(s, t, kInf)) flow += f;
        }
        return flow;
    }
};

}  // namespace reach_detail

// 层次 3：最大流 + 小分上下界兜底（适用于任意场次规模，节点数 <= 57）
ReachResult computeReachableMaxFlow(const ScoreArray nowScore, const MatchList& matches) {
    using namespace reach_detail;
    ReachResult out;

    int rem[kTeams]{};
    int pairAll[kTeams][kTeams]{};
    for (const auto& m : matches) {
        if (m.first < 0 || m.first >= kTeams || m.second < 0 || m.second >= kTeams || m.first == m.second) {
            return out;
        }
        ++rem[m.first];
        ++rem[m.second];
        const int a = std::min(m.first, m.second);
        const int b = std::max(m.first, m.second);
        ++pairAll[a][b];
    }
    for (int t = 0; t < kTeams; ++t) {
        if (nowScore[t][0] < 0) return out;
    }

    constexpr int kInf = 1000000;

    for (int t = 0; t < kTeams; ++t) {
        struct PairItem { int a; int b; int cnt; };
        std::vector<PairItem> pairs;
        int totalOther = 0;
        int remOther[kTeams]{};
        for (int a = 0; a < kTeams; ++a) {
            if (a == t) continue;
            for (int b = a + 1; b < kTeams; ++b) {
                if (b == t || pairAll[a][b] == 0) continue;
                pairs.push_back({a, b, pairAll[a][b]});
                totalOther += pairAll[a][b];
                remOther[a] += pairAll[a][b];
                remOther[b] += pairAll[a][b];
            }
        }

        // 1) bestRank[t]：t 全胜其余场次（2:0）时，最少有几支队必然排在 t 前面
        int bestRank = kTeams - 1;
        {
            const int W = nowScore[t][0] + rem[t];
            const std::int64_t tkMaxT = tieKeyMax(nowScore, t, rem[t], 0);

            int forcedCnt = 0;
            int maxAllowedW[kTeams]{};
            std::vector<int> cand;
            for (int u = 0; u < kTeams; ++u) {
                if (u == t) continue;
                const int w0 = nowScore[u][0];
                const int maxW = w0 + remOther[u];
                if (w0 > W) {
                    ++forcedCnt;
                } else if (maxW < W) {
                    maxAllowedW[u] = maxW;
                } else {
                    const int rwU = W - w0;
                    const int rlU = rem[u] - rwU;
                    const std::int64_t tkMinU = tieKeyMin(nowScore, u, rwU, rlU);
                    maxAllowedW[u] = (tkMaxT > tkMinU) ? W : (W - 1);
                    if (maxAllowedW[u] < w0) {
                        ++forcedCnt;
                    } else if (maxW > maxAllowedW[u]) {
                        cand.push_back(u);
                    }
                }
            }
            std::sort(cand.begin(), cand.end(), [&](int u, int v) {
                return (nowScore[u][0] + remOther[u]) > (nowScore[v][0] + remOther[v]);
            });

            auto checkBest = [&](const bool exempt[kTeams]) -> bool {
                if (totalOther == 0) return true;
                const int S = 0;
                const int T = 1;
                const int teamBase = 2;
                const int pairBase = 2 + kTeams;
                Dinic dinic(pairBase + static_cast<int>(pairs.size()));
                for (int pi = 0; pi < static_cast<int>(pairs.size()); ++pi) {
                    const PairItem& pr = pairs[static_cast<std::size_t>(pi)];
                    const int pNode = pairBase + pi;
                    dinic.addEdge(S, pNode, pr.cnt);
                    dinic.addEdge(pNode, teamBase + pr.a, pr.cnt);
                    dinic.addEdge(pNode, teamBase + pr.b, pr.cnt);
                }
                for (int u = 0; u < kTeams; ++u) {
                    if (u == t) continue;
                    int cap = 0;
                    if (exempt[u] || nowScore[u][0] > W || maxAllowedW[u] < nowScore[u][0]) {
                        cap = kInf;
                    } else {
                        cap = maxAllowedW[u] - nowScore[u][0];
                    }
                    if (cap > 0) dinic.addEdge(teamBase + u, T, cap);
                }
                return dinic.maxFlow(S, T) == totalOther;
            };

            auto searchBest = [&](auto& self, int idx, int remChoose, bool exempt[kTeams]) -> bool {
                if (remChoose == 0) return checkBest(exempt);
                if (static_cast<int>(cand.size()) - idx < remChoose) return false;
                const int u = cand[static_cast<std::size_t>(idx)];
                exempt[u] = true;
                if (self(self, idx + 1, remChoose - 1, exempt)) return true;
                exempt[u] = false;
                return self(self, idx + 1, remChoose, exempt);
            };

            for (int p = forcedCnt; p < kTeams; ++p) {
                const int needExempt = p - forcedCnt;
                if (needExempt >= static_cast<int>(cand.size())) {
                    bestRank = p;
                    break;
                }
                bool exempt[kTeams]{};
                if (searchBest(searchBest, 0, needExempt, exempt)) {
                    bestRank = p;
                    break;
                }
            }
        }

        // 2) worstRank[t]：t 全败其余场次（0:2）时，最多有几支队能同时排在 t 前面
        int worstRank = 0;
        {
            const int W = nowScore[t][0];
            const std::int64_t tkMinT = tieKeyMin(nowScore, t, 0, rem[t]);

            int forcedAhead = 0;
            int needW[kTeams]{};
            std::vector<int> cand;
            for (int u = 0; u < kTeams; ++u) {
                if (u == t) continue;
                const int a = std::min(t, u);
                const int b = std::max(t, u);
                const int cntTU = pairAll[a][b];
                const int wAfterT = nowScore[u][0] + cntTU;
                const int maxW = wAfterT + remOther[u];
                if (wAfterT > W) {
                    ++forcedAhead;
                } else if (maxW >= W) {
                    const int rwU = W - nowScore[u][0];
                    const int rlU = rem[u] - rwU;
                    const std::int64_t tkMaxU = tieKeyMax(nowScore, u, rwU, rlU);
                    const int minReqW = (tkMaxU > tkMinT) ? W : (W + 1);
                    if (maxW >= minReqW) {
                        if (wAfterT >= minReqW) {
                            ++forcedAhead;
                        } else {
                            needW[u] = minReqW - wAfterT;
                            cand.push_back(u);
                        }
                    }
                }
            }
            std::sort(cand.begin(), cand.end(), [&](int u, int v) { return needW[u] < needW[v]; });

            auto checkWorst = [&](const bool chosen[kTeams], int reqSum) -> bool {
                if (reqSum == 0) return true;
                if (reqSum > totalOther) return false;
                const int S = 0;
                const int T = 1;
                const int teamBase = 2;
                const int pairBase = 2 + kTeams;
                Dinic dinic(pairBase + static_cast<int>(pairs.size()));
                for (int pi = 0; pi < static_cast<int>(pairs.size()); ++pi) {
                    const PairItem& pr = pairs[static_cast<std::size_t>(pi)];
                    const int pNode = pairBase + pi;
                    dinic.addEdge(S, pNode, pr.cnt);
                    dinic.addEdge(pNode, teamBase + pr.a, pr.cnt);
                    dinic.addEdge(pNode, teamBase + pr.b, pr.cnt);
                }
                for (int u = 0; u < kTeams; ++u) {
                    if (chosen[u] && needW[u] > 0) dinic.addEdge(teamBase + u, T, needW[u]);
                }
                return dinic.maxFlow(S, T) == reqSum;
            };

            auto searchWorst = [&](auto& self, int idx, int remChoose, int reqSum, bool chosen[kTeams]) -> bool {
                if (reqSum > totalOther) return false;
                if (remChoose == 0) return checkWorst(chosen, reqSum);
                if (static_cast<int>(cand.size()) - idx < remChoose) return false;
                const int u = cand[static_cast<std::size_t>(idx)];
                chosen[u] = true;
                if (self(self, idx + 1, remChoose - 1, reqSum + needW[u], chosen)) return true;
                chosen[u] = false;
                return self(self, idx + 1, remChoose, reqSum, chosen);
            };

            const int maxP = forcedAhead + static_cast<int>(cand.size());
            worstRank = forcedAhead;
            for (int p = maxP; p > forcedAhead; --p) {
                bool chosen[kTeams]{};
                if (searchWorst(searchWorst, 0, p - forcedAhead, 0, chosen)) {
                    worstRank = p;
                    break;
                }
            }
        }

        if (worstRank < bestRank) {
            // 防御性兜底：理论上不会出现，一旦出现退回安全全区间
            bestRank = 0;
            worstRank = kTeams - 1;
        }
        for (int p = bestRank; p <= worstRank; ++p) out.reach[t][p] = true;
    }

    out.analyzed = true;
    out.mode = ReachMode::MaxFlowBounds;
    out.states = 0;
    return out;
}

// 层次 2：对「层次 1 认为可达、但主模拟未命中」的灰区格做精确耦合同分求解
void refineReachableExact(const ScoreArray nowScore,
                          const MatchList& matches,
                          const int rem[kTeams],
                          const RankMatrix* simHits,
                          ReachResult& out)
{
    using namespace reach_detail;
    const int M = static_cast<int>(matches.size());
    if (M == 0 || M > 18) return;

    struct GrayCell { int t; int p; };
    std::vector<GrayCell> grays;
    for (int t = 0; t < kTeams; ++t) {
        for (int p = 0; p < kTeams; ++p) {
            if (!out.reach[t][p]) continue;
            if (simHits != nullptr && (*simHits)[t][p] > 0) continue;
            grays.push_back({t, p});
        }
    }
    if (grays.empty()) {
        out.mode = ReachMode::Exact;
        return;
    }

    bool proven[kTeams][kTeams]{};
    bool uncertain[kTeams][kTeams]{};
    std::int64_t budget[kTeams][kTeams]{};
    constexpr std::int64_t kCellBudget = 2000000LL;
    int undecided = static_cast<int>(grays.size());

    const std::uint32_t totalMasks = std::uint32_t{1} << M;
    for (std::uint32_t mask = 0; mask < totalMasks && undecided > 0; ++mask) {
        int w[kTeams];
        for (int t = 0; t < kTeams; ++t) w[t] = nowScore[t][0];
        int winT[18], loseT[18];
        for (int m = 0; m < M; ++m) {
            const int a = matches[static_cast<std::size_t>(m)].first;
            const int b = matches[static_cast<std::size_t>(m)].second;
            if (((mask >> m) & 1u) == 0u) { winT[m] = a; loseT[m] = b; }
            else                          { winT[m] = b; loseT[m] = a; }
            ++w[winT[m]];
        }

        std::int64_t tkMin[kTeams], tkMax[kTeams];
        for (int t = 0; t < kTeams; ++t) {
            const int rw = w[t] - nowScore[t][0];
            const int rl = rem[t] - rw;
            tkMin[t] = tieKeyMin(nowScore, t, rw, rl);
            tkMax[t] = tieKeyMax(nowScore, t, rw, rl);
        }

        for (const GrayCell& gc : grays) {
            const int t = gc.t;
            const int p = gc.p;
            if (proven[t][p] || uncertain[t][p]) continue;

            int above = 0, mustAhead = 0, canAhead = 0;
            int tied[kTeams], nTied = 0;
            bool inGroup[kTeams]{};
            inGroup[t] = true;
            for (int u = 0; u < kTeams; ++u) {
                if (u == t) continue;
                if (w[u] > w[t]) {
                    ++above;
                } else if (w[u] == w[t]) {
                    tied[nTied++] = u;
                    inGroup[u] = true;
                    if (tkMin[u] > tkMax[t]) { ++mustAhead; ++canAhead; }
                    else if (tkMax[u] > tkMin[t]) { ++canAhead; }
                }
            }
            if (p < above + mustAhead || p > above + canAhead) continue;

            if (nTied == 0) {
                proven[t][p] = true;
                --undecided;
                continue;
            }

            // 划分同胜场组内部交手 vs 组外比赛
            int intM[18], nInt = 0;
            int tExtM[18], nTExt = 0;
            std::int64_t extMin[kTeams]{}, extMax[kTeams]{};
            for (int m = 0; m < M; ++m) {
                const int wm = winT[m];
                const int lm = loseT[m];
                const bool wIn = inGroup[wm];
                const bool lIn = inGroup[lm];
                if (wIn && lIn) {
                    intM[nInt++] = m;
                } else if (wIn) {
                    if (wm == t) tExtM[nTExt++] = m;
                    else { extMin[wm] += kWinLexMin; extMax[wm] += kWinLexMax; }
                } else if (lIn) {
                    if (lm == t) tExtM[nTExt++] = m;
                    else { extMin[lm] += kLoseLexMin; extMax[lm] += kLoseLexMax; }
                }
            }

            // 保护阈值：内部耦合或 t 外部场次过多时保守置为不确定
            if (nInt > 5 || nTExt > 5) {
                uncertain[t][p] = true;
                --undecided;
                continue;
            }

            // 枚举 t 自身外部场次的所有可达 lex 增量并去重
            std::vector<std::int64_t> tExtVals(1, 0);
            for (int ei = 0; ei < nTExt; ++ei) {
                const int m = tExtM[static_cast<std::size_t>(ei)];
                const int sign = (winT[m] == t) ? 1 : -1;
                std::vector<std::int64_t> nxt;
                nxt.reserve(tExtVals.size() * 5);
                for (const std::int64_t v : tExtVals) {
                    for (int o = 0; o < 5; ++o) nxt.push_back(v + sign * kWinLex[o]);
                }
                std::sort(nxt.begin(), nxt.end());
                nxt.erase(std::unique(nxt.begin(), nxt.end()), nxt.end());
                tExtVals.swap(nxt);
            }

            std::int64_t intLex[kTeams]{};
            const std::int64_t bLexT = baseLex(nowScore, t);
            std::int64_t bLexU[kTeams]{};
            for (int ui = 0; ui < nTied; ++ui) bLexU[tied[ui]] = baseLex(nowScore, tied[ui]);

            bool hitBudget = false;
            auto dfsInt = [&](auto& self, int d) -> bool {
                if (++budget[t][p] > kCellBudget) {
                    hitBudget = true;
                    return false;
                }
                if (d == nInt) {
                    for (const std::int64_t te : tExtVals) {
                        const std::int64_t tkT = tieKeyFromLex(bLexT + intLex[t] + te, t);
                        int forced = 0, can = 0;
                        for (int ui = 0; ui < nTied; ++ui) {
                            const int u = tied[ui];
                            const std::int64_t uBase = bLexU[u] + intLex[u];
                            const std::int64_t tkUmin = tieKeyFromLex(uBase + extMin[u], u);
                            const std::int64_t tkUmax = tieKeyFromLex(uBase + extMax[u], u);
                            if (tkUmin > tkT) { ++forced; ++can; }
                            else if (tkUmax > tkT) { ++can; }
                        }
                        if (above + forced <= p && p <= above + can) return true;
                    }
                    return false;
                }
                const int m = intM[d];
                const int wm = winT[m];
                const int lm = loseT[m];
                for (int o = 0; o < 5; ++o) {
                    const std::int64_t dLex = kWinLex[o];
                    intLex[wm] += dLex;
                    intLex[lm] -= dLex;
                    if (self(self, d + 1)) return true;
                    intLex[wm] -= dLex;
                    intLex[lm] += dLex;
                    if (hitBudget) return false;
                }
                return false;
            };

            if (dfsInt(dfsInt, 0)) {
                proven[t][p] = true;
                --undecided;
            } else if (hitBudget) {
                uncertain[t][p] = true;
                --undecided;
            }
        }
    }

    bool anyUncertain = false;
    for (const GrayCell& gc : grays) {
        if (uncertain[gc.t][gc.p]) {
            anyUncertain = true;
        } else if (!proven[gc.t][gc.p]) {
            out.reach[gc.t][gc.p] = false;
            ++out.refinedImpossible;
        }
    }
    if (!anyUncertain) out.mode = ReachMode::Exact;
}

ReachResult computeReachable(const ScoreArray nowScore,
                             const MatchList& matches,
                             const RankMatrix* simHits = nullptr,
                             std::size_t stateCap = kReachStateCap)
{
    using namespace reach_detail;
    ReachResult out;

    // 空赛程：胜负已定，每个队只可能落在唯一名次上
    if (matches.empty()) {
        int ranked[kTeams];
        deterministicRanks(nowScore, ranked);
        for (int p = 0; p < kTeams; ++p) out.reach[ranked[p]][p] = true;
        out.analyzed = true;
        out.mode = ReachMode::Exact;
        out.states = 1;
        return out;
    }

    // 统计每队剩余场次，并校验边界
    int rem[kTeams]{};
    for (const auto& m : matches) {
        if (m.first < 0 || m.first >= kTeams || m.second < 0 || m.second >= kTeams || m.first == m.second) {
            return out;
        }
        ++rem[m.first];
        ++rem[m.second];
    }
    bool fits6Bit = true;
    for (int t = 0; t < kTeams; ++t) {
        if (nowScore[t][0] < 0) return out;
        if (nowScore[t][0] + rem[t] > 63) fits6Bit = false;
    }
    if (!fits6Bit) return computeReachableMaxFlow(nowScore, matches);

    // 胜场向量打包成 uint64：每队 6 bit（胜场 0..63，常规赛远用不到）
    constexpr int kBits = 6;
    constexpr std::uint64_t kMask = (std::uint64_t{1} << kBits) - 1;
    auto pack = [&](const int* w) {
        std::uint64_t k = 0;
        for (int t = 0; t < kTeams; ++t) k |= static_cast<std::uint64_t>(w[t]) << (kBits * t);
        return k;
    };

    std::vector<int> base(static_cast<std::size_t>(kTeams));
    for (int t = 0; t < kTeams; ++t) base[static_cast<std::size_t>(t)] = nowScore[t][0];

    std::vector<std::uint64_t> cur;
    cur.push_back(pack(base.data()));

    std::vector<std::uint64_t> next;
    for (const auto& m : matches) {
        next.clear();
        next.reserve(cur.size() * 2);
        const std::uint64_t incA = std::uint64_t{1} << (kBits * m.first);
        const std::uint64_t incB = std::uint64_t{1} << (kBits * m.second);
        for (const std::uint64_t s : cur) {
            next.push_back(s + incA);
            next.push_back(s + incB);
        }
        std::sort(next.begin(), next.end());
        next.erase(std::unique(next.begin(), next.end()), next.end());
        if (next.size() > stateCap) {
            // 状态数超上限时自动启用层次 3（最大流 + 小分界兜底）
            return computeReachableMaxFlow(nowScore, matches);
        }
        cur.swap(next);
    }
    out.analyzed = true;
    out.mode = ReachMode::WinTieBounds;
    out.states = cur.size();

    // 层次 1：逐胜场向量展开，并叠加 BO3 合法 (nw, dc) 的严格小分上下界
    for (const std::uint64_t s : cur) {
        int w[kTeams];
        std::int64_t tkMin[kTeams];
        std::int64_t tkMax[kTeams];
        for (int t = 0; t < kTeams; ++t) {
            w[t] = static_cast<int>((s >> (kBits * t)) & kMask);
            const int rw = w[t] - nowScore[t][0];
            const int rl = rem[t] - rw;
            tkMin[t] = tieKeyMin(nowScore, t, rw, rl);
            tkMax[t] = tieKeyMax(nowScore, t, rw, rl);
        }

        for (int t = 0; t < kTeams; ++t) {
            int mustAhead = 0;
            int canAhead = 0;
            for (int u = 0; u < kTeams; ++u) {
                if (u == t) continue;
                if (w[u] > w[t]) {
                    ++mustAhead;
                    ++canAhead;
                } else if (w[u] == w[t]) {
                    if (tkMin[u] > tkMax[t]) {
                        ++mustAhead;
                        ++canAhead;
                    } else if (tkMax[u] > tkMin[t]) {
                        ++canAhead;
                    }
                }
            }
            for (int p = mustAhead; p <= canAhead; ++p) out.reach[t][p] = true;
        }
    }

    // 层次 2：仅对剩余赛程 <= 18 场的灰区格执行精确耦合校验
    refineReachableExact(nowScore, matches, rem, simHits, out);
    return out;
}

SimOutput runSimulation(const CumTable cum,
                        const MatchList& matches,
                        const ScoreArray nowScore,
                        std::int64_t simCount,
                        int threads,
                        std::uint64_t seed)
{
    SimOutput out;
    if (matches.empty()) {
        int ranked[kTeams];
        deterministicRanks(nowScore, ranked);
        int score[kTeams][4];
        for (int t = 0; t < kTeams; ++t)
            for (int c = 0; c < 4; ++c) score[t][c] = nowScore[t][c];

        for (int pos = 0; pos < kTeams; ++pos) out.rankTable[ranked[pos]][pos] = simCount;

        const int wins[6] = {score[ranked[3]][0], score[ranked[4]][0], score[ranked[5]][0],
                             score[ranked[6]][0], score[ranked[7]][0], score[ranked[8]][0]};
        out.winnerLine   = (wins[0] + wins[1]) / 2.0;
        out.playoffALine = (wins[2] + wins[3]) / 2.0;
        out.playoffBLine = (wins[4] + wins[5]) / 2.0;
        return out;
    }

    if (threads < 1) threads = 1;
    const std::vector<CompactMatch> compact = buildCompactMatches(cum, matches);
    const CompactMatch* compactPtr = compact.data();
    const int nMatches = static_cast<int>(compact.size());

    const std::int64_t chunks = (simCount + kChunk - 1) / kChunk;
    std::vector<SimOutput> locals(static_cast<std::size_t>(threads));

    auto worker = [&](int tid) {
        // 线程栈上局部累加，循环结束后一次性写回 locals[tid]，彻底消除伪共享
        SimOutput lo{};
        std::int64_t w2 = 0;
        std::int64_t a2 = 0;
        std::int64_t b2 = 0;
        Rng rng(seed + 0x9E3779B97F4A7C15ull * static_cast<std::uint64_t>(tid + 1));
        // 每个 worker 静态领取连续 chunk：无原子争用；(seed, threads) 固定即可复现
        for (std::int64_t c = tid; c < chunks; c += threads) {
            const std::int64_t begin = c * kChunk;
            const std::int64_t end = std::min(begin + kChunk, simCount);
            for (std::int64_t it = begin; it < end; ++it) {
                oneTestCompact(compactPtr, nMatches, nowScore, rng, lo.rankTable, w2, a2, b2);
            }
        }
        lo.winnerLine   = static_cast<double>(w2) * 0.5;
        lo.playoffALine = static_cast<double>(a2) * 0.5;
        lo.playoffBLine = static_cast<double>(b2) * 0.5;
        locals[static_cast<std::size_t>(tid)] = lo;
    };

    if (threads == 1) {
        worker(0);
    } else {
        std::vector<std::thread> pool;
        pool.reserve(static_cast<std::size_t>(threads));
        for (int t = 1; t < threads; ++t) pool.emplace_back(worker, t);
        worker(0);
        for (auto& th : pool) th.join();
    }

    for (const SimOutput& lo : locals) {
        for (int t = 0; t < kTeams; ++t)
            for (int p = 0; p < kTeams; ++p) out.rankTable[t][p] += lo.rankTable[t][p];
        out.winnerLine   += lo.winnerLine;
        out.playoffALine += lo.playoffALine;
        out.playoffBLine += lo.playoffBLine;
    }
    const double n = static_cast<double>(simCount);
    out.winnerLine   /= n;
    out.playoffALine /= n;
    out.playoffBLine /= n;
    return out;
}

// ---------------------------------------------------------------------------
// now_score.json 读写（宽容语义：逐队读，读不到的那队补 0，绝不整体清零回写）
// ---------------------------------------------------------------------------
std::string slurp(const std::string& path, bool& ok) {
    std::ifstream in(path, std::ios::binary);
    ok = static_cast<bool>(in);
    if (!ok) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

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

// 返回匹配到的队伍数（0 = 文件不存在，或一个队名都没对上）
int loadSavedScoresFrom(const std::string& filepath, ScoreArray out) {
    bool ok = false;
    const std::string text = slurp(filepath, ok);
    if (!ok) return 0;

    ScoreArray tmp{};
    int matched = 0;
    for (int t = 0; t < teamCount(); ++t)
        if (parseScoreArray(text, teamName(t), tmp[t])) ++matched;
    for (int t = 0; t < teamCount(); ++t)
        for (int c = 0; c < 4; ++c) out[t][c] = tmp[t][c];
    return matched;
}

void fillDefaultScores(ScoreArray out) {
    for (int t = 0; t < kTeams; ++t)
        for (int c = 0; c < 4; ++c) out[t][c] = 0;
}

std::string scoreArrayToJson(const ScoreArray score) {
    std::ostringstream os;
    const int n = teamCount();
    os << "{\n";
    for (int t = 0; t < n; ++t) {
        os << "  \"" << teamName(t) << "\": [\n";
        for (int c = 0; c < 4; ++c) os << "    " << score[t][c] << (c == 3 ? "\n" : ",\n");
        os << "  ]" << (t == n - 1 ? "\n" : ",\n");
    }
    os << "}\n";
    return os.str();
}

bool saveScores(const ScoreArray score, const std::string& filepath) {
    std::ofstream out(filepath, std::ios::binary);
    if (!out) return false;
    out << scoreArrayToJson(score);
    return static_cast<bool>(out);
}

// ---------------------------------------------------------------------------
// 输出格式（对应 format_prob）
// ---------------------------------------------------------------------------
std::string shortFloat(double v) {
    std::ostringstream os;
    os << std::setprecision(17) << v;
    return os.str();
}

// 红→黄→绿热力色（「队伍平均得分」表的数据格底色）。
// 三档刻度与官方「得分情况」表同款（Excel 三色刻度的 Red-Yellow-Green 配色）：
//   t = 0   → #F8696B 红
//   t = 0.5 → #FFEB84 黄
//   t = 1   → #63BE7B 绿
// 两段各自线性插值；通道取整用「四舍五入到整数」（与 Python 版 heat_color 逐位一致）。
std::string heatColor(double t) {
    if (!(t >= 0.0)) t = 0.0;  // NaN 也按 0 处理，避免出现 -nan 颜色
    if (t > 1.0) t = 1.0;
    static const double kRed[3] = {248.0, 105.0, 107.0};
    static const double kYellow[3] = {255.0, 235.0, 132.0};
    static const double kGreen[3] = {99.0, 190.0, 123.0};
    const double* from = kRed;
    const double* to = kYellow;
    double u = t * 2.0;
    if (t > 0.5) {
        from = kYellow;
        to = kGreen;
        u = (t - 0.5) * 2.0;
    }
    int c[3];
    for (int k = 0; k < 3; ++k) c[k] = static_cast<int>(from[k] + (to[k] - from[k]) * u + 0.5);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", c[0], c[1], c[2]);
    return buf;
}

std::string formatProb(std::int64_t count, std::int64_t simCount, const std::string& simLabel) {
    // 概率显示三档（与 Python 版逐字一致）：
    //   count >= 10 且 prob >= 0.01%  → 两位小数百分比（20.25%）
    //   count >= 10 且 prob <  0.01%  → 1 位有效数字百分比（0.004%、0.0003%）
    //   count <  10                   → "N次/<次数>"（样本太少，百分比误差大）；0 次显示"未出现"
    if (count >= 10) {
        const double prob = static_cast<double>(count) / static_cast<double>(simCount) * 100.0;
        char buf[64];
        if (prob >= 0.01) {
            std::snprintf(buf, sizeof(buf), "%.2f%%", prob);
            return buf;
        }
        const int decimals0 = -static_cast<int>(std::floor(std::log10(prob)));
        // "1 位有效数字"：若四舍五入到 decimals0 位会进位到上一档（0.0099% → 0.010%），就少留一位，
        // 显示成 0.01%。用整数比较（200*count*10^d >= 19*sim），避免浮点 pow 造成两版不一致。
        std::int64_t scale = 1;
        for (int i = 0; i < decimals0; ++i) scale *= 10;
        const int decimals = (200LL * count * scale >= 19LL * simCount) ? decimals0 - 1 : decimals0;
        std::ostringstream os;
        os << std::fixed << std::setprecision(decimals) << prob << "%";
        return os.str();
    }
    if (count == 0) return "未出现/" + simLabel;
    return std::to_string(count) + "次/" + simLabel;
}

// 某个格子的显示文案：结构不可能 → 「不可能」；可能但没抽到 → 「未出现/<次数>」
std::string formatProbCell(std::int64_t count, std::int64_t simCount,
                           const std::string& simLabel, bool reachable) {
    if (!reachable) return "不可能";
    return formatProb(count, simCount, simLabel);
}

std::string fmt2(double v) {
    std::ostringstream os;
    os << std::fixed << std::setprecision(2) << v;
    return os.str();
}

// 得失比：单独一个两位小数格式（和场均共用 fmt2 也行，留个名字方便对照 Python 版）。
// 数据缺失（stats.txt 老格式只有 12 列、或某列没有半场）时写 "--"，不写 0.00 骗人。
std::string fmtRatio(double v, bool hasRatio) {
    if (!hasRatio || !(v > 0.0)) return "--";
    return fmt2(v);
}

// 场均净胜分：带正负号的两位小数（-5.00 ~ +5.00，0 附近显示 0.00）；老格式缺列时显示 "--"。
std::string fmtNet(double v, bool hasNet) {
    if (!hasNet) return "--";
    if (std::fabs(v) < 0.005) return "0.00";
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%+.2f", v);
    return buf;
}

// 差值：小于半个显示单位就记作 ±0.00，免得页面上出现 "-0.00"
constexpr double kDeltaEps = 0.005;

std::string fmtDelta(double v, const char* unit) {
    char buf[64];
    if (std::fabs(v) < kDeltaEps) std::snprintf(buf, sizeof(buf), "±0.00");
    else std::snprintf(buf, sizeof(buf), "%+.2f", v);
    return std::string(buf) + unit;
}

std::string formatCount(std::int64_t n) {
    std::string s = std::to_string(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<std::size_t>(i), ",");
    return s;
}

}  // namespace ivl

#include "cond.hpp"
#include "timeline.hpp"

namespace ivl {

// ---------------------------------------------------------------------------
// HTML 报告（对应 generate_html_report，结构与样式逐块对齐）
// ---------------------------------------------------------------------------
std::string htmlHead(bool includeCondCss = false) {
    return u8R"HTML(<!DOCTYPE html>
<html lang="zh-CN">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0">
    <title>IVL联赛排名预测分析</title>
    <style>
        * {
            margin: 0;
            padding: 0;
            box-sizing: border-box;
        }
        body {
            font-family: 'Microsoft YaHei', 'PingFang SC', sans-serif;
            background: linear-gradient(135deg, #667eea 0%, #764ba2 100%);
            min-height: 100vh;
            padding: 30px;
        }
        .container {
            max-width: 1400px;
            margin: 0 auto;
        }
        h1 {
            text-align: center;
            color: white;
            font-size: 2.5em;
            margin-bottom: 10px;
            text-shadow: 2px 2px 4px rgba(0,0,0,0.3);
        }
        h2 {
            color: #333;
            font-size: 1.5em;
            margin-bottom: 15px;
            padding-bottom: 10px;
            border-bottom: 2px solid #667eea;
        }
        .subtitle {
            text-align: center;
            color: rgba(255,255,255,0.9);
            font-size: 1.1em;
            margin-bottom: 30px;
        }
        .card {
            background: white;
            border-radius: 12px;
            box-shadow: 0 10px 40px rgba(0,0,0,0.15);
            padding: 30px;
            margin-bottom: 30px;
        }
        table {
            width: 100%;
            border-collapse: collapse;
            font-size: 0.9em;
            table-layout: fixed;
        }
        th, td {
            padding: 10px 6px;
            text-align: center;
            width: auto;
            border: 4px solid white;
        }
        th {
            color: white;
            font-weight: 700;
            font-size: 1.1em;
            position: sticky;
            top: 0;
            padding: 14px 6px;
            z-index: 10;
        }
        td {
            background: #f8f9fa;
            border-radius: 6px;
        }
        table.group-table th, table.group-table td {
            width: 16.67%;
        }
        table.group-table th:first-child {
            width: 12%;
            background: #333;
            border-radius: 6px;
        }
        table.group-table th:nth-child(2) {
            background: linear-gradient(135deg, #4CAF50, #66BB6A);
            border-radius: 6px;
        }
        table.group-table th:nth-child(3) {
            background: linear-gradient(135deg, #FF9800, #FFA726);
            border-radius: 6px;
        }
        table.group-table th:nth-child(4) {
            background: linear-gradient(135deg, #2196F3, #42A5F5);
            border-radius: 6px;
        }
        table.group-table th:nth-child(5) {
            background: linear-gradient(135deg, #F44336, #EF5350);
            border-radius: 6px;
        }
        table.group-table th:last-child {
            width: 12%;
            background: #333;
            border-radius: 6px;
        }
        table.rank-table th, table.rank-table td {
            width: 9.09%;
        }
        table.rank-table th:first-child {
            width: 12%;
            background: #333;
            color: white;
            border-radius: 6px;
        }
        table.rank-table th:not(:first-child) {
            background: #f8f9fa;
            color: #333;
            border-radius: 6px;
        }
        table.rank-table tbody tr:nth-child(1) td:first-child {
            background: linear-gradient(90deg, #FFD700, #FFA500);
            color: #333;
        }
        table.rank-table tbody tr:nth-child(2) td:first-child {
            background: linear-gradient(90deg, #C0C0C0, #A8A8A8);
            color: #333;
        }
        table.rank-table tbody tr:nth-child(3) td:first-child {
            background: linear-gradient(90deg, #CD7F32, #DAA520);
            color: #333;
        }
        table.rank-table tbody tr:nth-child(4) td:first-child {
            background: linear-gradient(90deg, #90EE90, #98FB98);
            color: #333;
        }
        table.rank-table tbody tr:nth-child(5) td:first-child,
        table.rank-table tbody tr:nth-child(6) td:first-child {
            background: linear-gradient(90deg, #87CEEB, #B0E0E6);
            color: #333;
        }
        table.rank-table tbody tr:nth-child(7) td:first-child,
        table.rank-table tbody tr:nth-child(8) td:first-child {
            background: linear-gradient(90deg, #DDA0DD, #EE82EE);
            color: #333;
        }
        table.rank-table tbody tr:nth-child(9) td:first-child,
        table.rank-table tbody tr:nth-child(10) td:first-child {
            background: linear-gradient(90deg, #F08080, #FA8072);
            color: #333;
        }
        tr:hover {
            background-color: #f5f7fa;
        }
        .bar-container {
            position: relative;
            height: 48px;
            background: #f0f0f0;
            border-radius: 4px;
            overflow: hidden;
            border: 1px solid #ddd;
        }
        .bar {
            height: 100%;
            border-radius: 2px;
            transition: width 0.3s ease;
        }
        .bar-text {
            position: absolute;
            top: 50%;
            left: 50%;
            transform: translate(-50%, -50%);
            color: #333;
            font-weight: 800;
            font-size: 1.5em;
            font-family: 'Segoe UI', 'Microsoft YaHei', sans-serif;
            text-shadow: 1px 1px 2px rgba(255,255,255,0.9);
            white-space: nowrap;
        }
        .rank-bar {
            height: 16px;
            border-radius: 8px;
            margin: 2px 0;
        }
        .group-winner { background: linear-gradient(90deg, #4CAF50, #8BC34A); }
        .group-a { background: linear-gradient(90deg, #FF9800, #FFB74D); }
        .group-b { background: linear-gradient(90deg, #2196F3, #64B5F6); }
        .group-eliminate { background: linear-gradient(90deg, #F44336, #EF9A9A); }
        .rank-1 { background: linear-gradient(90deg, #FFD700, #FFA500); }
        .rank-2 { background: linear-gradient(90deg, #C0C0C0, #A8A8A8); }
        .rank-3 { background: linear-gradient(90deg, #CD7F32, #DAA520); }
        .rank-4 { background: linear-gradient(90deg, #90EE90, #98FB98); }
        .rank-5-6 { background: linear-gradient(90deg, #87CEEB, #B0E0E6); }
        .rank-7-8 { background: linear-gradient(90deg, #DDA0DD, #EE82EE); }
        .rank-9-10 { background: linear-gradient(90deg, #F08080, #FA8072); }
        .bar-gold { background: linear-gradient(90deg, #FFD700, #FFA500); }
        .bar-silver { background: linear-gradient(90deg, #C0C0C0, #A8A8A8); }
        .bar-bronze { background: linear-gradient(90deg, #CD7F32, #DAA520); }
        .bar-green { background: linear-gradient(90deg, #90EE90, #98FB98); }
        .bar-sky { background: linear-gradient(90deg, #87CEEB, #B0E0E6); }
        .bar-purple { background: linear-gradient(90deg, #DDA0DD, #EE82EE); }
        .bar-red { background: linear-gradient(90deg, #F08080, #FA8072); }
        .team-name {
            font-weight: 700;
            font-size: 1.1em;
            color: #333;
        }
        .avg-rank {
            font-weight: 700;
            font-size: 1.2em;
            color: #667eea;
        }
        .high-prob {
            color: #4CAF50;
            font-weight: 700;
        }
        .low-prob {
            color: #F44336;
            font-weight: 700;
        }
        .prob-value {
            font-family: 'Segoe UI', 'Microsoft YaHei', sans-serif;
            font-weight: 600;
        }
)HTML"
           // MSVC 的单个字符串字面量上限是 16380 字节，整段页面模板拆成几块拼接
           u8R"HTML(        /* 队伍平均得分表：列分组配色沿用 group-table 色板，行首按当前排名沿用 rank-table 色板 */
        .table-scroll {
            overflow-x: auto;
        }
        /* 分组概率表 / 排名概率表：桌面端不裁剪（表头 position:sticky 要贴住窗口顶部），
           窄屏的横向滑动在下面的 @media 里打开 */
        .prob-scroll {
            overflow: visible;
        }
        table.stats-table th, table.stats-table td,
        table.stats-table th.th-team, table.stats-table th.th-survivor,
        table.stats-table th.th-hunter, table.stats-table th.th-both {
            border-radius: 6px;
        }
        /* 通用 th 是 position:sticky 顶在 top:0；这张表有两行表头，两行都钉在 0 会互相盖住，
           而且只有 10 行数据不需要吸顶，所以这里改回静态定位 */
        table.stats-table th {
            position: static;
        }
        table.stats-table th.th-team {
            width: 13%;
            background: #333;
        }
        table.stats-table th.th-survivor {
            background: linear-gradient(135deg, #4CAF50, #66BB6A);
        }
        table.stats-table th.th-hunter {
            background: linear-gradient(135deg, #FF9800, #FFA726);
        }
        table.stats-table th.th-both {
            background: linear-gradient(135deg, #2196F3, #42A5F5);
        }
        table.stats-table thead tr:first-child th[colspan] {
            border-bottom: 4px solid white;
        }
        table.stats-table th[data-sort-type] {
            cursor: pointer;
            user-select: none;
        }
        table.stats-table th[data-sort-type]:hover {
            filter: brightness(1.12);
        }
        table.stats-table th[data-sort-type]::after {
            content: '⇅';
            display: block;
            font-size: 0.68em;
            line-height: 1;
            opacity: 0.55;
            margin-top: 3px;
        }
        table.stats-table th.sorted-asc::after {
            content: '▲';
            opacity: 0.9;
        }
        table.stats-table th.sorted-desc::after {
            content: '▼';
            opacity: 0.9;
        }
        table.stats-table td.stat-team {
            font-weight: 700;
            font-size: 1.1em;
            color: #333;
        }
        /* 名字列底色由 .rank-1/.rank-2/... 提供（与「详细排名概率分布」同一套色板）；
           颜色跟着队伍当前排名走，按别的列排序后也不会错位 */
        table.stats-table td.stat-team,
        table.stats-table td.stat-team.rank-1,
        table.stats-table td.stat-team.rank-2,
        table.stats-table td.stat-team.rank-3,
        table.stats-table td.stat-team.rank-4,
        table.stats-table td.stat-team.rank-5-6,
        table.stats-table td.stat-team.rank-7-8,
        table.stats-table td.stat-team.rank-9-10 {
            color: #333;
        }
        table.stats-table td.stat-cell {
            font-family: 'Segoe UI', 'Microsoft YaHei', sans-serif;
            font-weight: 600;
            color: #333;
        }
        /* 数据格底色不在这里定：每列按 min/max 归一化后写成行内 style 的红→黄→绿热力色
           （见 heatColor），三组 class 只用来区分列组，保留一份淡色兜底 */
        table.stats-table td.survivor-cell { background: #eef7ee; }
        table.stats-table td.hunter-cell { background: #fdf2e4; }
        table.stats-table td.both-cell { background: #eaf2fb; }
        /* 显示差值时概率表会压扁单元格给 .delta-row 腾地方；这张表没有差值行，
           用更高的特异性把内边距钉回去，避免切换开关时行高跳动 */
        body.show-delta table.stats-table td {
            padding-top: 10px;
            padding-bottom: 10px;
        }
        .stats-note {
            margin-top: 12px;
            color: #5b6472;
            font-size: 0.85em;
            line-height: 1.6;
        }
        /* 平均分 / 得失比切换：两颗胶囊按钮，选中态用主色 */
        .stat-view-toggle {
            display: flex;
            justify-content: center;
            gap: 8px;
            margin: 0 auto 18px auto;
        }
        .stat-view-btn {
            padding: 8px 22px;
            border: 1px solid #cfd8e3;
            border-radius: 999px;
            background: #f2f5f9;
            color: #4a5568;
            font-family: inherit;
            font-size: 0.95em;
            font-weight: 700;
            cursor: pointer;
            transition: background 0.18s ease, color 0.18s ease, border-color 0.18s ease;
        }
        .stat-view-btn:hover {
            border-color: #42A5F5;
            color: #2196F3;
        }
        .stat-view-btn.active {
            background: linear-gradient(135deg, #2196F3, #42A5F5);
            border-color: #2196F3;
            color: white;
        }
)HTML"
           u8R"HTML(        /* cpp-only:start */
        /* 结构上数学不可能的名次：压暗整格，文案是「不可能」而不是「未出现」 */
        td.impossible-cell {
            background: repeating-linear-gradient(
                45deg,
                rgba(0, 0, 0, 0.018),
                rgba(0, 0, 0, 0.018) 6px,
                rgba(0, 0, 0, 0.045) 6px,
                rgba(0, 0, 0, 0.045) 12px
            );
        }
        td.impossible-cell .bar-text,
        .prob-value.impossible-text {
            color: #9aa3ad;
            font-weight: 700;
            letter-spacing: 0.5px;
        }
        .reach-note {
            margin-top: 12px;
            padding: 10px 14px;
            border-radius: 8px;
            background: #f4f6f9;
            border-left: 4px solid #9aa3ad;
            color: #5b6472;
            font-size: 0.88em;
            line-height: 1.6;
        }
        .reach-note b { color: #3c434c; }
        /* cpp-only:end */
        .summary-grid {
            display: grid;
            grid-template-columns: repeat(auto-fit, minmax(200px, 1fr));
            gap: 20px;
            margin-top: 20px;
        }
        .summary-card {
            background: #f8f9fa;
            color: #333;
            padding: 20px;
            border-radius: 10px;
            text-align: center;
            border: 1px solid #e0e0e0;
        }
        .summary-card h3 {
            font-size: 1.2em;
            margin-bottom: 10px;
            color: #666;
        }
        .summary-card .value {
            font-size: 2.5em;
            font-weight: 700;
        }
        .legend {
            display: flex;
            flex-wrap: wrap;
            gap: 20px;
            margin-bottom: 20px;
            padding: 15px;
            background: #f8f9fa;
            border-radius: 8px;
        }
        .legend-item {
            display: flex;
            align-items: center;
            gap: 8px;
        }
        .legend-color {
            width: 24px;
            height: 24px;
            border-radius: 4px;
        }
        /* ---- 与上一次模拟的差值：顶部开关切换，默认隐藏 ---- */
        .delta-toggle {
            display: flex;
            flex-wrap: wrap;
            align-items: center;
            justify-content: center;
            gap: 10px 18px;
            max-width: 820px;
            margin: 0 auto 30px auto;
            padding: 12px 24px;
            background: rgba(255,255,255,0.18);
            border: 1px solid rgba(255,255,255,0.5);
            border-radius: 999px;
            color: white;
            font-size: 0.95em;
        }
        .delta-switch {
            display: inline-flex;
            align-items: center;
            gap: 10px;
            cursor: pointer;
            font-weight: 700;
            user-select: none;
        }
        .delta-switch input {
            position: absolute;
            width: 0;
            height: 0;
            opacity: 0;
        }
        .delta-switch-track {
            position: relative;
            flex: none;
            width: 46px;
            height: 24px;
            border-radius: 999px;
            background: rgba(255,255,255,0.35);
            transition: background 0.2s ease;
        }
        .delta-switch-track::after {
            content: "";
            position: absolute;
            top: 3px;
            left: 3px;
            width: 18px;
            height: 18px;
            border-radius: 50%;
            background: white;
            box-shadow: 0 1px 3px rgba(0,0,0,0.35);
            transition: transform 0.2s ease;
        }
        .delta-switch input:checked + .delta-switch-track {
            background: #4CAF50;
        }
        .delta-switch input:checked + .delta-switch-track::after {
            transform: translateX(22px);
        }
        .delta-toggle-hint {
            opacity: 0.85;
            font-size: 0.9em;
        }
        .delta {
            display: none;
            font-size: 11px;
            line-height: 15px;
            font-weight: 700;
            font-family: 'Segoe UI', 'Microsoft YaHei', sans-serif;
            font-variant-numeric: tabular-nums;
            padding: 0 5px;
            border-radius: 999px;
            white-space: nowrap;
            background: #eceff4;
            color: #5b6472;
        }
        body.show-delta .delta {
            display: inline-block;
        }
        .delta.good {
            background: #e6f6ea;
            color: #1b8f3a;
        }
        .delta.bad {
            background: #fdeaea;
            color: #c62828;
        }
        .delta.flat {
            background: #eef0f3;
            color: #77808c;
        }
        .delta-row {
            display: none;
            margin-top: 2px;
            text-align: right;
            line-height: 1.05;
        }
        body.show-delta .delta-row {
            display: block;
        }
        /* 打开差值时收紧单元格：进度条略矮、上下留白收窄，差值挂右下角但不把行撑高 */
        body.show-delta td {
            padding-top: 4px;
            padding-bottom: 4px;
        }
        body.show-delta .bar-container {
            height: 42px;
        }
        /* ---- 窄屏（手机 / B站 App 内打开）：概率表改成横向滑动，进度条和留白一起收紧 ---- */
        @media (max-width: 768px) {
            body {
                padding: 12px 10px;
            }
            h1 {
                font-size: 1.5em;
            }
            h2 {
                font-size: 1.15em;
            }
            .subtitle {
                font-size: 0.9em;
                margin-bottom: 16px;
            }
            .card {
                padding: 14px 12px;
                border-radius: 10px;
                margin-bottom: 16px;
            }
            .legend {
                gap: 10px 14px;
                padding: 10px;
                font-size: 0.85em;
            }
            .legend-color {
                width: 16px;
                height: 16px;
            }
            /* 桌面端是 overflow:visible（表头要贴窗口吸顶），窄屏才切成横向滑动 */
            .prob-scroll {
                overflow-x: auto;
                -webkit-overflow-scrolling: touch;
            }
            table.group-table {
                min-width: 540px;
            }
            /* 10 支队伍并排，375px 的屏会压成每列十几像素，给个下限让它滑 */
            table.rank-table {
                min-width: 700px;
            }
            table.stats-table {
                min-width: 760px;
            }
            table {
                font-size: 0.8em;
            }
            th, td {
                padding: 6px 3px;
                border-width: 2px;
            }
            th {
                padding: 8px 3px;
                font-size: 1em;
            }
            .bar-container {
                height: 38px;
            }
            body.show-delta .bar-container {
                height: 34px;
            }
            .bar-text {
                font-size: 1em;
            }
            .team-name {
                font-size: 0.95em;
            }
            .avg-rank {
                font-size: 1.05em;
            }
            .delta {
                font-size: 10px;
                line-height: 13px;
                padding: 0 3px;
            }
            .summary-grid {
                grid-template-columns: 1fr;
                gap: 12px;
            }
            .summary-card {
                padding: 14px;
            }
            /* 分数线卡片的内边距和 3.5em 大数字是写在行内 style 上的，只能 !important 压 */
            .summary-grid > .summary-card {
                padding: 14px !important;
            }
            .summary-grid [style*="font-size: 3.5em"] {
                font-size: 2.6em !important;
            }
            .stats-note {
                font-size: 0.78em;
            }
            .delta-toggle {
                padding: 10px 14px;
                border-radius: 16px;
                font-size: 0.85em;
                margin-bottom: 18px;
            }
        }
        /* 更窄一档：只把最占地方的进度条再压一档，表格本身继续横向滑 */
        @media (max-width: 480px) {
            body {
                padding: 10px 8px;
            }
            h1 {
                font-size: 1.3em;
            }
            .card {
                padding: 12px 10px;
            }
            table {
                font-size: 0.75em;
            }
            .bar-container {
                height: 32px;
            }
            body.show-delta .bar-container {
                height: 28px;
            }
            .bar-text {
                font-size: 0.9em;
            }
        }
)HTML" + (includeCondCss ? condCss() : std::string{}) + u8R"HTML(    </style>
</head>
<body>
    <div class="container">
        <h1>🏆 IVL联赛排名预测分析</h1>
        <div class="subtitle">基于蒙特卡洛模拟的__SIMCOUNT__次预测结果</div>
__DELTA_TOGGLE__
        <div class="card">
            <div class="legend">
                <div class="legend-item"><div class="legend-color group-winner"></div><span>胜者组</span></div>
                <div class="legend-item"><div class="legend-color group-a"></div><span>附加组A</span></div>
                <div class="legend-item"><div class="legend-color group-b"></div><span>附加组B</span></div>
                <div class="legend-item"><div class="legend-color group-eliminate"></div><span>淘汰</span></div>
            </div>
            <h2>📊 分组概率统计</h2>
            <div class="prob-scroll">
            <table class="group-table">
                <thead>
                    <tr>
                        <th>队伍</th>
                        <th>胜者组<br></th>
                        <th>附加组A<br></th>
                        <th>附加组B<br></th>
                        <th>淘汰<br></th>
                        <th>平均位次</th>
                    </tr>
                </thead>
                <tbody>)HTML";
}

// prevRes: "上一次模拟"的结果（.bak 存档 + 上一版赛程重跑同一套模拟）；
//          没有可比基准时整块为 0，页面上所有差值就都显示成 ±0.00。
// compareLabel: 开关下面那句"跟什么比"，由 main 拼好传进来。
std::string writeHtmlReport(const RankMatrix allRes,
                            const SimOutput& prevRes,
                            const std::string& compareLabel,
                            const ScoreArray nowScore,
                            const ReachResult& reach,
                            std::int64_t simCount,
                            const std::string& simLabel,
                            double winnerLine,
                            double playoffALine,
                            double playoffBLine,
                            const ConditionReport* cond = nullptr)
{
    const char* rankBarClasses[10] = {"bar-gold", "bar-silver", "bar-bronze", "bar-green",
                                      "bar-sky",  "bar-sky",    "bar-purple", "bar-purple",
                                      "bar-red",  "bar-red"};
    const char* rankLabels[10] = {"第1名", "第2名", "第3名", "第4名", "第5名",
                                  "第6名", "第7名", "第8名", "第9名", "第10名"};

    // stats.txt 每行的 36 个数字（报告里的「队伍平均得分」表用）；文件缺列时按 0 处理。
    // col 0-11 是场均，12-23 是得失比，24-35 是场均净胜分（老文件缺列 → 显示 "--"）
    const auto statValue = [](int team, int col) -> double {
        if (!gLeague || team < 0 || col < 0) return 0.0;
        const std::size_t t = static_cast<std::size_t>(team);
        const std::size_t c = static_cast<std::size_t>(col);
        if (t >= gLeague->full.size() || c >= gLeague->full[t].size()) return 0.0;
        return gLeague->full[t][c];
    };
    // 得分表三套视图（0=场均，1=得失比，2=场均净胜分）全部写进 HTML，用开关切换显示。
    const auto hasRatio = [&]() {
        if (!gLeague) return false;
        for (int i = 0; i < kTeams && i < gLeague->count(); ++i)
            for (int c = kStatCols; c < kStatCols * 2; ++c)
                if (statValue(i, c) > 0.0) return true;
        return false;
    };

    struct TeamRow { int index; double avgRank; };
    std::vector<TeamRow> teamData;
    teamData.reserve(kTeams);
    for (int i = 0; i < kTeams; ++i) {
        double weighted = 0.0;
        for (int j = 0; j < kTeams; ++j) weighted += static_cast<double>(allRes[i][j]) * (j + 1);
        teamData.push_back({i, weighted / static_cast<double>(simCount)});
    }
    std::stable_sort(teamData.begin(), teamData.end(),
                     [](const TeamRow& a, const TeamRow& b) { return a.avgRank < b.avgRank; });

    // 差值徽标：higherIsBetter 决定涨是绿还是红（概率/胜场涨=好，平均位次涨=差）
    auto deltaSpan = [](double v, const char* unit, bool higherIsBetter, const char* note) {
        std::string kind = "flat";
        if (v > kDeltaEps)  kind = higherIsBetter ? "good" : "bad";
        if (v < -kDeltaEps) kind = higherIsBetter ? "bad"  : "good";
        std::string out = "<span class=\"delta " + kind + "\" title=\"" + note + "\">";
        out += fmtDelta(v, unit);
        out += "</span>";
        return out;
    };

    // 某个结果矩阵里某队的平均位次（1..10）
    auto avgRankIn = [&](const RankMatrix table, int team) {
        double weighted = 0.0;
        for (int j = 0; j < kTeams; ++j) weighted += static_cast<double>(table[team][j]) * (j + 1);
        return weighted / static_cast<double>(simCount);
    };

    // 概率单元格：进度条保持原样，差值挂在进度条外侧、单元格的右下角
    // reachable=false 表示这个格子在剩余赛程里数学上根本达不到，文案改「不可能」
    auto barCell = [&](std::int64_t count, std::int64_t prevCount, const char* cls, bool reachable) {
        const double prob = static_cast<double>(count) / static_cast<double>(simCount) * 100.0;
        const double dProb = static_cast<double>(count - prevCount) / static_cast<double>(simCount) * 100.0;
        const std::string note = "上次 " + formatProb(prevCount, simCount, simLabel) +
                                 " → 本次 " + formatProbCell(count, simCount, simLabel, reachable);
        std::ostringstream os;
        os << "\n                        <td" << (reachable ? "" : " class=\"impossible-cell\"") << ">\n"
           << "                            <div class=\"bar-container\">\n"
           << "                                <div class=\"bar " << cls << "\" style=\"width:" << shortFloat(prob) << "%\"></div>\n"
           << "                                <div class=\"bar-text prob-value\">"
           << formatProbCell(count, simCount, simLabel, reachable) << "</div>\n"
           << "                            </div>\n"
           << "                            <div class=\"delta-row\">"
           << deltaSpan(dProb, "%", true, note.c_str()) << "</div>\n"
           << "                        </td>";
        return os.str();
    };

    // 一组名次（例如胜者组 = 第 1-4 名）里只要有一格可达，整组就不是「不可能」
    auto anyReachable = [&](int team, int from, int to) {
        if (!reach.analyzed) return true;           // 没算出来就一律当可达，不误标
        for (int j = from; j < to; ++j) if (reach.reach[team][j]) return true;
        return false;
    };

    std::ostringstream html;
    html << htmlHead(cond != nullptr && cond->enabled);

    for (const TeamRow& row : teamData) {
        const int i = row.index;
        std::int64_t winnerCount = 0, aCount = 0, bCount = 0, eliminateCount = 0;
        std::int64_t pWinner = 0, pA = 0, pB = 0, pEliminate = 0;
        for (int j = 0; j < 4; ++j)  { winnerCount += allRes[i][j];      pWinner    += prevRes.rankTable[i][j]; }
        for (int j = 4; j < 6; ++j)  { aCount += allRes[i][j];           pA         += prevRes.rankTable[i][j]; }
        for (int j = 6; j < 8; ++j)  { bCount += allRes[i][j];           pB         += prevRes.rankTable[i][j]; }
        for (int j = 8; j < 10; ++j) { eliminateCount += allRes[i][j];   pEliminate += prevRes.rankTable[i][j]; }

        const double prevAvg = avgRankIn(prevRes.rankTable, i);
        html << "\n                    <tr>\n"
             << "                        <td class=\"team-name\">" << upper(teamName(i)) << "</td>"
             << barCell(winnerCount, pWinner, "group-winner", anyReachable(i, 0, 4))
             << barCell(aCount, pA, "group-a", anyReachable(i, 4, 6))
             << barCell(bCount, pB, "group-b", anyReachable(i, 6, 8))
             << barCell(eliminateCount, pEliminate, "group-eliminate", anyReachable(i, 8, 10))
             << "\n                        <td class=\"avg-rank\">" << fmt2(row.avgRank)
             << "<div class=\"delta-row\">"
             << deltaSpan(row.avgRank - prevAvg, "", false,
                          ("上次 " + fmt2(prevAvg) + " → 本次 " + fmt2(row.avgRank)).c_str())
             << "</div></td>\n"
             << "                    </tr>";
    }

    // 名词解释：把「不可能」和「未出现」的区别写在第一张表下面
    // 整段用 cpp-only 标记包起来：Python 版报告没有这一段，compare_report.py 按标记剥掉后
    // 两版结构骨架才逐字节相同
    std::string reachNote;
    if (reach.analyzed) {
        std::ostringstream ns;
        ns << "            <div class=\"reach-note\">";
        if (reach.mode == ReachMode::MaxFlowBounds) {
            ns << "剩余赛程组合数较大，本页已通过最大流与小分界定理判定必然锁定或彻底无缘的名次；";
        } else {
            ns << "本页已枚举剩余赛程的全部 "
               << formatCount(static_cast<std::int64_t>(reach.states))
               << " 种胜负组合（同胜负组合只算一次）并结合净胜局/平局上下界";
            if (reach.mode == ReachMode::Exact) ns << "及同胜场耦合精确校验";
            ns << "，";
        }
        ns << "标 <b>不可能</b> 的名次是数学上根本达不到的："
           << "模拟多少次都不会出现，和「概率极小、这次没抽到」不是一回事。"
           << "标 <b>未出现/" << simLabel << "</b> 的名次则是理论上有可能、只是这 "
           << formatCount(simCount) << " 次没抽到。"
           << "</div>";
        reachNote = ns.str();
    } else {
        reachNote = "            <div class=\"reach-note\">剩余赛程结构异常或无法分析，" +
                    std::string("本页不做「不可能」标注，0 次一律显示为 未出现/") + simLabel + "。</div>";
    }

    html << "\n                </tbody>\n"
            "            </table>\n"
            "            </div>\n"
            "            <!-- cpp-only:start -->\n" +
            reachNote +
            "\n            <!-- cpp-only:end -->\n"
            "        </div>\n"
            "\n"
            "        <div class=\"card\">\n"
            "            <h2>📈 详细排名概率分布</h2>\n"
            "            <div class=\"prob-scroll\">\n"
            "            <table class=\"rank-table\">\n"
            "                <thead>\n"
            "                    <tr>\n"
            "                        <th>名次</th>";
    for (const TeamRow& row : teamData) {
        html << "\n                        <th>" << upper(teamName(row.index)) << "</th>";
    }
    html << "\n                    </tr>\n"
            "                </thead>\n"
            "                <tbody>";

    for (int j = 0; j < kTeams; ++j) {
        html << "\n                    <tr>\n"
             << "                        <td class=\"team-name\">" << rankLabels[j] << "</td>";
        for (const TeamRow& row : teamData) {
            html << barCell(allRes[row.index][j], prevRes.rankTable[row.index][j], rankBarClasses[j],
                            !reach.analyzed || reach.reach[row.index][j]);
        }
        html << "\n                    </tr>";
    }

    html << "\n                </tbody>\n"
            "            </table>\n"
            "            </div>\n"
            "        </div>\n"
            "\n";
    html << "        <div class=\"card\">\n"
            "            <h2>📊 队伍平均得分</h2>\n"
            "            <div class=\"stat-view-toggle\">\n"
            "                <button type=\"button\" class=\"stat-view-btn active\" data-view=\"avg\" onclick=\"ivlSwitchStatView(this)\">平均分</button>\n"
            "                <button type=\"button\" class=\"stat-view-btn\" data-view=\"ratio\" onclick=\"ivlSwitchStatView(this)\">得失比</button>\n"
            "                <button type=\"button\" class=\"stat-view-btn\" data-view=\"net\" onclick=\"ivlSwitchStatView(this)\">场均净胜分</button>\n"
            "            </div>\n";

    // 名次 → 与「详细排名概率分布」同一套首列渐变（rank-1 / rank-2 / rank-5-6 …）
    const auto rankClass = [](int pos) -> const char* {
        switch (pos) {
            case 0: return "rank-1";   // 金
            case 1: return "rank-2";   // 银
            case 2: return "rank-3";   // 铜
            case 3: return "rank-4";   // 绿
            case 4:
            case 5: return "rank-5-6"; // 天蓝
            case 6:
            case 7: return "rank-7-8"; // 紫
            default: return "rank-9-10";  // 红
        }
    };

    // 三张视图共用同一套表头（列完全相同），只有 rowspan 那一列的文案跟着视图走：0=场均, 1=得失比, 2=场均净胜分
    const auto statsHead = [](int view) -> std::string {
        const char* avgs = (view == 0) ? "求生平均<br>AVGS" : (view == 1 ? "求生得失比<br>RATIOS" : "求生净胜<br>NETS");
        const char* avgh = (view == 0) ? "监管平均<br>AVGH" : (view == 1 ? "监管得失比<br>RATIOH" : "监管净胜<br>NETH");
        const char* both = (view == 0) ? "BO1-3双边平均得分" : (view == 1 ? "BO1-3双边得失比" : "BO1-3双边净胜分");
        const char* avg  = (view == 0) ? "总平均<br>AVG" : (view == 1 ? "总得失比<br>RATIO" : "总净胜<br>NET");
        std::ostringstream os;
        os << "                <colgroup>\n"
           << "                    <col style=\"width: 13%;\">\n"
           << "                    <col span=\"12\" style=\"width: 7.25%;\">\n"
           << "                </colgroup>\n"
           << "                <thead>\n"
           << "                    <tr>\n"
           << "                        <th class=\"th-team\" rowspan=\"2\" data-sort-type=\"rank\" data-col=\"0\" onclick=\"ivlSortBy(this)\">得分情况</th>\n"
           << "                        <th class=\"th-survivor\" colspan=\"3\">求生者BO1-3</th>\n"
           << "                        <th class=\"th-survivor\" rowspan=\"2\" data-sort-type=\"num\" data-col=\"4\" onclick=\"ivlSortBy(this)\">"
           << avgs << "</th>\n"
           << "                        <th class=\"th-hunter\" colspan=\"3\">监管者BO1-3</th>\n"
           << "                        <th class=\"th-hunter\" rowspan=\"2\" data-sort-type=\"num\" data-col=\"8\" onclick=\"ivlSortBy(this)\">"
           << avgh << "</th>\n"
           << "                        <th class=\"th-both\" colspan=\"3\">"
           << both << "</th>\n"
           << "                        <th class=\"th-both\" rowspan=\"2\" data-sort-type=\"num\" data-col=\"12\" onclick=\"ivlSortBy(this)\">"
           << avg << "</th>\n"
           << "                    </tr>\n"
           << "                    <tr>\n"
           << "                        <th class=\"th-survivor\" data-sort-type=\"num\" data-col=\"1\" onclick=\"ivlSortBy(this)\">G1S</th>\n"
           << "                        <th class=\"th-survivor\" data-sort-type=\"num\" data-col=\"2\" onclick=\"ivlSortBy(this)\">G2S</th>\n"
           << "                        <th class=\"th-survivor\" data-sort-type=\"num\" data-col=\"3\" onclick=\"ivlSortBy(this)\">G3S</th>\n"
           << "                        <th class=\"th-hunter\" data-sort-type=\"num\" data-col=\"5\" onclick=\"ivlSortBy(this)\">G1H</th>\n"
           << "                        <th class=\"th-hunter\" data-sort-type=\"num\" data-col=\"6\" onclick=\"ivlSortBy(this)\">G2H</th>\n"
           << "                        <th class=\"th-hunter\" data-sort-type=\"num\" data-col=\"7\" onclick=\"ivlSortBy(this)\">G3H</th>\n"
           << "                        <th class=\"th-both\" data-sort-type=\"num\" data-col=\"9\" onclick=\"ivlSortBy(this)\">G1</th>\n"
           << "                        <th class=\"th-both\" data-sort-type=\"num\" data-col=\"10\" onclick=\"ivlSortBy(this)\">G2</th>\n"
           << "                        <th class=\"th-both\" data-sort-type=\"num\" data-col=\"11\" onclick=\"ivlSortBy(this)\">G3</th>\n"
           << "                    </tr>\n"
           << "                </thead>\n";
        return os.str();
    };

    const bool showRatio = hasRatio();
    const bool showNet = gLeague && gLeague->hasNet;

    // 一张视图的 <tbody>：view=0 场均（0..11），1 得失比（12..23），2 场均净胜分（24..35）。
    // 每列单独归一化：三张视图量纲完全不同，各自现算一套 min/max，不能共用。
    const auto statsTableBody = [&](int view) -> std::string {
        const int base = kStatCols * view;
        double lo[kStatCols];
        double hi[kStatCols];
        for (int c = 0; c < kStatCols; ++c) {
            lo[c] = 0.0;
            hi[c] = 0.0;
            bool first = true;
            for (const TeamRow& row : teamData) {
                const double v = statValue(row.index, base + c);
                if (first || v < lo[c]) lo[c] = v;
                if (first || v > hi[c]) hi[c] = v;
                first = false;
            }
        }
        std::ostringstream os;
        for (const TeamRow& row : teamData) {
            const int i = row.index;
            int pos = 0;
            while (pos < kTeams && teamData[static_cast<std::size_t>(pos)].index != i) ++pos;
            os << "\n                    <tr data-rank=\"" << pos << "\">\n"
               << "                        <td class=\"stat-team " << rankClass(pos) << "\">"
               << upper(teamName(i)) << "</td>";
            for (int c = 0; c < kStatCols; ++c) {
                const char* cls = (c < 4) ? "stat-cell survivor-cell"
                                          : (c < 8 ? "stat-cell hunter-cell" : "stat-cell both-cell");
                const double v = statValue(i, base + c);
                std::string bg;
                // 得失比/场均净胜分缺数据时写 "--"，不涂底色（否则整列 0 会被判成居中黄色）
                const bool hasCell = (view == 0) ? true : (view == 1 ? (showRatio && v > 0.0) : showNet);
                if (hasCell) {
                    const double span = hi[c] - lo[c];
                    const double t = (span > 0.0) ? (v - lo[c]) / span : 0.5;
                    bg = " style=\"background:" + heatColor(t) + "\"";
                }
                const std::string text = (view == 0) ? fmt2(v)
                                                     : (view == 1 ? fmtRatio(v, showRatio) : fmtNet(v, showNet));
                os << "\n                        <td class=\"" << cls << "\" data-v=\"" << shortFloat(v) << "\""
                   << bg << ">" << text << "</td>";
            }
            os << "\n                    </tr>";
        }
        return os.str();
    };

    {
        std::ostringstream avgBody;
        avgBody << statsTableBody(0);
        html << "            <div class=\"table-scroll\" id=\"stat-view-avg\">\n"
             << "            <table class=\"stats-table\">\n"
             << statsHead(0)
             << "                <tbody>"
             << avgBody.str()
             << "\n                </tbody>\n"
             << "            </table>\n"
             << "            </div>\n";

        std::ostringstream ratioBody;
        ratioBody << statsTableBody(1);
        html << "            <div class=\"table-scroll\" id=\"stat-view-ratio\" style=\"display: none;\">\n"
             << "            <table class=\"stats-table\">\n"
             << statsHead(1)
             << "                <tbody>"
             << ratioBody.str()
             << "\n                </tbody>\n"
             << "            </table>\n"
             << "            </div>\n";

        std::ostringstream netBody;
        netBody << statsTableBody(2);
        html << "            <div class=\"table-scroll\" id=\"stat-view-net\" style=\"display: none;\">\n"
             << "            <table class=\"stats-table\">\n"
             << statsHead(2)
             << "                <tbody>"
             << netBody.str()
             << "\n                </tbody>\n"
             << "            </table>\n"
             << "            </div>\n";
    }

    html << "            <div class=\"stats-note\">数值取自 data/stats.txt：按已结束比赛逐半场统计的场均得分"
            "（求生者/监管者各分 BO1-3，AVGS/AVGH 为该角色总场均，G1-G3/AVG 为每局双边场均）；"
            "切到「得失比」则把每个格子换成 "
            "<span style=\"color:#63BE7B\">己方得分 ÷ 对方得分</span>"
            "（0 抓 0 跑 = 0/5，1 抓 1 跑 = 1/3），AVG 即全赛季总得分 ÷ 总失分；"
            "切到「场均净胜分」则显示 "
            "<span style=\"color:#63BE7B\">(总得分 − 总失分) ÷ 半场数</span>"
            "（单半场 -5 ~ +5，基准线严格为 0，与单图胜负线性等价）。"
            "中间数据格按<span style=\"color:#63BE7B\">每列自身的高低</span>着色："
            "<span style=\"color:#F8696B\">红=该列最差</span>、黄=居中、"
            "<span style=\"color:#63BE7B\">绿=该列最好</span>。"
            "点击带 ⇅ 的表头按该列排序，第一列底色始终对应当前排名。</div>\n"
            "        </div>\n"
            "\n"
            "        <div class=\"card\">\n"
            "            <h2>🎯 预测摘要</h2>\n"
            "            <div class=\"summary-grid\">";

    html << "\n                <div class=\"summary-card\" style=\"grid-column: 1 / -1; text-align: center; padding: 30px;\">\n"
            "                    <h3 style=\"color: #333; margin-bottom: 20px;\">📊 晋级分数线预测</h3>\n"
            "                    <div style=\"display: flex; justify-content: center; gap: 24px 60px; flex-wrap: wrap;\">\n"
            "                        <div style=\"color: #333;\">\n"
            "                            <div style=\"font-size: 1.2em; opacity: 0.7;\">胜者组</div>\n"
            "                            <div style=\"font-size: 3.5em; font-weight: 800; color: #4CAF50;\">"
         << fmt2(winnerLine) << "<span style=\"font-size: 0.5em;\">胜</span></div>\n"
            "                            <div class=\"delta-row\" style=\"text-align: center; font-size: 1.4em;\">"
         << deltaSpan(winnerLine - prevRes.winnerLine, "胜", true, "相对上一次模拟的分数线变化")
         << "</div>\n"
            "                        </div>\n"
            "                        <div style=\"color: #333;\">\n"
            "                            <div style=\"font-size: 1.2em; opacity: 0.7;\">附加组A</div>\n"
            "                            <div style=\"font-size: 3.5em; font-weight: 800; color: #FF9800;\">"
         << fmt2(playoffALine) << "<span style=\"font-size: 0.5em;\">胜</span></div>\n"
            "                            <div class=\"delta-row\" style=\"text-align: center; font-size: 1.4em;\">"
         << deltaSpan(playoffALine - prevRes.playoffALine, "胜", true, "相对上一次模拟的分数线变化")
         << "</div>\n"
            "                        </div>\n"
            "                        <div style=\"color: #333;\">\n"
            "                            <div style=\"font-size: 1.2em; opacity: 0.7;\">附加组B</div>\n"
            "                            <div style=\"font-size: 3.5em; font-weight: 800; color: #2196F3;\">"
         << fmt2(playoffBLine) << "<span style=\"font-size: 0.5em;\">胜</span></div>\n"
            "                            <div class=\"delta-row\" style=\"text-align: center; font-size: 1.4em;\">"
         << deltaSpan(playoffBLine - prevRes.playoffBLine, "胜", true, "相对上一次模拟的分数线变化")
         << "</div>\n"
            "                        </div>\n"
            "                    </div>\n"
            "                    <div style=\"color: #666; margin-top: 20px; font-size: 0.9em;\">\n"
            "                        * 分数线 = 相邻名次队伍胜场数的平均值\n"
            "                    </div>\n"
            "                </div>";

    for (const TeamRow& row : teamData) {
        const int i = row.index;
        int mostLikely = 0;
        for (int j = 1; j < kTeams; ++j)
            if (allRes[i][j] > allRes[i][mostLikely]) mostLikely = j;

        const int currentWins = nowScore[i][0];
        const int netWins = nowScore[i][2];
        const std::string netWinsStr = (netWins > 0) ? ("+" + std::to_string(netWins)) : std::to_string(netWins);
        const char* netWinsColor = (netWins > 0) ? "#4CAF50" : ((netWins < 0) ? "#F44336" : "#666");

        html << "\n                <div class=\"summary-card\">\n"
             << "                    <h3>" << upper(teamName(i)) << "</h3>\n"
             << "                    <div style=\"font-size: 1.2em; margin-bottom: 5px;\">当前胜场<span style=\"font-size: 0.75em; color: #888; margin-left: 8px;\">净胜局</span></div>\n"
             << "                    <div class=\"value\" style=\"font-size: 2.5em;\">" << currentWins
             << "<span style=\"font-size: 0.5em; color: " << netWinsColor
             << "; font-weight: normal; margin-left: 8px;\">" << netWinsStr << "</span></div>\n"
             << "                    <div style=\"margin-top: 10px; opacity: 0.9;\">\n"
             << "                        平均位次: <strong>" << fmt2(row.avgRank) << "</strong> "
             << deltaSpan(row.avgRank - avgRankIn(prevRes.rankTable, i), "", false,
                          ("上次 " + fmt2(avgRankIn(prevRes.rankTable, i)) + " → 本次 " + fmt2(row.avgRank)).c_str())
             << "<br>\n"
             << "                        最可能名次: <strong>第" << (mostLikely + 1) << "名</strong>\n"
             << "                    </div>\n"
             << "                </div>";
    }

    html << "\n            </div>\n"
            "        </div>\n"
            "\n"
            "    </div>\n"
            "\n"
            "    <script>\n"
            "        // 差值开关：只在 body 上挂一个 class，所有 .delta 一次性显隐，不逐个改 DOM\n"
            "        (function () {\n"
            "            var input = document.getElementById('delta-toggle-input');\n"
            "            if (!input) return;\n"
            "            var KEY = 'ivl-show-delta';\n"
            "            var saved = null;\n"
            "            try { saved = window.localStorage.getItem(KEY); } catch (e) { saved = null; }\n"
            "            if (saved === '1') input.checked = true;\n"
            "            function apply() {\n"
            "                document.body.classList.toggle('show-delta', input.checked);\n"
            "                try { window.localStorage.setItem(KEY, input.checked ? '1' : '0'); } catch (e) {}\n"
            "            }\n"
            "            input.addEventListener('change', apply);\n"
            "            apply();\n"
            "        })();\n"
            "\n"
            "        // 队伍平均得分表：点表头按该列排序（升序/降序切换），第一列可回到当前排名顺序\n"
            "        // 平均分/得失比两张表各自记状态，互不干扰\n"
            "        var ivlSortState = {};\n"
            "        function ivlSortBy(th) {\n"
            "            var table = th.closest('table');\n"
            "            if (!table) return;\n"
            "            if (!table.ivlKey) {\n"
            "                table.ivlKey = 't' + (ivlSortState.__n = (ivlSortState.__n || 0) + 1);\n"
            "            }\n"
            "            var state = ivlSortState[table.ivlKey] || (ivlSortState[table.ivlKey] = { col: -1, desc: true });\n"
            "            var tbody = table.tBodies[0];\n"
            "            var rows = Array.prototype.slice.call(tbody.rows);\n"
            "            var col = parseInt(th.getAttribute('data-col'), 10);\n"
            "            var kind = th.getAttribute('data-sort-type');\n"
            "            if (state.col === col) state.desc = !state.desc;\n"
            "            else { state.col = col; state.desc = (kind === 'num'); }\n"
            "            var desc = state.desc;\n"
            "            var val = function (tr) {\n"
            "                if (col === 0) return tr.getAttribute('data-rank') | 0;\n"
            "                var cell = tr.cells[col];\n"
            "                var raw = cell ? cell.getAttribute('data-v') : null;\n"
            "                return raw === null ? Number.NEGATIVE_INFINITY : parseFloat(raw);\n"
            "            };\n"
            "            rows.sort(function (a, b) {\n"
            "                var d = val(a) - val(b);\n"
            "                if (d !== 0) return desc ? -d : d;\n"
            "                return ((a.getAttribute('data-rank') | 0) - (b.getAttribute('data-rank') | 0));\n"
            "            });\n"
            "            for (var k = 0; k < rows.length; ++k) tbody.appendChild(rows[k]);\n"
            "            var heads = table.tHead.querySelectorAll('th[data-col]');\n"
            "            for (var h = 0; h < heads.length; ++h) {\n"
            "                heads[h].classList.remove('sorted-asc', 'sorted-desc');\n"
            "                if (parseInt(heads[h].getAttribute('data-col'), 10) === col)\n"
            "                    heads[h].classList.add(desc ? 'sorted-desc' : 'sorted-asc');\n"
            "            }\n"
            "        }\n"
            "        // 平均分 / 得失比 / 场均净胜分视图切换：只切容器的 display，DOM 不重建，排序状态各自保留\n"
            "        function ivlSwitchStatView(btn) {\n"
            "            var view = btn.getAttribute('data-view');\n"
            "            var box = btn.parentNode;\n"
            "            var btns = box.getElementsByTagName('button');\n"
            "            for (var i = 0; i < btns.length; ++i) {\n"
            "                btns[i].className = 'stat-view-btn' + (btns[i] === btn ? ' active' : '');\n"
            "            }\n"
            "            var card = box.parentNode;\n"
            "            var panels = card.getElementsByClassName('table-scroll');\n"
            "            for (var j = 0; j < panels.length; ++j) {\n"
            "                var on = panels[j].id === 'stat-view-' + view;\n"
            "                panels[j].style.display = on ? '' : 'none';\n"
            "            }\n"
            "            try { window.localStorage.setItem('ivl-stat-view', view); } catch (e) {}\n"
            "        }\n"
            "        (function () {\n"
            "            var want = null;\n"
            "            try { want = window.localStorage.getItem('ivl-stat-view'); } catch (e) { want = null; }\n"
            "            if (want !== 'ratio' && want !== 'net') return;\n"
            "            var btn = document.querySelector('.stat-view-btn[data-view=\"' + want + '\"]');\n"
            "            if (btn) ivlSwitchStatView(btn);\n"
            "        })();\n"
            "    </script>\n"
         << ((cond != nullptr && cond->enabled) ? condFooterHtml(*cond) : std::string{})
         << "</body>\n"
            "</html>";

    // 顶部差值开关：插在副标题后面（使用显式占位符 __DELTA_TOGGLE__，说明文字由调用方拼）
    std::string out = html.str();
    const std::string toggleToken = "__DELTA_TOGGLE__";
    const std::size_t subPos = out.find(toggleToken);
    if (subPos != std::string::npos) {
        std::ostringstream toggle;
        toggle << "\n"
               << "        <div class=\"delta-toggle\">\n"
               << "            <label class=\"delta-switch\">\n"
               << "                <input type=\"checkbox\" id=\"delta-toggle-input\">\n"
               << "                <span class=\"delta-switch-track\"></span>\n"
               << "                <span>显示与上次模拟的差值</span>\n"
               << "            </label>\n"
               << "            <span class=\"delta-toggle-hint\">" << compareLabel << "</span>\n"
               << "        </div>\n";
        out.replace(subPos, toggleToken.size(), toggle.str());
    }

    // 副标题里的模拟次数（模板里是占位符，避免写死成 100000）
    const std::string token = "__SIMCOUNT__";
    for (std::size_t pos = out.find(token); pos != std::string::npos; pos = out.find(token, pos)) {
        const std::string rep = formatCount(simCount);
        out.replace(pos, token.size(), rep);
        pos += rep.size();
    }
    return out;
}

// ---------------------------------------------------------------------------
// 控制台摘要（对应脚本末尾的逐队打印）
// ---------------------------------------------------------------------------
std::string formatTeamLine(int i, const RankMatrix allRes, std::int64_t simCount, const std::string& simLabel) {
    auto groupSum = [&](int a, int b) {
        std::int64_t s = 0;
        for (int j = a; j < b; ++j) s += allRes[i][j];
        return s;
    };

    std::ostringstream os;
    os << teamName(i) << ' '
       << formatProb(groupSum(0, 4), simCount, simLabel) << ' '
       << formatProb(groupSum(4, 6), simCount, simLabel) << ' '
       << formatProb(groupSum(6, 8), simCount, simLabel) << ' '
       << formatProb(groupSum(8, 10), simCount, simLabel) << ' ';

    double avg = 0.0;
    for (int j = 0; j < kTeams; ++j) avg += static_cast<double>(allRes[i][j]) * (j + 1);
    os << fmt2(avg / static_cast<double>(simCount)) << ' ';

    for (int j = 0; j < kTeams; ++j)
        os << formatProb(allRes[i][j], simCount, simLabel) << ' ';

    return os.str();
}

// ---------------------------------------------------------------------------
// 命令行参数（与 Python 版同名同义；新增开关都是加法）
// ---------------------------------------------------------------------------
struct Options {
    bool noInput = false;
    bool noDiff = false;
    bool noCond = false;
    std::string data = kDefaultData;
    std::string matches = kDefaultMatches;
    std::string scores = "";         // 空 = 按默认规则找 now_score.json
    std::string timelineIn = "";     // --timeline <in> 时间轴批处理模式
    int condSprint = 15;             // --cond-sprint <N>
    int condSamples = 64000;         // --cond-samples <N>
    std::int64_t sim = 100000;
    int threads = 0;                 // 0 = 自动
    std::uint64_t seed = 20260101ull;
    bool selfTest = false;
    bool bench = false;
    bool noPause = false;
    bool interactive = false;
    std::string out = kDefaultReport;
};

struct Specified {
    bool sim = false;
    bool threads = false;
    bool seed = false;
    bool out = false;
    bool matches = false;
    bool scores = false;
};

bool parseIntStrict(const std::string& s, long long& out) {
    if (s.empty()) return false;
    char* endp = nullptr;
    const long long v = std::strtoll(s.c_str(), &endp, 10);
    if (endp == s.c_str() || *endp != '\0') return false;
    out = v;
    return true;
}

bool parseUintStrict(const std::string& s, std::uint64_t& out) {
    if (s.empty() || s[0] == '-') return false;
    char* endp = nullptr;
    const unsigned long long v = std::strtoull(s.c_str(), &endp, 10);
    if (endp == s.c_str() || *endp != '\0') return false;
    out = static_cast<std::uint64_t>(v);
    return true;
}

void printUsage() {
    std::cout <<
        "IVL联赛排名预测分析 (C++ 版)\n"
        "\n"
        "用法: ivlsim [选项]\n"
        "\n"
        "与 Python 版一致的选项:\n"
        "  --no-input            跳过所有交互问答，用 data\\now_score.json 或默认值\n"
        "  --data <路径>         stats 数据文件（默认 data\\stats.txt）\n"
        "  --sim <次数>          模拟次数: " + simChoicesHelp() + "（默认 100000）\n"
        "\n"
        "C++ 版新增:\n"
        "  --matches <路径>      赛程文件，决定模拟哪些对局（默认 data\\remaining_matches.txt）\n"
        "                        用 cpp\\build\\ivltable.exe 生成：10x10 表格里勾选剩余对局\n"
        "  --scores <路径>       积分文件（默认 data\\now_score.json）\n"
        "                        用 cpp\\build\\ivlscore.exe 生成：网页里直接改各队积分\n"
        "  --threads <N>         模拟线程数，0=自动吃满核心（默认 0）\n"
        "  --seed <N>            随机种子（默认 20260101，固定种子可复现）\n"
        "  --out <路径>          报告输出路径（默认 cpp\\out\\ivl_prediction_report.html）\n"
        "  --no-diff             跳过与 .bak 基准的二次对比模拟（提速一半）\n"
        "  --no-cond             跳过 HTML 报告里的「点击格子看达成条件」挖掘\n"
        "  --timeline <路径>     时间轴批处理模式（读取 *.tl.in，写出 JSON 数据包）\n"
        "  --cond-sprint <N>     时间轴模式下为最后 N 场挖掘条件弹窗（0 关闭，默认 15）\n"
        "  --cond-samples <N>    时间轴模式下条件挖掘样本数（默认 64000）\n"
        "  --selftest            自检：概率归一/累积分布/可复现/统计收敛/赛程校验\n"
        "  --bench               单线程 vs 多线程耗时对比\n"
        "  --no-pause            结束时不等按键（默认只在双击运行时等）\n"
        "  --interactive         强制走交互向导\n"
        "  -h, --help            显示本帮助\n"
        "\n"
        "交互式向导:\n"
        "  直接双击 ivlsim.exe（或在控制台不带参数运行）时，会读取上次设置并逐个询问\n"
        "  模拟次数、线程数、赛程文件、报告名、随机种子，最后提示是否修改各队积分。\n"
        "  设置写在 <exe目录>\\ivlsim.ini，当前目录的 ivlsim.conf 优先。\n";
}

bool parseArgs(int argc, char** argv, Options& opt, Specified& spec, int& exitCode) {
    auto needValue = [&](int& i, const char* name) -> const char* {
        if (i + 1 >= argc) {
            std::cerr << "选项 " << name << " 需要一个值\n";
            exitCode = 2;
            return nullptr;
        }
        return argv[++i];
    };

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--no-input") {
            opt.noInput = true;
        } else if (a == "--no-diff") {
            opt.noDiff = true;
        } else if (a == "--no-cond") {
            opt.noCond = true;
        } else if (a == "--data") {
            const char* v = needValue(i, "--data");
            if (!v) return false;
            opt.data = v;
        } else if (a == "--matches") {
            const char* v = needValue(i, "--matches");
            if (!v) return false;
            opt.matches = v;
            spec.matches = true;
        } else if (a == "--scores") {
            const char* v = needValue(i, "--scores");
            if (!v) return false;
            opt.scores = v;
            spec.scores = true;
        } else if (a == "--timeline") {
            const char* v = needValue(i, "--timeline");
            if (!v) return false;
            opt.timelineIn = v;
        } else if (a == "--cond-sprint") {
            const char* v = needValue(i, "--cond-sprint");
            if (!v) return false;
            long long parsedSprint = 0;
            if (!parseIntStrict(v, parsedSprint) || parsedSprint < 0) {
                std::cerr << "参数 --cond-sprint 必须是非负整数\n";
                exitCode = 2;
                return false;
            }
            opt.condSprint = static_cast<int>(parsedSprint);
        } else if (a == "--cond-samples") {
            const char* v = needValue(i, "--cond-samples");
            if (!v) return false;
            long long parsedSamples = 0;
            if (!parseIntStrict(v, parsedSamples) || parsedSamples < 64) {
                std::cerr << "参数 --cond-samples 必须 ≥ 64\n";
                exitCode = 2;
                return false;
            }
            opt.condSamples = static_cast<int>(parsedSamples);
        } else if (a == "--sim") {
            const char* v = needValue(i, "--sim");
            if (!v) return false;
            long long parsedSim = 0;
            if (!parseIntStrict(v, parsedSim) || !isSupportedSim(parsedSim)) {
                std::cerr << "参数 --sim 只能取 " << simChoicesHelp() << "\n";
                exitCode = 2;
                return false;
            }
            opt.sim = parsedSim;
            spec.sim = true;
        } else if (a == "--threads") {
            const char* v = needValue(i, "--threads");
            if (!v) return false;
            long long parsedThreads = 0;
            if (!parseIntStrict(v, parsedThreads) || parsedThreads < 0) {
                std::cerr << "参数 --threads 必须是非负整数\n";
                exitCode = 2;
                return false;
            }
            opt.threads = static_cast<int>(parsedThreads);
            spec.threads = true;
        } else if (a == "--seed") {
            const char* v = needValue(i, "--seed");
            if (!v) return false;
            std::uint64_t parsedSeed = 0;
            if (!parseUintStrict(v, parsedSeed)) {
                std::cerr << "参数 --seed 必须是非负整数\n";
                exitCode = 2;
                return false;
            }
            opt.seed = parsedSeed;
            spec.seed = true;
        } else if (a == "--out") {
            const char* v = needValue(i, "--out");
            if (!v) return false;
            opt.out = v;
            spec.out = true;
        } else if (a == "--selftest") {
            opt.selfTest = true;
        } else if (a == "--bench") {
            opt.bench = true;
        } else if (a == "--no-pause") {
            opt.noPause = true;
        } else if (a == "--interactive") {
            opt.interactive = true;
        } else if (a == "-h" || a == "--help") {
            printUsage();
            exitCode = 0;
            return false;
        } else {
            std::cerr << "未知选项: " << a << "\n";
            printUsage();
            exitCode = 2;
            return false;
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// 交互式向导：把命令行参数改成"没给就问"
// ---------------------------------------------------------------------------
struct SessionConfig {
    std::int64_t sim = 100000;
    std::int64_t threads = 0;
    std::uint64_t seed = 20260101ull;
    std::string out = kDefaultReport;
    std::string data = kDefaultData;
    std::string matches = kDefaultMatches;
    std::string scores = "";
};

std::string defaultReportName(std::int64_t sim) {
    const SimChoice* c = findSimChoice(sim);
    return std::string("ivl_prediction_report") + (c ? c->suffix : "") + ".html";
}

void refreshDefaultReportName(SessionConfig& cfg) {
    for (const SimChoice& c : kSimChoices) {
        if (cfg.out == defaultReportName(c.count)) {
            cfg.out = defaultReportName(cfg.sim);
            return;
        }
    }
}

// 名字是不是"默认名"（裸默认名或任一档位的 _1M/_10M/... 形式）
bool isDefaultReportName(const std::string& name) {
    for (const SimChoice& c : kSimChoices)
        if (name == defaultReportName(c.count)) return true;
    return false;
}

bool loadSessionConfig(SessionConfig& cfg) {
    const char* const candidates[2] = {"ivlsim.conf", "ivlsim.ini"};
    for (const char* name : candidates) {
        const std::string path = findUpwards(name);
        std::ifstream in(path, std::ios::binary);
        if (!in) continue;

        bool any = false;
        std::string line;
        while (std::getline(in, line)) {
            stripBom(line);
            line = trim(line);
            if (line.empty() || line[0] == '#' || line[0] == ';') continue;
            const std::size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            const std::string key = toLowerAscii(trim(line.substr(0, eq)));
            const std::string val = trim(line.substr(eq + 1));
            if (val.empty()) continue;

            long long num = 0;
            std::uint64_t uval = 0;
            if (key == "sim" && parseIntStrict(val, num) && isSupportedSim(num)) { cfg.sim = num; any = true; }
            else if (key == "threads" && parseIntStrict(val, num) && num >= 0) { cfg.threads = num; any = true; }
            else if (key == "seed" && parseUintStrict(val, uval)) { cfg.seed = uval; any = true; }
            else if (key == "out") { cfg.out = val; any = true; }
            else if (key == "data") { cfg.data = val; any = true; }
            else if (key == "matches") { cfg.matches = val; any = true; }
            else if (key == "scores") { cfg.scores = val; any = true; }
        }
        if (any) {
            refreshDefaultReportName(cfg);
            return true;
        }
    }
    return false;
}

bool saveSessionConfig(const SessionConfig& cfg) {
    const std::string path = exeDir() + "ivlsim.ini";
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    out << "# ivlsim 上次运行的设置（自动生成，可删除）\n"
        << "sim=" << cfg.sim << "\n"
        << "threads=" << cfg.threads << "\n"
        << "seed=" << cfg.seed << "\n"
        << "out=" << cfg.out << "\n"
        << "data=" << cfg.data << "\n"
        << "matches=" << cfg.matches << "\n";
    if (!cfg.scores.empty()) out << "scores=" << cfg.scores << "\n";
    return static_cast<bool>(out);
}

std::string ask(const std::string& prompt) {
    std::cout << prompt << ' ' << std::flush;
    std::string line;
    if (!std::getline(std::cin, line)) return {};
    return trim(line);
}

bool interactiveWizard(Options& opt, const Specified& spec) {
    if (opt.noInput || opt.selfTest || opt.bench) return false;
    if (!stdinIsConsole() && !opt.interactive) return false;

    SessionConfig cfg;
    cfg.sim = opt.sim;
    cfg.threads = opt.threads;
    cfg.seed = opt.seed;
    cfg.out = opt.out;
    cfg.data = opt.data;
    cfg.matches = opt.matches;
    cfg.scores = opt.scores;
    const bool cfgLoaded = loadSessionConfig(cfg);

    const unsigned hw = std::max(1u, std::thread::hardware_concurrency());

    std::cout << "\n===== IVL 排名预测（交互模式） =====\n";
    if (cfgLoaded) std::cout << "已载入上次设置（命令行参数优先于它）\n";
    std::cout << "直接回车 = 使用 [ ] 里的默认值；想让脚本无人值守运行请加 --no-input\n\n";

    if (!spec.sim) {
        std::ostringstream prompt;
        prompt << "模拟次数";
        for (int i = 0; i < kSimChoiceCount; ++i) {
            if (i == 3) prompt << "\n          ";
            prompt << "  " << (i + 1) << "=" << kSimChoices[i].cnLabel << "(" << kSimChoices[i].timeHint << ")";
        }
        prompt << "\n          [1-" << kSimChoiceCount << " 或直接输入次数，当前 " << simLabelOf(cfg.sim) << "]:";
        for (;;) {
            const std::string in = ask(prompt.str());
            if (in.empty()) break;
            std::string t = in;
            if (t.size() == 1 && t[0] >= '1' && t[0] <= static_cast<char>('0' + kSimChoiceCount)) {
                const int pick = t[0] - '0';
                t = std::to_string(kSimChoices[pick - 1].count);
            }
            long long v = 0;
            if (!parseIntStrict(t, v)) {
                std::cout << "  请输入 1-" << kSimChoiceCount << "，或直接输入次数（"
                          << simChoicesHelp() << "）\n";
                continue;
            }
            if (!isSupportedSim(v)) {
                std::cout << "  只支持 " << simChoicesHelp() << "\n";
                continue;
            }
            cfg.sim = v;
            refreshDefaultReportName(cfg);
            break;
        }
    }
    opt.sim = cfg.sim;

    if (!spec.threads) {
        for (;;) {
            std::ostringstream q;
            q << "线程数  0=自动（本机 " << hw << " 线程）[当前 "
              << (cfg.threads == 0 ? std::string("0=自动") : std::to_string(cfg.threads)) << "]:";
            const std::string in = ask(q.str());
            if (in.empty()) break;
            long long v = 0;
            if (!parseIntStrict(in, v) || v < 0) {
                std::cout << "  请输入不小于 0 的整数（0 表示自动吃满全部核心）\n";
                continue;
            }
            if (v > static_cast<long long>(hw)) {
                std::cout << "  超出本机 " << hw << " 个硬件线程，已按 " << hw << " 处理\n";
                v = hw;
            }
            cfg.threads = v;
            break;
        }
    }
    opt.threads = static_cast<int>(cfg.threads);

    if (!spec.matches) {
        const std::string in = ask("赛程文件（决定模拟哪些对局）[当前 " + cfg.matches + "]:");
        if (!in.empty()) cfg.matches = in;
    }
    opt.matches = cfg.matches;

    if (!spec.scores) {
        const std::string in = ask("积分文件（默认 " + std::string(kDefaultScore) + "）[当前 "
                                   + (cfg.scores.empty() ? std::string("默认") : cfg.scores) + "]:");
        if (!in.empty()) cfg.scores = (in == "-") ? std::string() : in;
    }
    opt.scores = cfg.scores;

    if (!spec.out) {
        const std::string in = ask("报告文件名 [当前 " + cfg.out + "]:");
        if (!in.empty()) cfg.out = in;
    }
    opt.out = cfg.out;

    if (!spec.seed) {
        const std::string in = ask("随机种子  回车=沿用上次 " + std::to_string(cfg.seed) +
                                   "  输入 r=换新种子  或直接输入数字:");
        if (!in.empty()) {
            if (in == "r" || in == "R") {
                cfg.seed = static_cast<std::uint64_t>(
                    std::chrono::high_resolution_clock::now().time_since_epoch().count());
            } else {
                long long v = 0;
                if (parseIntStrict(in, v) && v >= 0) cfg.seed = static_cast<std::uint64_t>(v);
                else std::cout << "  无效输入，沿用 " << cfg.seed << "\n";
            }
        }
    } else {
        cfg.seed = opt.seed;
    }
    opt.seed = cfg.seed;

    if (!spec.sim || !spec.threads || !spec.out || !spec.seed || !spec.matches || !spec.scores) {
        saveSessionConfig(cfg);
        std::cout << "（以上设置已记住，下次双击直接沿用；要改就删掉 " << exeDir() << "ivlsim.ini）\n";
    }
    std::cout << "\n";

    return launchedFromShell() || consoleWindowVisible() || opt.interactive;
}

// ---------------------------------------------------------------------------
// 积分输入（对应 input_now_score）
// ---------------------------------------------------------------------------
// 积分文件遵循"输入文件"的查找顺序：显式 --scores 优先；
// 否则用了自定义 --data 时跟着数据文件走；再否则在默认位置向上找。
std::string resolveScorePath(const Options& opt) {
    if (!opt.scores.empty()) return resolveDataFile(opt.scores);
    const std::string dataPath = resolveDataFile(opt.data);
    if (opt.data != kDefaultData) return parentDir(dataPath) + kDefaultScore;
    return resolveDataFile(kDefaultScore);
}

bool inputNowScore(const Options& opt, ScoreArray nowScore) {
    const std::string scorePath = resolveScorePath(opt);

    ScoreArray saved{};
    const int matched = loadSavedScoresFrom(scorePath, saved);
    const bool filePresent = fileExists(scorePath);
    const bool complete = (matched == teamCount());
    if (matched > 0) {
        for (int t = 0; t < kTeams; ++t)
            for (int c = 0; c < 4; ++c) nowScore[t][c] = saved[t][c];
    } else {
        fillDefaultScores(nowScore);
    }

    // 文件在、但队名没全部对上（典型：某支队改过名，积分文件与 stats.txt 用了新旧两个名字）：
    // 这种情况绝不能回写 —— 一写就会把对不上的那些队整条抹掉，等于静默丢战绩。只警告、不写。
    const bool unreadable = filePresent && !complete;
    const auto warnUnreadable = [&]() {
        std::cout << "警告: " << absolutePath(scorePath) << " 存在，但只匹配到 " << matched << "/"
                  << teamCount() << " 支队伍（多半是队名对不上：某队改过名，两边用了不同名字）。\n"
                  << "      本次按已读到的部分计算，且**不覆盖**该文件；"
                  << "要用它请先运行 cpp\\build\\ivlscore.exe 面板把队名改一致。\n\n";
    };

    if (opt.noInput || opt.bench) {
        if (unreadable) {
            warnUnreadable();
            return true;
        }
        std::cout << "使用已保存的积分数据\n\n";
        if (!filePresent) saveScores(nowScore, scorePath);
        return true;
    }

    std::cout << "请输入各队伍当前积分 (格式: 胜场 败场 净胜局 平局记录)\n";
    std::cout << "直接按回车使用上次保存的值\n\n";

    bool typed = false;
    for (int t = 0; t < teamCount(); ++t) {
        std::cout << upper(teamName(t)) << " [" << nowScore[t][0] << ' ' << nowScore[t][1] << ' '
                  << nowScore[t][2] << ' ' << nowScore[t][3] << "]: " << std::flush;

        std::string line;
        if (!std::getline(std::cin, line)) line.clear();
        line = trim(line);
        if (line.empty()) continue;

        const std::vector<std::string> toks = splitWhitespace(line);
        if (toks.size() != 4) {
            std::cout << "  格式错误，使用上次保存的值\n";
            continue;
        }
        int vals[4];
        bool ok = true;
        for (int c = 0; c < 4; ++c) {
            char* endp = nullptr;
            const long v = std::strtol(toks[c].c_str(), &endp, 10);
            if (endp == toks[c].c_str() || *endp != '\0') { ok = false; break; }
            vals[c] = static_cast<int>(v);
        }
        if (!ok) {
            std::cout << "  输入错误，使用上次保存的值\n";
            continue;
        }
        for (int c = 0; c < 4; ++c) nowScore[t][c] = vals[c];
        typed = true;
    }

    if (unreadable && !typed) {
        warnUnreadable();
        return true;
    }
    saveScores(nowScore, scorePath);
    std::cout << "\n积分数据已自动保存: " << absolutePath(scorePath) << "\n\n";
    return true;
}

// ---------------------------------------------------------------------------
// 自检（--selftest）
// ---------------------------------------------------------------------------
int selfTest(const Options& opt, int& checks, int& failures) {
    auto report = [&](const char* name, bool pass, const std::string& detail) {
        ++checks;
        if (!pass) ++failures;
        std::cout << "  [" << (pass ? "PASS" : "FAIL") << "] " << name;
        if (!detail.empty()) std::cout << " — " << detail;
        std::cout << "\n";
    };

    const League& league = *gLeague;
    const int nTeams = league.count();
    const std::string dataPath = resolveDataFile(opt.data);
    std::cout << "自检数据: " << dataPath << "（" << nTeams << " 支队伍）\n";
    report("stats 文件解析出 10 支队伍", nTeams == kTeams, "实际 " + std::to_string(nTeams));

    // --- 赛程文件：唯一的对局来源 ---
    const std::string matchesPath = resolveDataFile(opt.matches);
    const MatchLoadReport mrep = loadMatchFile(matchesPath, league);
    const MatchList matches = mrep.matches;
    std::cout << "自检赛程: " << matchesPath << "（" << matches.size() << " 场）\n";

    report("赛程文件存在且有对局", mrep.fileFound && !matches.empty(),
           mrep.fileFound ? ("已读到 " + std::to_string(matches.size()) + " 场")
                          : "找不到文件（用 cpp\\ivltable.exe 生成）");
    report("赛程里没有未知队名", mrep.unknownTeams.empty(),
           mrep.unknownTeams.empty() ? "全部队名都能在 stats 里找到"
                                     : ("未知队名 " + std::to_string(mrep.unknownTeams.size()) + " 处"));
    report("赛程里没有自对阵/重复", mrep.selfMatches.empty() && mrep.duplicates.empty(),
           "自我对阵 " + std::to_string(mrep.selfMatches.size()) +
               " 处，重复 " + std::to_string(mrep.duplicates.size()) + " 处");
    {
        std::string missing;
        for (int t = 0; t < nTeams; ++t) {
            bool seen = false;
            for (const auto& m : matches)
                if (m.first == t || m.second == t) { seen = true; break; }
            if (!seen) missing += (missing.empty() ? "" : ", ") + league.names[static_cast<std::size_t>(t)];
        }
        report("每支队伍在赛程里至少出现一次", missing.empty(),
               missing.empty() ? "全部队伍都参赛" : ("缺席: " + missing));
    }

    // 与主流程同一条预处理链路
    ResultTable table;
    std::memset(table, 0, sizeof(table));
    for (const auto& m : matches) {
        simBo3(league.stats[static_cast<std::size_t>(m.first)].data(),
               league.stats[static_cast<std::size_t>(m.second)].data(),
               table[m.first][m.second]);
    }
    CumTable cum{};
    flattenCumulative(table, matches, cum);

    // 路径解析：--scores 显式指定优先；--data 指向别处时积分跟着数据文件走
    const std::string resolvedData = dataPath;
    const std::string resolvedScore = resolveScorePath(opt);
    {
        bool ok = true;
        if (!opt.scores.empty()) ok = (resolvedScore == resolveDataFile(opt.scores));
        else if (opt.data != kDefaultData) ok = (resolvedScore == parentDir(resolvedData) + kDefaultScore);
        report("积分文件路径解析正确", ok,
               "data=" + resolvedData + " → score=" + resolvedScore +
                   (opt.scores.empty() ? "" : "（--scores 显式指定）"));
    }

    ScoreArray scores{};
    fillDefaultScores(scores);
    const int scoreMatched = loadSavedScoresFrom(resolvedScore, scores);
    report("now_score.json 可读（缺失时回落到全 0）", true,
           scoreMatched == teamCount()
               ? "已载入存档积分"
               : (scoreMatched == 0 ? "使用默认全 0 积分"
                                    : ("只匹配到 " + std::to_string(scoreMatched) + "/" +
                                       std::to_string(teamCount()) + " 支队伍（队名对不上，运行时会拒绝回写）")));

    // --- 1. 概率归一：所有两两对阵都要是全概率分布（与赛程无关） ---
    double maxErr = 0.0;
    for (int i = 0; i < nTeams; ++i) {
        for (int j = i + 1; j < nTeams; ++j) {
            MatchResult res;
            simBo3(league.stats[static_cast<std::size_t>(i)].data(),
                   league.stats[static_cast<std::size_t>(j)].data(), res);
            double sum = 0.0;
            for (int a = 0; a < kNb; ++a)
                for (int b = 0; b < kRounds; ++b)
                    for (int c = 0; c < kDetails; ++c) sum += res[a][b][c];
            maxErr = std::max(maxErr, std::fabs(sum - 1.0));
        }
    }
    {
        std::ostringstream os;
        os << nTeams * (nTeams - 1) / 2 << " 组对阵的 sim_bo3 概率和最大偏差 "
           << std::scientific << std::setprecision(2) << maxErr;
        report("sim_bo3 概率归一 (偏差 < 1e-9)", maxErr < 1e-9, os.str());
    }

    // --- 2. 累积分布单调、末项为 1 ---
    {
        bool monotone = true;
        double worstEndErr = 0.0;
        for (const auto& m : matches) {
            double prev = -1.0;
            const double* c = cum[m.first][m.second];
            for (int k = 0; k < kDetailCount; ++k) {
                if (c[k] < prev - 1e-15) { monotone = false; break; }
                prev = c[k];
            }
            worstEndErr = std::max(worstEndErr, std::fabs(c[kDetailCount - 1] - 1.0));
        }
        report("累积分布单调且末项为 1", monotone && worstEndErr < 1e-9, "（70 维前缀和）");
    }

    // --- 3. 同一 (seed, threads) 逐位可复现 ---
    const std::int64_t nSmall = 40000;
    const SimOutput a1 = runSimulation(cum, matches, scores, nSmall, 1, opt.seed);
    const SimOutput a2 = runSimulation(cum, matches, scores, nSmall, 1, opt.seed);
    const SimOutput p1 = runSimulation(cum, matches, scores, nSmall, 8, opt.seed);
    const SimOutput p2 = runSimulation(cum, matches, scores, nSmall, 8, opt.seed);

    bool repeatable = true;
    std::int64_t total = 0;
    for (int t = 0; t < nTeams; ++t) {
        for (int p = 0; p < nTeams; ++p) {
            if (a1.rankTable[t][p] != a2.rankTable[t][p]) repeatable = false;
            if (p1.rankTable[t][p] != p2.rankTable[t][p]) repeatable = false;
            total += a1.rankTable[t][p];
        }
    }
    report("同参重复运行逐位一致（1 线程 / 8 线程各两次）", repeatable,
           "n=" + std::to_string(nSmall) + "，seed=" + std::to_string(opt.seed));
    report("排名表总和 == 模拟次数 x 队数", total == nSmall * nTeams,
           std::to_string(total) + " vs " + std::to_string(nSmall * nTeams));

    // --- 4. 单线程与多线程统计一致 ---
    {
        double maxDev = 0.0;
        for (int t = 0; t < nTeams; ++t)
            for (int p = 0; p < nTeams; ++p) {
                const double d = std::fabs(static_cast<double>(a1.rankTable[t][p]) -
                                           static_cast<double>(p1.rankTable[t][p])) /
                                 static_cast<double>(nSmall);
                maxDev = std::max(maxDev, d);
            }
        std::ostringstream os;
        os << "1 线程 vs 8 线程（各 " << formatCount(nSmall) << " 次）格点最大偏差 "
           << std::fixed << std::setprecision(2) << (maxDev * 100.0) << "%";
        report("多线程与单线程统计一致 (<1%)", maxDev < 0.01, os.str());
    }

    // --- 5. 每个位次列和 == 模拟次数 ---
    {
        bool colOk = true;
        for (int p = 0; p < nTeams; ++p) {
            std::int64_t colSum = 0;
            for (int t = 0; t < nTeams; ++t) colSum += a1.rankTable[t][p];
            if (colSum != nSmall) { colOk = false; break; }
        }
        report("每个位次列和 == 模拟次数", colOk, "共 " + std::to_string(nTeams) + " 个位次");
    }

    // --- 6. 独立重复模拟收敛 ---
    {
        const std::int64_t n = 100000;
        const SimOutput a = runSimulation(cum, matches, scores, n, 8, 111);
        const SimOutput b = runSimulation(cum, matches, scores, n, 8, 222);

        double maxDev = 0.0;
        for (int t = 0; t < nTeams; ++t)
            for (int p = 0; p < nTeams; ++p) {
                const double pa = static_cast<double>(a.rankTable[t][p]) / static_cast<double>(n);
                const double pb = static_cast<double>(b.rankTable[t][p]) / static_cast<double>(n);
                maxDev = std::max(maxDev, std::fabs(pa - pb));
            }
        std::ostringstream os;
        os << "两组独立 100k 模拟的最大偏差 " << std::fixed << std::setprecision(4)
           << (maxDev * 100.0) << "%";
        report("独立重复模拟收敛一致 (<1%)", maxDev < 0.01, os.str());
    }

    // --- 7. 空赛程走确定性排名分支 ---
    {
        MatchList empty;
        const SimOutput det = runSimulation(cum, empty, scores, 1000, 4, opt.seed);
        std::int64_t rowTotal = 0;
        for (int t = 0; t < nTeams; ++t)
            for (int p = 0; p < nTeams; ++p) rowTotal += det.rankTable[t][p];
        report("空赛程走确定性排名分支", rowTotal == 1000 * nTeams,
               "行和 " + std::to_string(rowTotal));
    }

    // --- 8. 概率显示三档（count>=10 出百分比、<10 出次数；进位时少留一位） ---
    {
        struct ProbCase { std::int64_t count; std::int64_t sim; const char* expect; };
        const ProbCase cases[] = {
            {10000000, 10000000, "100.00%"},
            {2025000,  10000000, "20.25%"},       // 两位小数
            {1000,     10000000, "0.01%"},        // 正好压在 0.01%
            {999,      10000000, "0.01%"},        // 0.00999% 四舍五入进位 → 少留一位
            {400,      10000000, "0.004%"},       // 1 位有效数字
            {30,       10000000, "0.0003%"},      // 再低一档
            {10,       10000000, "0.0001%"},      // 百分比下限（count=10）
            {9,        10000000, "9次/10M"},      // count<10 → 次数
            {0,        10000000, "未出现/10M"},
            {10,       1000000000, "0.000001%"},  // 1B 档位
            {9,        1000000000, "9次/1B"},
            {0,        1000000000, "未出现/1B"},
            {9,        100000,   "9次/100k"},
        };
        int bad = 0;
        std::string firstBad;
        for (const ProbCase& p : cases) {
            const std::string got = formatProb(p.count, p.sim, simShortLabel(p.sim));
            if (got != p.expect) {
                ++bad;
                if (firstBad.empty())
                    firstBad = std::to_string(p.count) + "/" + std::to_string(p.sim) +
                               " 得到 " + got + "，应为 " + p.expect;
            }
        }
        const int nCases = static_cast<int>(sizeof(cases) / sizeof(cases[0]));
        report("概率显示三档格式正确", bad == 0,
               bad == 0 ? (std::to_string(nCases) + " 个样例全部匹配")
                        : (std::to_string(bad) + " 个样例不符，首个: " + firstBad));
    }

    // --- 9. 结构可达性的显示文案：「不可能」只在 reachable=false 时出现 ---
    {
        struct CellCase { std::int64_t count; bool reachable; const char* expect; };
        const CellCase cases[] = {
            {0, false, "不可能"},
            {0, true,  "未出现/1B"},
            {9, true,  "9次/1B"},
            {1000000, true, "0.10%"},
        };
        int bad = 0;
        std::string firstBad;
        for (const CellCase& c : cases) {
            const std::string got = formatProbCell(c.count, 1000000000, "1B", c.reachable);
            if (got != c.expect) {
                ++bad;
                if (firstBad.empty())
                    firstBad = "count=" + std::to_string(c.count) +
                               (c.reachable ? " 可达" : " 不可达") +
                               " 得到 " + got + "，应为 " + c.expect;
            }
        }
        const int nCases = static_cast<int>(sizeof(cases) / sizeof(cases[0]));
        report("「不可能」显示文案正确", bad == 0,
               bad == 0 ? (std::to_string(nCases) + " 个样例全部匹配")
                        : (std::to_string(bad) + " 个样例不符，首个: " + firstBad));
    }

    // --- 10. 结构可达性本身：模拟命中的格子必须全部可达（否则会误标「不可能」） ---
    {
        // (a) 空赛程：每个队只能落在确定性名次上
        MatchList empty;
        const ReachResult rEmpty = computeReachable(scores, empty);
        int reachableCells = 0;
        for (int t = 0; t < nTeams; ++t)
            for (int p = 0; p < nTeams; ++p)
                if (rEmpty.reach[t][p]) ++reachableCells;
        report("空赛程每队只有唯一可达名次", rEmpty.analyzed && reachableCells == nTeams,
               "可达格数 " + std::to_string(reachableCells) + "（应为 " + std::to_string(nTeams) + "）");

        // (b) 真实赛程：枚举可达性，再跑一次小模拟，逐格核对「有命中 → 必可达」
        const ReachResult r = computeReachable(scores, matches);
        std::ostringstream os;
        os << "状态 " << formatCount(static_cast<std::int64_t>(r.states))
           << " 个，analyzed=" << (r.analyzed ? "true" : "false");
        if (r.analyzed) {
            const SimOutput probe = runSimulation(cum, matches, scores, 200000, 8, opt.seed);
            int hit = 0, miss = 0, impossibleCells = 0;
            std::string firstMiss;
            for (int t = 0; t < nTeams; ++t) {
                for (int p = 0; p < nTeams; ++p) {
                    if (!r.reach[t][p]) ++impossibleCells;
                    if (probe.rankTable[t][p] > 0) {
                        ++hit;
                        if (!r.reach[t][p]) {
                            ++miss;
                            if (firstMiss.empty())
                                firstMiss = std::string(league.names[static_cast<std::size_t>(t)]) +
                                            " 第" + std::to_string(p + 1) + "名";
                        }
                    }
                }
            }
            os << "，不可能格 " << impossibleCells << "，模拟命中 " << hit << " 格"
               << "（层次2精修 " << r.refinedImpossible << " 格）";
            report("模拟命中的名次一定被判为可达", miss == 0,
                   miss == 0 ? os.str() : (os.str() + "；误判 " + std::to_string(miss) + " 格，首个: " + firstMiss));

            // (c) 层次 3（MaxFlow）对真实赛程的保守完备性：真可达格绝不能被误杀
            const ReachResult rMF = computeReachableMaxFlow(scores, matches);
            int mfMiss = 0;
            for (int t = 0; t < nTeams; ++t) {
                for (int p = 0; p < nTeams; ++p) {
                    if (r.reach[t][p] && !rMF.reach[t][p]) ++mfMiss;
                }
            }
            report("层次3(最大流兜底)对真实赛程不漏判可达格",
                   rMF.analyzed && rMF.mode == ReachMode::MaxFlowBounds && mfMiss == 0,
                   "误杀 " + std::to_string(mfMiss) + " 格");
        } else {
            report("可达性枚举未超上限（超限则报告不标「不可能」）", false, os.str());
        }

        // (d) 层次 1 专项：同胜场 (nw, dc) 上下界收紧
        {
            ScoreArray sc1{};
            sc1[0][0] = 5; sc1[0][2] = 4;
            sc1[1][0] = 4; sc1[1][2] = -4;
            const MatchList m1 = {{0, 2}, {1, 3}};
            const ReachResult r1 = computeReachable(sc1, m1);
            const bool ok1 = r1.analyzed && r1.reach[0][0] && !r1.reach[0][1] &&
                             !r1.reach[1][0] && r1.reach[1][1];
            report("层次1：(nw,dc)上下界正确拦截不可能反超", ok1,
                   ok1 ? "Team0稳居第1，Team1不可能第1" : "边界判定不符合预期");
        }

        // (e) 层次 2 专项：多队零和耦合精确消除灰区假可达
        {
            ScoreArray sc2{};
            sc2[0][0] = 5; sc2[0][2] = 0;  sc2[0][3] = 0;
            sc2[1][0] = 4; sc2[1][2] = -2; sc2[1][3] = 1;
            sc2[2][0] = 5; sc2[2][2] = 0;  sc2[2][3] = 0;
            const MatchList m2 = {{1, 2}};
            const ReachResult r2 = computeReachable(sc2, m2);
            const bool ok2 = r2.analyzed && r2.mode == ReachMode::Exact &&
                             r2.reach[0][0] && r2.reach[0][1] && !r2.reach[0][2] &&
                             r2.refinedImpossible >= 1;
            report("层次2：零和耦合精确消除假可达名次", ok2,
                   "refinedImpossible=" + std::to_string(r2.refinedImpossible) +
                       (r2.reach[0][2] ? "（未拦截第3名）" : "（已拦截第3名）"));
        }

        // (f) 层次 3 专项：大场次最大流正确锁定第1/第10与出局名次
        {
            ScoreArray sc3{};
            sc3[0][0] = 20;
            for (int u = 1; u <= 7; ++u) sc3[u][0] = 5;
            sc3[8][0] = 0;
            sc3[9][0] = 0;
            sc3[9][2] = -20;  // 净胜局 -20，绝不可能靠小分反超 0 胜且最多输 2 场的 Team8
            MatchList m3;
            for (int a = 1; a <= 8; ++a)
                for (int b = a + 1; b <= 8; ++b)
                    if (!(b == 8 && a > 2)) m3.emplace_back(a, b);  // Team 8 仅剩 2 场，Teams 1..7 满循环
            const ReachResult r3 = computeReachableMaxFlow(sc3, m3);
            const bool topLocked = r3.reach[0][0] && !r3.reach[0][1];
            const bool elimTop4  = !r3.reach[8][0] && !r3.reach[8][1] && !r3.reach[8][2] && !r3.reach[8][3];
            const bool botLocked = r3.reach[9][9] && !r3.reach[9][8];
            report("层次3：大场次最大流正确锁定前4/淘汰名次",
                   r3.analyzed && topLocked && elimTop4 && botLocked,
                   std::string("topLocked=") + (topLocked ? "1" : "0") +
                       " elimTop4=" + (elimTop4 ? "1" : "0") +
                       " botLocked=" + (botLocked ? "1" : "0"));
        }
    }

    // --- 11. 报告「队伍平均得分」表：stats.txt 的 12 列必须完整载入 ---
    {
        bool shapeOk = (league.full.size() == league.stats.size());
        std::string firstBad;
        for (std::size_t t = 0; t < league.full.size(); ++t) {
            // 前 3 列（求生者 BO1-3）与第 5-7 列（监管者 BO1-3）是模拟实际消费的 6 个值
            const std::array<double, 6>& s = league.stats[t];
            const std::array<double, kStatCells>& f = league.full[t];
            const double back[6] = {f[0], f[1], f[2], f[4], f[5], f[6]};
            for (int k = 0; k < 6; ++k) {
                if (std::fabs(s[static_cast<std::size_t>(k)] - back[k]) > 1e-12) {
                    shapeOk = false;
                    if (firstBad.empty())
                        firstBad = league.names[t] + " 第" + std::to_string(k) + " 列不一致";
                }
            }
            // 派生列自洽检查：总平均 AVG 应落在 [0,5]；双边平均 = (求生+监管)/2
            if (f[11] < 0.0 || f[11] > 5.0) {
                shapeOk = false;
                if (firstBad.empty()) firstBad = league.names[t] + " 总平均越界 " + fmt2(f[11]);
            }
        }
        report("stats.txt 12 列完整载入且与模拟口径一致", shapeOk,
               shapeOk ? (std::to_string(league.full.size()) + " 支队伍 × 12 列")
                       : ("首个问题: " + firstBad));
    }

    // --- 12. 得分表的排序元数据齐全（每行 36 个数值 id：12 场均 + 12 得失比 + 12 场均净胜分） ---
    {
        std::ostringstream os;
        std::size_t rows = 0, cells = 0;
        bool ratioOk = true;
        bool netOk = true;
        std::string firstBad, firstBadNet;
        for (std::size_t t = 0; t < league.full.size(); ++t) {
            if (league.full[t].size() == static_cast<std::size_t>(kStatCells)) {
                ++rows;
                cells += static_cast<std::size_t>(kStatCells);
            }
            // 中 12 列（得失比）要么全 0（老格式没有这份数据），要么每一项都落在 (0,5]：
            // 半场得分上限 5（四跑/四杀），所以「己方 ÷ 对方」不可能超过 5，为 0 说明分母为 0。
            int positives = 0;
            for (int c = kStatCols; c < kStatCols * 2; ++c) {
                const double v = league.full[t][static_cast<std::size_t>(c)];
                if (v > 0.0) ++positives;
                if (v < 0.0 || v > 5.0 + 1e-9) {
                    ratioOk = false;
                    if (firstBad.empty()) firstBad = league.names[t] + " 得失比越界 " + fmt2(v);
                }
            }
            if (positives != 0 && positives != kStatCols) {
                ratioOk = false;
                if (firstBad.empty()) firstBad = league.names[t] + " 得失比列不完整";
            }
            // 后 12 列（场均净胜分）应全部落在 [-5, +5]
            for (int c = kStatCols * 2; c < kStatCells; ++c) {
                const double v = league.full[t][static_cast<std::size_t>(c)];
                if (v < -5.0 - 1e-9 || v > 5.0 + 1e-9) {
                    netOk = false;
                    if (firstBadNet.empty()) firstBadNet = league.names[t] + " 场均净胜分越界 " + fmt2(v);
                }
            }
        }
        os << rows << " 行 / " << cells << " 个数值格";
        report("得分表数据行完整（每行 36 列）", rows == static_cast<std::size_t>(nTeams), os.str());
        report("得失比 12 列都在 (0,5] 且整块存在", ratioOk,
               ratioOk ? "10 支队伍 × 12 列得失比" : ("首个问题: " + firstBad));
        report("场均净胜分 12 列都在 [-5,+5]", netOk && league.hasNet,
               (netOk && league.hasNet) ? "10 支队伍 × 12 列场均净胜分"
                                        : (!league.hasNet ? "stats.txt 缺少后 12 列场均净胜分" : ("首个问题: " + firstBadNet)));
    }

    // --- 13. 得分表热力色：端点取官方三色刻度，且红→绿单调 ---
    {
        bool ok = true;
        std::string firstBad;
        const auto expectHex = [&](double t, const char* want) {
            const std::string got = heatColor(t);
            if (got != want) {
                ok = false;
                if (firstBad.empty()) firstBad = "t=" + fmt2(t) + " 得到 " + got + "，应为 " + want;
            }
        };
        expectHex(0.0, "#F8696B");   // 红
        expectHex(0.5, "#FFEB84");   // 黄
        expectHex(1.0, "#63BE7B");   // 绿
        expectHex(-1.0, "#F8696B");  // 越界夹到红
        expectHex(2.0, "#63BE7B");   // 越界夹到绿
        // 两段线性：t<=0.5 在 红→黄 间插值，t>0.5 在 黄→绿 间插值。
        // 注意单个通道并不单调（绿通道在黄处达到峰值 235、红通道在黄处达到峰值 255），
        // 所以这里逐点独立重算期望值来比对，而不是断言通道单调。
        const double kRedC[3] = {248.0, 105.0, 107.0};
        const double kYelC[3] = {255.0, 235.0, 132.0};
        const double kGrnC[3] = {99.0, 190.0, 123.0};
        for (int k = 0; k <= 20 && ok; ++k) {
            const double t = k / 20.0;
            const double* from = t <= 0.5 ? kRedC : kYelC;
            const double* to = t <= 0.5 ? kYelC : kGrnC;
            const double u = t <= 0.5 ? t * 2.0 : (t - 0.5) * 2.0;
            char want[8];
            std::snprintf(want, sizeof(want), "#%02X%02X%02X",
                          static_cast<int>(from[0] + (to[0] - from[0]) * u + 0.5),
                          static_cast<int>(from[1] + (to[1] - from[1]) * u + 0.5),
                          static_cast<int>(from[2] + (to[2] - from[2]) * u + 0.5));
            const std::string got = heatColor(t);
            if (got != want) {
                ok = false;
                firstBad = "t=" + fmt2(t) + " 得到 " + got + "，应为 " + want;
            }
        }
        report("得分表热力色端点正确且分段线性", ok, ok ? "端点 #F8696B / #FFEB84 / #63BE7B，21 个采样点与两段线性插值逐位相同" : firstBad);
    }

    // --- 14. 条件挖掘引擎：140 格完整覆盖、不可达/锁定/必然路径语义自洽 ---
    {
        const SimOutput probe = runSimulation(cum, matches, scores, 200000, 8, opt.seed);
        const ReachResult r = computeReachable(scores, matches, &probe.rankTable);
        const ConditionReport cond = analyzeConditions(cum, matches, scores, probe.rankTable, r, 200000, "200k", opt.seed);
        bool ok = cond.enabled && cond.samples == kCondSamples;
        int cellCnt = 0, normalCnt = 0, impCnt = 0, lockCnt = 0, rareCnt = 0;
        std::string badReason;
        const int gRanges[4][2] = {{0, 3}, {4, 5}, {6, 7}, {8, 9}};

        auto checkCell = [&](int t, int loP, int hiP, const CellCondition& c) {
            ++cellCnt;
            if (c.mainProb.empty()) {
                ok = false;
                if (badReason.empty()) badReason = "存在 mainProb 为空的格子";
                return;
            }
            bool anyIn = false, anyOut = false;
            if (r.analyzed) {
                for (int p = 0; p < nTeams; ++p) {
                    if (!r.reach[t][p]) continue;
                    if (p >= loP && p <= hiP) anyIn = true;
                    else anyOut = true;
                }
            } else {
                anyIn = true;
                anyOut = true;
            }
            if (c.kind == "impossible") {
                ++impCnt;
                if (anyIn || c.msg.empty()) {
                    ok = false;
                    if (badReason.empty()) badReason = "impossible 判定与可达性或文案矛盾";
                }
            } else if (c.kind == "locked") {
                ++lockCnt;
                if (!anyIn || anyOut || c.msg.empty()) {
                    ok = false;
                    if (badReason.empty()) badReason = "locked 判定与可达性或文案矛盾";
                }
            } else if (c.kind == "rare") {
                ++rareCnt;
                if (!anyIn || c.msg.empty()) {
                    ok = false;
                    if (badReason.empty()) badReason = "rare 判定缺少说明或标记了不可达格";
                }
            } else if (c.kind == "normal") {
                ++normalCnt;
                for (const CondPath& pt : c.paths) {
                    if (pt.certain && pt.hitRatePct < 99.89) {
                        ok = false;
                        if (badReason.empty()) badReason = "certain 路径达成率低于 99.9%";
                    }
                }
            } else {
                ok = false;
                if (badReason.empty()) badReason = "未知 kind: " + c.kind;
            }
        };

        for (int t = 0; t < nTeams; ++t) {
            for (int g = 0; g < 4; ++g)
                checkCell(t, gRanges[g][0], gRanges[g][1], cond.teams[static_cast<std::size_t>(t)].groups[static_cast<std::size_t>(g)]);
            for (int p = 0; p < nTeams; ++p)
                checkCell(t, p, p, cond.teams[static_cast<std::size_t>(t)].ranks[static_cast<std::size_t>(p)]);
        }
        if (cellCnt != nTeams * (4 + nTeams)) {
            ok = false;
            badReason = "格子总数不对: " + std::to_string(cellCnt);
        }
        std::ostringstream detail;
        detail << cellCnt << " 格（常规 " << normalCnt << " / 锁定 " << lockCnt
               << " / 极罕见 " << rareCnt << " / 不可能 " << impCnt << "）";
        report("条件挖掘引擎 140 格完整且语义自洽", ok, ok ? detail.str() : badReason);
    }

    // --- 15. 时间轴多赛制分组 & 降采样条件挖掘 + stateCap 可达性 ---
    {
        const SimOutput probe = runSimulation(cum, matches, scores, 100000, 8, opt.seed);
        const ReachResult rCap = computeReachable(scores, matches, &probe.rankTable, 200000);
        const std::vector<CondGroupDef> fmt6Groups = {
            {0, 3, "胜者组（前 4 名）"},
            {4, 5, "败者组（第 5–6 名）"},
            {6, 9, "淘汰区（第 7–10 名）"},
        };
        const ConditionReport cond6 = analyzeConditions(cum, matches, scores, probe.rankTable, rCap,
                                                        100000, "100k", opt.seed, fmt6Groups, 6400);
        bool ok6 = cond6.enabled && cond6.samples == 6400 && rCap.analyzed;
        for (int t = 0; t < nTeams && ok6; ++t) {
            if (cond6.teams[static_cast<std::size_t>(t)].groups.size() != 3) ok6 = false;
        }
        report("时间轴 3 分组赛制(fmt_6)与降采样条件引擎自洽", ok6,
               ok6 ? "30 分组格 + 100 名次格, samples=6400" : "分组数或样本数不匹配");
    }

    return failures == 0 ? 0 : 1;
}

// ---------------------------------------------------------------------------
// 计时基准（--bench）
// ---------------------------------------------------------------------------
void runBench(const Options& opt, const CumTable cum, const MatchList& matches, const ScoreArray scores) {
    const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
    std::cout << "基准测试: sim=" << formatCount(opt.sim) << "，硬件线程 " << hw << "\n";

    const std::int64_t benchSim = std::min<std::int64_t>(opt.sim, 1000000);

    auto timeRun = [&](int threads) {
        const auto t0 = std::chrono::steady_clock::now();
        const SimOutput out = runSimulation(cum, matches, scores, benchSim, threads, opt.seed);
        const auto t1 = std::chrono::steady_clock::now();
        const double sec = std::chrono::duration<double>(t1 - t0).count();
        std::cout << "  threads=" << std::setw(3) << threads << "  " << std::fixed << std::setprecision(3)
                  << std::setw(8) << sec << " s   " << std::setprecision(1)
                  << (static_cast<double>(benchSim) / std::max(sec, 1e-9) / 1e6) << " M 次/秒   胜者组线 "
                  << fmt2(out.winnerLine) << "\n";
        return sec;
    };

    const double t1 = timeRun(1);
    const double tN = timeRun(static_cast<int>(hw));
    if (tN > 0.0)
        std::cout << "  加速比: " << std::fixed << std::setprecision(2) << (t1 / tN) << "x\n";
    std::cout << "\n";
}

}  // namespace ivl

// ---------------------------------------------------------------------------
int main(int argc, char** argv) {
    using namespace ivl;
    enableUtf8Console();

    Options opt;
    Specified spec;
    int exitCode = 0;
    if (!parseArgs(argc, argv, opt, spec, exitCode)) return exitCode;

    if (!opt.timelineIn.empty()) {
        const std::string tlOut = spec.out ? opt.out : std::string("timeline_out.json");
        return runTimelineMode(opt.timelineIn, tlOut, opt.sim, opt.threads, opt.seed,
                               opt.condSprint, opt.condSamples);
    }

    // 载入联赛（队名/统计全部来自 stats.txt）
    const std::string dataPath = resolveDataFile(opt.data);
    const League league = loadLeague(dataPath);
    gLeague = &league;

    if (league.count() != kTeams) {
        std::cerr << "错误: " << dataPath << " 里读到 " << league.count()
                  << " 支队伍，本程序按 10 支队伍的联赛建模（stats.txt 每行: 队名 + 12 个数值）\n";
        return 1;
    }

    bool shouldPause = false;
    if (!opt.selfTest && !opt.bench) {
        if (opt.interactive || stdinIsConsole()) {
            shouldPause = interactiveWizard(opt, spec) || opt.interactive;
        }
    }

    if (opt.selfTest) {
        std::cout << "===== ivlsim 自检 =====\n";
        int checks = 0, failures = 0;
        const int rc = selfTest(opt, checks, failures);
        std::cout << "===== " << (checks - failures) << "/" << checks << " 项通过 =====\n";
        return rc;
    }

    ScoreArray nowScore{};
    inputNowScore(opt, nowScore);
    const std::string scorePath = resolveScorePath(opt);

    // ---- 赛程：来自文件（代码里不再写死全部两两对阵） ----
    const std::string matchesPath = resolveDataFile(opt.matches);
    const MatchLoadReport mrep = loadMatchFile(matchesPath, league);

    if (!mrep.fileKnown()) {
        std::cerr << "错误: 找不到赛程文件 " << matchesPath << "\n"
                  << "      生成办法: 运行 cpp\\build\\ivltable.exe，在网页上勾选要模拟的对局，\n"
                  << "      保存为 remaining_matches.txt 放进 data\\（或用 --matches 指定）\n";
        if (shouldPause) waitForKeypress();
        return 1;
    }
    if (!mrep.unknownTeams.empty()) {
        std::cout << "提示: 赛程里有 " << mrep.unknownTeams.size()
                  << " 处队名不在 stats.txt 里，已跳过（例如 " << mrep.unknownTeams.front() << "）\n";
    }
    if (!mrep.selfMatches.empty()) std::cout << "提示: 跳过 " << mrep.selfMatches.size() << " 处自对阵\n";
    if (!mrep.duplicates.empty()) std::cout << "提示: 跳过 " << mrep.duplicates.size() << " 处重复对局\n";

    const MatchList remaining = mrep.matches;
    if (remaining.empty()) {
        std::cerr << "错误: 赛程文件 " << matchesPath << " 里没有任何有效对局\n"
                  << "      用 cpp\\ivltable.exe 勾选剩余对局后保存\n";
        if (shouldPause) waitForKeypress();
        return 1;
    }

    std::cout << "模拟模式: 共 " << remaining.size() << " 场对局（来自 " << matchesPath << "）\n";

    // ---- 预计算所有两两对阵的 70 维分布，再按赛程摊平 ----
    ResultTable table;
    std::memset(table, 0, sizeof(table));
    for (int i = 0; i < league.count(); ++i) {
        for (int j = i + 1; j < league.count(); ++j) {
            simBo3(league.stats[static_cast<std::size_t>(i)].data(),
                   league.stats[static_cast<std::size_t>(j)].data(),
                   table[i][j]);
        }
    }
    CumTable cum{};
    flattenCumulative(table, remaining, cum);

    const std::int64_t simCount = opt.sim;
    const std::string simLabel = simShortLabel(simCount);

    int threads = opt.threads;
    if (threads == 0) threads = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
    if (threads > 64) {   // 上限来自 Win32 线程句柄数量限制
        std::cout << "线程数 " << threads << " 超过上限，已按 64 处理\n";
        threads = 64;
    }

    std::cout << "----Stage 1----\n";
    std::cout << "模拟次数: " << formatCount(simCount) << " (" << simLabel << ")"
              << "，线程: " << threads << "，种子: " << opt.seed << "\n";

    const auto startTime = std::chrono::steady_clock::now();
    const SimOutput out = runSimulation(cum, remaining, nowScore, simCount, threads, opt.seed);
    const auto afterSim = std::chrono::steady_clock::now();

    // ---- 基准：把"上一次"的存档重跑一遍，报告里的差值就是它和本次之差 ----
    //   上一版积分 = <积分文件>.bak，上一版赛程 = <赛程文件>.bak，上一版统计 = <stats>.bak。
    //   同一条种子、同一次模拟次数，所以差异只来自"积分/赛程/统计变了"；完全一致时直接复用 out。
    SimOutput prevOut = out;                       // 缺基准或无变化时 = 自己，差值全 0
    double prevSimSec = 0.0;
    std::string compareLabel = opt.noDiff
        ? "已跳过与上一次存档（.bak）的对比模拟（--no-diff）"
        : "没有找到上一次的存档（.bak），差值按 0 显示";
    if (!opt.noDiff) {
        const std::string scoreBak   = scorePath + ".bak";
        const std::string matchesBak = matchesPath + ".bak";
        const std::string statsBak   = dataPath + ".bak";

        ScoreArray prevScore{};
        const bool hasPrevScore = fileExists(scoreBak) &&
                                  loadSavedScoresFrom(scoreBak, prevScore) == league.count();
        if (!hasPrevScore) {
            for (int t = 0; t < kTeams; ++t)
                for (int c = 0; c < 4; ++c) prevScore[t][c] = nowScore[t][c];
        }

        MatchList prevRemaining = remaining;
        bool usePrevMatches = false;
        if (fileExists(matchesBak)) {
            const MatchLoadReport prevRep = loadMatchFile(matchesBak, league);
            if (!prevRep.matches.empty()) {
                prevRemaining = prevRep.matches;
                usePrevMatches = true;
            }
        }

        std::array<std::array<double, 6>, kTeams> prevStats{};
        bool usePrevStats = false;
        if (fileExists(statsBak)) {
            const League prevLeague = loadLeague(statsBak);
            if (prevLeague.count() == league.count()) {
                bool allMapped = true;
                for (int t = 0; t < league.count(); ++t) {
                    const int pi = findTeam(prevLeague, league.names[static_cast<std::size_t>(t)]);
                    if (pi < 0) { allMapped = false; break; }
                    prevStats[static_cast<std::size_t>(t)] = prevLeague.stats[static_cast<std::size_t>(pi)];
                }
                usePrevStats = allMapped;
            }
        }

        bool scoresChanged = false;
        if (hasPrevScore) {
            for (int t = 0; t < kTeams && !scoresChanged; ++t)
                for (int c = 0; c < 4; ++c)
                    if (prevScore[t][c] != nowScore[t][c]) { scoresChanged = true; break; }
        }
        const bool matchesChanged = usePrevMatches && (prevRemaining != remaining);
        bool statsChanged = false;
        if (usePrevStats) {
            for (int t = 0; t < kTeams && !statsChanged; ++t)
                for (int k = 0; k < 6; ++k)
                    if (std::fabs(prevStats[static_cast<std::size_t>(t)][static_cast<std::size_t>(k)] -
                                  league.stats[static_cast<std::size_t>(t)][static_cast<std::size_t>(k)]) > 1e-12) {
                        statsChanged = true;
                        break;
                    }
        }

        if (hasPrevScore || usePrevMatches || usePrevStats) {
            if (!scoresChanged && !matchesChanged && !statsChanged) {
                compareLabel = "上一次存档（.bak）与当前输入完全一致，已直接复用本次结果（省去重复模拟）";
            } else {
                ResultTable prevTableStorage{};
                const ResultTable* useTable = &table;
                if (statsChanged) {
                    for (int i = 0; i < league.count(); ++i) {
                        for (int j = i + 1; j < league.count(); ++j) {
                            simBo3(prevStats[static_cast<std::size_t>(i)].data(),
                                   prevStats[static_cast<std::size_t>(j)].data(),
                                   prevTableStorage[i][j]);
                        }
                    }
                    useTable = &prevTableStorage;
                }
                CumTable prevCum{};
                flattenCumulative(*useTable, prevRemaining, prevCum);
                const auto prevT0 = std::chrono::steady_clock::now();
                prevOut = runSimulation(prevCum, prevRemaining, prevScore, simCount, threads, opt.seed);
                const auto prevT1 = std::chrono::steady_clock::now();
                prevSimSec = std::chrono::duration<double>(prevT1 - prevT0).count();

                std::ostringstream lb;
                lb << "对比基准：上一次模拟（";
                lb << (scoresChanged ? "上一版积分" : "当前积分");
                lb << " + ";
                lb << (matchesChanged ? "上一版赛程 " : "当前赛程 ");
                lb << prevRemaining.size() << " 场";
                if (statsChanged) lb << " + 上一版统计";
                lb << "，同种子同次数）";
                compareLabel = lb.str();
            }
        }
    }
    std::cout << compareLabel << "\n";

    // ---- 结构可达性：哪些名次是数学上不可能的（跟模拟次数无关）----
    const ReachResult reach = computeReachable(nowScore, remaining, &out.rankTable);

    // ---- 条件挖掘：默认用独立 20 万样本池归纳点击弹窗的条件与单场影响度 ----
    ConditionReport condReport;
    double condSec = 0.0;
    if (!opt.noCond) {
        const auto cT0 = std::chrono::steady_clock::now();
        condReport = analyzeConditions(cum, remaining, nowScore, out.rankTable, reach, simCount, simLabel, opt.seed);
        const auto cT1 = std::chrono::steady_clock::now();
        condSec = std::chrono::duration<double>(cT1 - cT0).count();
    }

    std::cout << "胜者组分数线: " << fmt2(out.winnerLine) << "胜\n";
    std::cout << "附加组A分数线: " << fmt2(out.playoffALine) << "胜\n";
    std::cout << "附加组B分数线: " << fmt2(out.playoffBLine) << "胜\n";
    std::cout << "----Stage 2----\n";

    for (int i = 0; i < league.count(); ++i)
        std::cout << formatTeamLine(i, out.rankTable, simCount, simLabel) << "\n";

    // 报告名跟着模拟次数走：没显式给 --out，且名字还是默认名时，跟随 --sim 换后缀
    // （100k → ivl_prediction_report.html，1M/10M/100M/1B → ..._1M/_10M/_100M/_1B.html）
    if (!spec.out && isDefaultReportName(opt.out)) opt.out = defaultReportName(opt.sim);

    // 产物落位：裸文件名（默认）→ cpp\out\；--out 里带路径的按用户说的算
    opt.out = resolveOutPath(opt.out);

    // 报告已存在时问一句（只在真人交互时问）
    if (!opt.noInput && !spec.out && stdinIsConsole() && fileExists(opt.out)) {
        const std::string ans = ask("报告 " + opt.out + " 已存在，覆盖吗？[Y/n]:");
        if (!ans.empty() && (ans[0] == 'n' || ans[0] == 'N')) {
            std::cout << "已取消，未覆盖报告\n";
            if (shouldPause) waitForKeypress();
            return 0;
        }
    }

    const std::string html = writeHtmlReport(out.rankTable, prevOut, compareLabel, nowScore, reach, simCount, simLabel,
                                            out.winnerLine, out.playoffALine, out.playoffBLine,
                                            opt.noCond ? nullptr : &condReport);
    {
        std::ofstream f(opt.out, std::ios::binary);
        if (!f) {
            std::cerr << "错误: 无法写入报告文件 " << opt.out << "\n";
            if (shouldPause) waitForKeypress();
            return 1;
        }
        f << html;
    }
    std::cout << "HTML报告已生成: " << absolutePath(opt.out) << "\n";

    const auto endTime = std::chrono::steady_clock::now();
    const double simSec = std::chrono::duration<double>(afterSim - startTime).count();
    const double totalSec = std::chrono::duration<double>(endTime - startTime).count();
    std::cout << "\n计算用时: " << std::fixed << std::setprecision(2) << totalSec << " 秒"
              << "（主模拟 " << std::setprecision(2) << simSec << " 秒，"
              << std::setprecision(2) << (static_cast<double>(simCount) / std::max(simSec, 1e-9) / 1e6)
              << " M 次/秒";
    if (prevSimSec > 0.0) {
        std::cout << "；基准对比 " << std::setprecision(2) << prevSimSec << " 秒";
    }
    if (condSec >= 0.01) {
        std::cout << "；条件挖掘 " << std::setprecision(2) << condSec << " 秒";
    }
    std::cout << "）\n";

    if (opt.bench) {
        std::cout << "\n";
        runBench(opt, cum, remaining, nowScore);
    }

    if (shouldPause && !opt.noPause) waitForKeypress();
    return 0;
}