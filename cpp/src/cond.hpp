#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#if defined(_MSC_VER) && defined(_M_X64)
#  include <intrin.h>
#endif

namespace ivl {

// ---------------------------------------------------------------------------
// 20 万样本池条件挖掘 + 单场对局杠杆计算 + 报告弹窗渲染
//   * 依赖 main.cpp 中已定义的联赛常量、CompactMatch、Rng、ReachResult、formatProbCell 等
//   * 所有新增 CSS / HTML / JS / JSON 均包在 cpp-only 标记内，确保 compare_report.py 骨架对齐
// ---------------------------------------------------------------------------
constexpr int kCondSamples = 200000;
constexpr int kCondWords   = kCondSamples / 64;   // 3125，整除无余位

struct CondPath {
    std::string text;
    double condProbPct = 0.0;
    double hitRatePct  = 0.0;
    bool certain       = false;
};

struct CondLeverage {
    int matchIdx      = 0;
    double pFirstPct  = 0.0;
    double pSecondPct = 0.0;
    double deltaPct   = 0.0;
};

struct CondDead {
    std::string text;
    double probPct = 0.0;
};

struct CellCondition {
    std::string kind;       // "normal" | "impossible" | "locked" | "rare"
    std::string mainProb;   // 与表格主单元格一致（如 78.95% / 不可能 / 未出现/1B）
    std::string msg;        // 说明文本（impossible / locked / rare 的数学或样本解释）
    std::vector<std::string> necessary;
    std::vector<CondPath> paths;
    double residualPct = 0.0;
    std::vector<CondDead> doomed;
    std::vector<CondLeverage> leverage;
};

struct CondGroupDef {
    int lo = 0;
    int hi = 0;
    std::string label;
};

inline std::vector<CondGroupDef> defaultCondGroups() {
    return {
        {0, 3, "胜者组（前 4 名）"},
        {4, 5, "附加组A（第 5–6 名）"},
        {6, 7, "附加组B（第 7–8 名）"},
        {8, 9, "淘汰区（第 9–10 名）"},
    };
}

struct TeamConditions {
    std::string nameUpper;
    int remCount = 0;
    int minW     = 0;
    int maxW     = 0;
    std::vector<int> ownMatchIndices;
    std::vector<CellCondition> groups;
    std::array<CellCondition, kTeams> ranks;
};

struct ConditionReport {
    bool enabled = false;
    int samples  = 0;
    std::vector<std::pair<std::string, std::string>> matchNames;
    std::array<TeamConditions, kTeams> teams;
};

namespace cond_detail {

inline int popcount64(std::uint64_t x) {
#if defined(_MSC_VER) && defined(_M_X64)
    return static_cast<int>(__popcnt64(x));
#elif defined(__GNUC__) || defined(__clang__)
    return __builtin_popcountll(x);
#else
    x -= (x >> 1) & 0x5555555555555555ull;
    x = (x & 0x3333333333333333ull) + ((x >> 2) & 0x3333333333333333ull);
    x = (x + (x >> 4)) & 0x0F0F0F0F0F0F0F0Full;
    return static_cast<int>((x * 0x0101010101010101ull) >> 56);
#endif
}

inline int countBits(const std::vector<std::uint64_t>& bs) {
    int s = 0;
    for (const std::uint64_t w : bs) s += popcount64(w);
    return s;
}

inline int countAnd(const std::vector<std::uint64_t>& a, const std::vector<std::uint64_t>& b) {
    int s = 0;
    const std::size_t n = a.size();
    for (std::size_t i = 0; i < n; ++i) s += popcount64(a[i] & b[i]);
    return s;
}

inline int countAnd3(const std::vector<std::uint64_t>& a,
                     const std::vector<std::uint64_t>& b,
                     const std::vector<std::uint64_t>& c) {
    int s = 0;
    const std::size_t n = a.size();
    for (std::size_t i = 0; i < n; ++i) s += popcount64(a[i] & b[i] & c[i]);
    return s;
}

inline int countAndNot(const std::vector<std::uint64_t>& a, const std::vector<std::uint64_t>& b) {
    int s = 0;
    const std::size_t n = a.size();
    for (std::size_t i = 0; i < n; ++i) s += popcount64(a[i] & ~b[i]);
    return s;
}

inline void orInto(std::vector<std::uint64_t>& dst, const std::vector<std::uint64_t>& src) {
    const std::size_t n = dst.size();
    for (std::size_t i = 0; i < n; ++i) dst[i] |= src[i];
}

inline std::vector<std::uint64_t> bitAnd(const std::vector<std::uint64_t>& a,
                                         const std::vector<std::uint64_t>& b) {
    const std::size_t n = a.size();
    std::vector<std::uint64_t> r(n);
    for (std::size_t i = 0; i < n; ++i) r[i] = a[i] & b[i];
    return r;
}

inline std::vector<std::uint64_t> bitAndNot(const std::vector<std::uint64_t>& a,
                                            const std::vector<std::uint64_t>& b) {
    const std::size_t n = a.size();
    std::vector<std::uint64_t> r(n);
    for (std::size_t i = 0; i < n; ++i) r[i] = a[i] & ~b[i];
    return r;
}

inline std::string fmtSigned(int v) {
    return (v >= 0 ? "+" : "") + std::to_string(v);
}

inline std::string joinNames(const std::vector<std::string>& items, std::size_t limit = 6) {
    std::string out;
    const std::size_t n = std::min(items.size(), limit);
    for (std::size_t i = 0; i < n; ++i) {
        if (i) out += "、";
        out += items[i];
    }
    if (items.size() > limit) out += " 等 " + std::to_string(items.size()) + " 队";
    return out;
}

inline std::string fmtGoalName(int loP, int hiP, const std::string& overrideLabel = {}) {
    if (!overrideLabel.empty()) return overrideLabel;
    if (loP == 0 && hiP == 3) return "胜者组（前 4 名）";
    if (loP == 4 && hiP == 5) return "附加组A（第 5–6 名）";
    if (loP == 6 && hiP == 7) return "附加组B（第 7–8 名）";
    if (loP == 8 && hiP == 9) return "淘汰区（第 9–10 名）";
    if (loP == hiP) return "第 " + std::to_string(loP + 1) + " 名";
    return "第 " + std::to_string(loP + 1) + "–" + std::to_string(hiP + 1) + " 名";
}

struct CondWorld {
    int sims  = 0;
    int words = 0;
    std::vector<std::uint64_t> rankBits[kTeams][kTeams];
    std::vector<std::int16_t>  net[kTeams];
    std::vector<std::uint8_t>  ownWins[kTeams];
    std::vector<std::vector<std::uint64_t>> matchWinA;
};

inline CondWorld buildCondWorld(const CumTable cum,
                                const MatchList& matches,
                                const ScoreArray nowScore,
                                std::uint64_t seed,
                                int condSamples = kCondSamples)
{
    CondWorld w;
    if (condSamples < 64) condSamples = 64;
    condSamples = ((condSamples + 63) / 64) * 64;
    w.sims  = condSamples;
    w.words = condSamples / 64;
    const int nMatches = static_cast<int>(matches.size());

    for (int t = 0; t < kTeams; ++t) {
        for (int p = 0; p < kTeams; ++p)
            w.rankBits[t][p].assign(static_cast<std::size_t>(w.words), 0ULL);
        w.net[t].resize(static_cast<std::size_t>(w.sims));
        w.ownWins[t].resize(static_cast<std::size_t>(w.sims));
    }
    w.matchWinA.assign(static_cast<std::size_t>(nMatches),
                       std::vector<std::uint64_t>(static_cast<std::size_t>(w.words), 0ULL));

    const std::vector<CompactMatch> compact = buildCompactMatches(cum, matches);
    const CompactMatch* compactPtr = compact.data();
    Rng rng(seed ^ 0xC0AD1710ull);

    for (int s = 0; s < w.sims; ++s) {
        int score[kTeams][4];
        std::memcpy(score, nowScore, sizeof(score));

        const std::size_t wIdx = static_cast<std::size_t>(s >> 6);
        const std::uint64_t bit = std::uint64_t{1} << (s & 63);

        for (int m = 0; m < nMatches; ++m) {
            const CompactMatch& cm = compactPtr[m];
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
                w.matchWinA[static_cast<std::size_t>(m)][wIdx] |= bit;
            } else {
                score[i][1] += 1;
                score[j][0] += 1;
            }
            score[i][2] += nw;
            score[j][2] -= nw;
            score[i][3] += dc;
            score[j][3] -= dc;
        }

        std::int64_t key[kTeams];
        for (int t = 0; t < kTeams; ++t) {
            key[t] = -static_cast<std::int64_t>(score[t][0]) * 1000000LL
                     - static_cast<std::int64_t>(score[t][2]) * 1000LL
                     - static_cast<std::int64_t>(score[t][3]);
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

        for (int p = 0; p < kTeams; ++p)
            w.rankBits[idx[p]][p][wIdx] |= bit;
        for (int t = 0; t < kTeams; ++t) {
            w.net[t][static_cast<std::size_t>(s)]     = static_cast<std::int16_t>(score[t][2]);
            w.ownWins[t][static_cast<std::size_t>(s)] = static_cast<std::uint8_t>(score[t][0] - nowScore[t][0]);
        }
    }
    return w;
}

enum class SplitLayer { Own = 0, Net = 1, Rival = 2 };

struct CondAtom {
    std::string text;
    SplitLayer layer = SplitLayer::Own;
};

struct CondSplit {
    std::string posText;
    std::string negText;
    std::vector<std::uint64_t> pos;
    SplitLayer layer = SplitLayer::Net;
    int keyType = 0;   // 0=net, 1=ownMatch, 2=rivalTeam, 3=rivalMatch
    int keyId   = 0;
    double bonus = 1.0;
    int value    = 0;  // Net 门槛值
};

constexpr double kSureRate      = 0.999;
constexpr double kNearRate      = 0.80;
constexpr double kDeadRate      = 0.20;
constexpr int    kMinBucket     = 250;    // 0.125% of 200k
constexpr int    kMinLeaf       = 120;    // 0.06% of 200k
constexpr int    kMaxDepth      = 3;
constexpr int    kMaxRivalCond  = 2;
constexpr int    kMaxPaths      = 6;
constexpr int    kMaxDoomed     = 3;
constexpr double kMinAtomShare  = 0.05;

inline std::string netRangeText(bool hasLo, int lo, bool hasHi, int hi) {
    if (!hasLo && !hasHi) return {};
    if (!hasHi) return "最终净胜局 ≥ " + fmtSigned(lo);
    if (!hasLo) return "最终净胜局 < " + fmtSigned(hi);
    if (hi - lo == 1) return "最终净胜局 = " + fmtSigned(lo);
    return "最终净胜局在 " + fmtSigned(lo) + " ~ " + fmtSigned(hi - 1) + " 之间";
}

inline std::vector<CondAtom> expandAtoms(const std::vector<CondAtom>& base,
                                         bool hasLo, int lo, bool hasHi, int hi)
{
    std::vector<CondAtom> out = base;
    const std::string nt = netRangeText(hasLo, lo, hasHi, hi);
    if (!nt.empty()) out.push_back({nt, SplitLayer::Net});
    std::stable_sort(out.begin(), out.end(), [](const CondAtom& a, const CondAtom& b) {
        return static_cast<int>(a.layer) < static_cast<int>(b.layer);
    });
    return out;
}

inline std::string joinAtoms(const std::vector<CondAtom>& atoms) {
    std::string s;
    for (std::size_t i = 0; i < atoms.size(); ++i) {
        if (i) s += "，且 ";
        s += atoms[i].text;
    }
    return s;
}

inline std::vector<CondSplit> buildSplitsForTeam(const CondWorld& w,
                                                 const ScoreArray nowScore,
                                                 const MatchList& matches,
                                                 const int rem[kTeams],
                                                 int team)
{
    std::vector<CondSplit> splits;
    const int nMatches = static_cast<int>(matches.size());
    const int minWT = nowScore[team][0];
    const int maxWT = nowScore[team][0] + rem[team];
    auto isDirectRival = [&](int u) -> bool {
        const int minWU = nowScore[u][0];
        const int maxWU = nowScore[u][0] + rem[u];
        return maxWU >= minWT && minWU <= maxWT;
    };

    // 1) 净胜局门槛（去重后最多取 20 档）
    std::vector<int> netVals(w.net[team].begin(), w.net[team].end());
    std::sort(netVals.begin(), netVals.end());
    netVals.erase(std::unique(netVals.begin(), netVals.end()), netVals.end());
    if (netVals.size() > 1) {
        netVals.pop_back();   // 去掉最大值，否则 pos 全为空
        std::vector<int> picked;
        if (netVals.size() <= 20) {
            picked = netVals;
        } else {
            for (int k = 0; k < 20; ++k) {
                const std::size_t idx = static_cast<std::size_t>(
                    std::lround(static_cast<double>(k) * static_cast<double>(netVals.size() - 1) / 19.0));
                if (picked.empty() || picked.back() != netVals[idx]) picked.push_back(netVals[idx]);
            }
        }
        for (const int t : picked) {
            CondSplit sp;
            sp.posText = "最终净胜局 ≥ " + fmtSigned(t);
            sp.negText = "最终净胜局 < " + fmtSigned(t);
            sp.layer   = SplitLayer::Net;
            sp.keyType = 0;
            sp.keyId   = t;
            sp.bonus   = 1.25;
            sp.value   = t;
            sp.pos.assign(static_cast<std::size_t>(w.words), 0ULL);
            for (int s = 0; s < w.sims; ++s) {
                if (w.net[team][static_cast<std::size_t>(s)] >= t)
                    sp.pos[static_cast<std::size_t>(s >> 6)] |= (std::uint64_t{1} << (s & 63));
            }
            const int cnt = countBits(sp.pos);
            const double share = static_cast<double>(std::min(cnt, w.sims - cnt)) / static_cast<double>(w.sims);
            if (share >= 0.01) splits.push_back(std::move(sp));
        }
    }

    // 2) 自身单场胜负（当自己剩余 >= 2 场时，用来在「赢 1 场」桶里区分赢哪一场）
    if (rem[team] >= 2) {
        for (int m = 0; m < nMatches; ++m) {
            const int a = matches[static_cast<std::size_t>(m)].first;
            const int b = matches[static_cast<std::size_t>(m)].second;
            if (a != team && b != team) continue;
            const int opp = (a == team) ? b : a;
            CondSplit sp;
            sp.posText = upper(teamName(team)) + " 击败 " + upper(teamName(opp));
            sp.negText = upper(teamName(opp)) + " 击败 " + upper(teamName(team));
            sp.layer   = SplitLayer::Own;
            sp.keyType = 1;
            sp.keyId   = m;
            sp.bonus   = 1.35;
            sp.pos.resize(static_cast<std::size_t>(w.words));
            if (a == team) {
                sp.pos = w.matchWinA[static_cast<std::size_t>(m)];
            } else {
                for (int wi = 0; wi < w.words; ++wi)
                    sp.pos[static_cast<std::size_t>(wi)] = ~w.matchWinA[static_cast<std::size_t>(m)][static_cast<std::size_t>(wi)];
            }
            const int cnt = countBits(sp.pos);
            const double share = static_cast<double>(std::min(cnt, w.sims - cnt)) / static_cast<double>(w.sims);
            if (share >= kMinAtomShare) splits.push_back(std::move(sp));
        }
    }

    // 3) 其他队伍至少输 k 场 / 全胜（仅对剩余 >= 2 场的队伍生成汇总条件；剩余 1 场直接用下方单场对局表述更直观）
    for (int other = 0; other < kTeams; ++other) {
        if (other == team || rem[other] < 2) continue;
        const int rOther = rem[other];
        const bool rival = isDirectRival(other);
        for (int k = 1; k <= rOther; ++k) {
            CondSplit sp;
            if (k == 1) {
                sp.posText = upper(teamName(other)) + " 至少输 1 场";
                sp.negText = upper(teamName(other)) + " 全胜";
            } else if (k == rOther) {
                sp.posText = upper(teamName(other)) + " 全输";
                sp.negText = upper(teamName(other)) + " 至少赢 1 场";
            } else {
                sp.posText = upper(teamName(other)) + " 至少输 " + std::to_string(k) + " 场";
                sp.negText = upper(teamName(other)) + " 最多输 " + std::to_string(k - 1) + " 场";
            }
            sp.layer   = SplitLayer::Rival;
            sp.keyType = 2;
            sp.keyId   = other;
            sp.bonus   = rival ? 1.12 : 0.85;
            sp.pos.assign(static_cast<std::size_t>(w.words), 0ULL);
            for (int s = 0; s < w.sims; ++s) {
                const int losses = rOther - static_cast<int>(w.ownWins[other][static_cast<std::size_t>(s)]);
                if (losses >= k)
                    sp.pos[static_cast<std::size_t>(s >> 6)] |= (std::uint64_t{1} << (s & 63));
            }
            const int cnt = countBits(sp.pos);
            const double share = static_cast<double>(std::min(cnt, w.sims - cnt)) / static_cast<double>(w.sims);
            if (share >= kMinAtomShare) splits.push_back(std::move(sp));
        }
    }

    // 4) 其他对局单场胜负（若仅一方与本队存在胜场竞争，则以直接竞争对手为主语，表述更直观）
    for (int m = 0; m < nMatches; ++m) {
        const int a = matches[static_cast<std::size_t>(m)].first;
        const int b = matches[static_cast<std::size_t>(m)].second;
        if (a == team || b == team) continue;
        const bool aRival = isDirectRival(a);
        const bool bRival = isDirectRival(b);
        const std::string nameA = upper(teamName(a));
        const std::string nameB = upper(teamName(b));
        CondSplit sp;
        if (aRival && !bRival) {
            sp.posText = nameA + " 击败 " + nameB;
            sp.negText = nameA + " 输给 " + nameB;
            sp.bonus   = 1.05;
        } else if (!aRival && bRival) {
            sp.posText = nameB + " 输给 " + nameA;
            sp.negText = nameB + " 击败 " + nameA;
            sp.bonus   = 1.05;
        } else {
            sp.posText = nameA + " 击败 " + nameB;
            sp.negText = nameB + " 击败 " + nameA;
            sp.bonus   = (aRival && bRival) ? 1.08 : 0.90;
        }
        sp.layer   = SplitLayer::Rival;
        sp.keyType = 3;
        sp.keyId   = m;
        sp.pos     = w.matchWinA[static_cast<std::size_t>(m)];
        const int cnt = countBits(sp.pos);
        const double share = static_cast<double>(std::min(cnt, w.sims - cnt)) / static_cast<double>(w.sims);
        if (share >= kMinAtomShare) splits.push_back(std::move(sp));
    }
    return splits;
}

struct TreeCollector {
    int sims = kCondSamples;
    int minLeaf = kMinLeaf;
    const std::vector<std::uint64_t>& hit;
    std::vector<CondPath> paths;
    std::vector<double> contributions;
    std::vector<std::uint64_t> covered;
    struct TailItem {
        std::vector<CondAtom> conds;
        bool hasLo = false;
        int  lo    = 0;
        bool hasHi = false;
        int  hi    = 0;
        std::vector<std::uint64_t> mask;
    };
    std::vector<TailItem> tails;
    struct DeadItem {
        std::string text;
        double probPct = 0.0;
        int depth = 0;
    };
    std::vector<DeadItem> dead;

    TreeCollector(int s, int words, const std::vector<std::uint64_t>& h)
        : sims(s),
          minLeaf(s == kCondSamples ? kMinLeaf : std::max(20, (s * 3) / 5000)),
          hit(h),
          covered(static_cast<std::size_t>(words), 0ULL) {}

    void addPath(const std::vector<CondAtom>& atoms, const std::vector<std::uint64_t>& mask) {
        const int c = countBits(mask);
        if (c <= 0) return;
        const int h = countAnd(mask, hit);
        const double pPct = static_cast<double>(c) / static_cast<double>(sims) * 100.0;
        const double rPct = static_cast<double>(h) / static_cast<double>(c) * 100.0;
        CondPath cp;
        cp.text        = atoms.empty() ? std::string("赛程已结束") : joinAtoms(atoms);
        cp.condProbPct = pPct;
        cp.hitRatePct  = rPct;
        cp.certain     = (static_cast<double>(h) / static_cast<double>(c)) >= kSureRate;
        paths.push_back(std::move(cp));
        contributions.push_back(static_cast<double>(h) / static_cast<double>(sims) * 100.0);
        orInto(covered, mask);
    }

    void addDead(const std::string& text, const std::vector<std::uint64_t>& mask, int depth) {
        if (text.empty()) return;
        const int c = countBits(mask);
        if (c <= 0) return;
        dead.push_back({text, static_cast<double>(c) / static_cast<double>(sims) * 100.0, depth});
    }
};

inline double scoreSplit(const std::vector<std::uint64_t>& node,
                         const std::vector<std::uint64_t>& hit,
                         const CondSplit& sp,
                         int c, int h, int nl, int minLeaf)
{
    const int nr = c - nl;
    if (nl < minLeaf || nr < minLeaf) return -1.0;

    const int hl = countAnd3(node, sp.pos, hit);
    const int hr = h - hl;
    if (hl == 0 && hr == 0) return -1.0;

    int pure = 0;
    if (hl > 0 && static_cast<double>(hl) / static_cast<double>(nl) >= kSureRate) pure += nl;
    if (hr > 0 && static_cast<double>(hr) / static_cast<double>(nr) >= kSureRate) pure += nr;
    if (pure > 0) return static_cast<double>(pure) * sp.bonus;

    const double rl = static_cast<double>(hl) / static_cast<double>(nl);
    const double rr = static_cast<double>(hr) / static_cast<double>(nr);
    return std::fabs(rl - rr) * sp.bonus * 0.5;
}

inline void growTree(const std::vector<std::uint64_t>& node,
                     const std::vector<CondAtom>& conds,
                     bool hasLo, int lo, bool hasHi, int hi,
                     const std::vector<CondSplit>& splits,
                     std::vector<std::pair<int, int>>& usedKeys,
                     int rivals, int depth,
                     TreeCollector& col)
{
    const int c = countBits(node);
    if (c < col.minLeaf) return;
    const int h = countAnd(node, col.hit);
    if (h == 0) {
        const std::vector<CondAtom> expanded = expandAtoms(conds, hasLo, lo, hasHi, hi);
        if (!expanded.empty()) col.addDead(joinAtoms(expanded), node, depth);
        return;
    }
    const double rate = static_cast<double>(h) / static_cast<double>(c);
    if (rate >= kSureRate) {
        col.addPath(expandAtoms(conds, hasLo, lo, hasHi, hi), node);
        return;
    }
    if (depth >= kMaxDepth) {
        if (rate >= kNearRate) {
            col.addPath(expandAtoms(conds, hasLo, lo, hasHi, hi), node);
        } else if (rate <= kDeadRate) {
            const std::vector<CondAtom> expanded = expandAtoms(conds, hasLo, lo, hasHi, hi);
            if (!expanded.empty()) col.addDead(joinAtoms(expanded), node, depth);
        }
        return;
    }

    int bestIdx = -1;
    double bestScore = 0.0;
    for (int si = 0; si < static_cast<int>(splits.size()); ++si) {
        const CondSplit& sp = splits[static_cast<std::size_t>(si)];
        if (sp.layer == SplitLayer::Rival && rivals >= kMaxRivalCond) continue;
        if (sp.keyType == 0) {
            if ((hasLo && sp.value <= lo) || (hasHi && sp.value >= hi)) continue;
        } else {
            bool dup = false;
            for (const auto& uk : usedKeys) {
                if (uk.first == sp.keyType && uk.second == sp.keyId) { dup = true; break; }
            }
            if (dup) continue;
        }
        const int nl = countAnd(node, sp.pos);
        if (nl == c || nl == 0) continue;
        const double sc = scoreSplit(node, col.hit, sp, c, h, nl, col.minLeaf);
        if (sc > bestScore) {
            bestScore = sc;
            bestIdx = si;
        }
    }

    if (bestIdx < 0) {
        col.tails.push_back({conds, hasLo, lo, hasHi, hi, node});
        return;
    }

    const CondSplit& best = splits[static_cast<std::size_t>(bestIdx)];
    const std::vector<std::uint64_t> leftMask  = bitAnd(node, best.pos);
    const std::vector<std::uint64_t> rightMask = bitAndNot(node, best.pos);

    if (best.keyType == 0) {
        const int t = best.value;
        const int lo2 = hasLo ? std::max(lo, t) : t;
        const int hi2 = hasHi ? std::min(hi, t) : t;
        growTree(leftMask, conds, true, lo2, hasHi, hi, splits, usedKeys, rivals, depth + 1, col);
        growTree(rightMask, conds, hasLo, lo, true, hi2, splits, usedKeys, rivals, depth + 1, col);
        return;
    }

    usedKeys.emplace_back(best.keyType, best.keyId);
    const int extra = (best.layer == SplitLayer::Rival) ? 1 : 0;

    std::vector<CondAtom> posConds = conds;
    posConds.push_back({best.posText, best.layer});
    growTree(leftMask, posConds, hasLo, lo, hasHi, hi, splits, usedKeys, rivals + extra, depth + 1, col);

    std::vector<CondAtom> negConds = conds;
    negConds.push_back({best.negText, best.layer});
    growTree(rightMask, negConds, hasLo, lo, hasHi, hi, splits, usedKeys, rivals + extra, depth + 1, col);

    usedKeys.pop_back();
}

inline std::string ownBucketText(int k, int m) {
    if (m <= 0) return "已无剩余比赛";
    if (k == m) return "自己剩余 " + std::to_string(m) + " 场全赢";
    if (k == 0) return "自己剩余 " + std::to_string(m) + " 场全输";
    return "自己剩余 " + std::to_string(m) + " 场赢 " + std::to_string(k) + " 场";
}

inline std::string buildImpossibleMsg(const ScoreArray nowScore,
                                      const MatchList& matches,
                                      const ReachResult& reach,
                                      const int rem[kTeams],
                                      int t, int loP, int hiP,
                                      const std::string& goalLabel = {})
{
    const int minW = nowScore[t][0];
    const int maxW = nowScore[t][0] + rem[t];

    int minReach = kTeams, maxReach = -1;
    for (int p = 0; p < kTeams; ++p) {
        if (reach.reach[t][p]) {
            minReach = std::min(minReach, p);
            maxReach = std::max(maxReach, p);
        }
    }

    std::vector<std::string> aheadTeams;
    std::vector<std::string> behindTeams;
    const std::int64_t tkMaxT = reach_detail::tieKeyMax(nowScore, t, rem[t], 0);
    const std::int64_t tkMinT = reach_detail::tieKeyMin(nowScore, t, 0, rem[t]);

    for (int u = 0; u < kTeams; ++u) {
        if (u == t) continue;
        const int minU = nowScore[u][0];
        const int maxU = nowScore[u][0] + rem[u];
        if (minU > maxW) {
            aheadTeams.push_back(upper(teamName(u)));
        } else if (minU == maxW) {
            const std::int64_t tkMinU = reach_detail::tieKeyMin(nowScore, u, 0, rem[u]);
            if (tkMinU > tkMaxT) aheadTeams.push_back(upper(teamName(u)));
        }
        if (maxU < minW) {
            behindTeams.push_back(upper(teamName(u)));
        } else if (maxU == minW) {
            const std::int64_t tkMaxU = reach_detail::tieKeyMax(nowScore, u, rem[u], 0);
            if (tkMaxU < tkMinT) behindTeams.push_back(upper(teamName(u)));
        }
    }

    const std::string gName = fmtGoalName(loP, hiP, goalLabel);
    std::ostringstream os;
    if (matches.empty()) {
        os << "剩余赛程已全部结束，当前锁定第 " << (minReach + 1) << " 名，无法进入" << gName << "。";
        return os.str();
    }

    os << upper(teamName(t)) << " 剩余 " << rem[t] << " 场（当前 " << minW << " 胜，最终胜场区间 "
       << minW << "–" << maxW << " 胜），在所有赛果下名次严格落在第 "
       << (minReach + 1) << "–" << (maxReach + 1) << " 名";
    if (minReach == maxReach) os << "（已锁定第 " << (minReach + 1) << " 名）";
    os << "。";

    if (hiP < minReach && !aheadTeams.empty()) {
        os << "至少有 " << aheadTeams.size() << " 支队伍（" << joinNames(aheadTeams)
           << "）无论剩余赛果如何都必然排在前面。";
    } else if (loP > maxReach && !behindTeams.empty()) {
        os << "至少有 " << behindTeams.size() << " 支队伍（" << joinNames(behindTeams)
           << "）最多胜场或小分已无法追上。";
    } else {
        os << "结合剩余对阵的胜负互锁与净胜局/平局上下界约束，无法落入" << gName << "。";
    }
    return os.str();
}

inline std::string buildLockedMsg(const ScoreArray nowScore,
                                  const ReachResult& reach,
                                  const int rem[kTeams],
                                  int t, int loP, int hiP,
                                  const std::string& goalLabel = {})
{
    int minReach = kTeams, maxReach = -1;
    for (int p = 0; p < kTeams; ++p) {
        if (reach.reach[t][p]) {
            minReach = std::min(minReach, p);
            maxReach = std::max(maxReach, p);
        }
    }
    std::ostringstream os;
    os << upper(teamName(t)) << " 当前 " << nowScore[t][0] << " 胜（剩余 " << rem[t]
       << " 场），无论后续比赛输赢如何，最终名次必然落在第 " << (minReach + 1);
    if (maxReach > minReach) os << "–" << (maxReach + 1);
    os << " 名，已数学锁定" << fmtGoalName(loP, hiP, goalLabel) << "。";
    return os.str();
}

inline CellCondition analyzeOneCell(const CondWorld& world,
                                    const ScoreArray nowScore,
                                    const MatchList& matches,
                                    const ReachResult& reach,
                                    const int rem[kTeams],
                                    const std::vector<CondSplit>& splits,
                                    const std::vector<std::uint64_t> ownBuckets[],
                                    int t, int loP, int hiP,
                                    const std::string& mainProbStr,
                                    const std::string& goalLabel = {})
{
    CellCondition cell;
    cell.mainProb = mainProbStr;
    const int minBucket = (world.sims == kCondSamples) ? kMinBucket : std::max(30, world.sims / 800);
    const int minLevSide = (world.sims == kCondSamples) ? 200 : std::max(20, world.sims / 1000);

    bool anyReach = false;
    bool anyOutsideReach = false;
    if (reach.analyzed) {
        for (int p = 0; p < kTeams; ++p) {
            if (!reach.reach[t][p]) continue;
            if (p >= loP && p <= hiP) anyReach = true;
            else anyOutsideReach = true;
        }
    } else {
        anyReach = true;
        anyOutsideReach = true;
    }

    if (reach.analyzed && !anyReach) {
        cell.kind = "impossible";
        cell.msg  = buildImpossibleMsg(nowScore, matches, reach, rem, t, loP, hiP, goalLabel);
        return cell;
    }

    if (reach.analyzed && anyReach && !anyOutsideReach) {
        cell.kind = "locked";
        cell.msg  = buildLockedMsg(nowScore, reach, rem, t, loP, hiP, goalLabel);
        return cell;
    }

    // 构造样本池下的目标命中位图
    std::vector<std::uint64_t> hit(static_cast<std::size_t>(world.words), 0ULL);
    for (int p = loP; p <= hiP; ++p) orInto(hit, world.rankBits[t][p]);
    const int totalHits = countBits(hit);

    if (totalHits < 30) {
        cell.kind = "rare";
        const std::string sampleTxt = (world.sims == kCondSamples)
            ? std::string("20 万次")
            : (std::to_string(world.sims / 1000) + "k 次");
        std::ostringstream os;
        os << "理论上存在极端胜负与小分组合可到达" << fmtGoalName(loP, hiP, goalLabel)
           << "，但概率极低（" << sampleTxt << "条件模拟仅命中 " << totalHits << " 次），不足以稳定归纳文字条件。";
        if (totalHits > 0) {
            int mn = rem[t], mx = 0;
            for (int s = 0; s < world.sims; ++s) {
                if ((hit[static_cast<std::size_t>(s >> 6)] >> (s & 63)) & 1ULL) {
                    const int ow = static_cast<int>(world.ownWins[t][static_cast<std::size_t>(s)]);
                    mn = std::min(mn, ow);
                    mx = std::max(mx, ow);
                }
            }
            if (rem[t] > 0) {
                os << " 在命中的样本中，自己剩余 " << rem[t] << " 场需赢 " << mn;
                if (mx > mn) os << "–" << mx;
                os << " 场。";
            }
        }
        cell.msg = os.str();
        return cell;
    }

    cell.kind = "normal";
    const double totalProbPct = static_cast<double>(totalHits) / static_cast<double>(world.sims) * 100.0;
    const int m = rem[t];

    // 1) 达成底线（必要条件：在 >= 99.9% 的达成样本中都成立）
    {
        std::vector<int> hitOwn;
        std::vector<int> hitNet;
        hitOwn.reserve(static_cast<std::size_t>(totalHits));
        hitNet.reserve(static_cast<std::size_t>(totalHits));
        for (int s = 0; s < world.sims; ++s) {
            if ((hit[static_cast<std::size_t>(s >> 6)] >> (s & 63)) & 1ULL) {
                hitOwn.push_back(static_cast<int>(world.ownWins[t][static_cast<std::size_t>(s)]));
                hitNet.push_back(static_cast<int>(world.net[t][static_cast<std::size_t>(s)]));
            }
        }
        std::sort(hitOwn.begin(), hitOwn.end());
        std::sort(hitNet.begin(), hitNet.end());

        const std::size_t qLo = static_cast<std::size_t>(std::floor((1.0 - kSureRate) * static_cast<double>(totalHits)));
        const std::size_t qHi = static_cast<std::size_t>(totalHits - 1) - qLo;
        const int minOwn = hitOwn[qLo];
        const int maxOwn = hitOwn[qHi];
        const int minNet = hitNet[qLo];
        const int maxNet = hitNet[qHi];

        if (m > 0) {
            if (minOwn > 0 && maxOwn < m) {
                if (minOwn == maxOwn)
                    cell.necessary.push_back("自己剩余 " + std::to_string(m) + " 场需赢 " + std::to_string(minOwn) + " 场");
                else
                    cell.necessary.push_back("自己剩余 " + std::to_string(m) + " 场需赢 " +
                                             std::to_string(minOwn) + "–" + std::to_string(maxOwn) + " 场");
            } else if (minOwn > 0) {
                cell.necessary.push_back("自己剩余 " + std::to_string(m) + " 场至少赢 " + std::to_string(minOwn) + " 场");
            } else if (maxOwn < m) {
                cell.necessary.push_back(maxOwn == 0
                    ? ("自己剩余 " + std::to_string(m) + " 场全输")
                    : ("自己剩余 " + std::to_string(m) + " 场最多赢 " + std::to_string(maxOwn) + " 场"));
            }
        }
        if (minNet > nowScore[t][2] - 2 * m)
            cell.necessary.push_back("最终净胜局 ≥ " + fmtSigned(minNet));
        if (maxNet < nowScore[t][2] + 2 * m)
            cell.necessary.push_back("最终净胜局 ≤ " + fmtSigned(maxNet));

        if (totalHits >= 200) {
            struct RivalNec { double share; std::string text; };
            std::vector<RivalNec> rNec;
            for (const CondSplit& sp : splits) {
                if ((sp.keyType != 2 && sp.keyType != 3) || sp.bonus < 1.0) continue;
                const int allPos = countBits(sp.pos);
                const int allNeg = world.sims - allPos;
                const int hPos = countAnd(sp.pos, hit);
                const int hNeg = totalHits - hPos;
                const double sharePos = static_cast<double>(allPos) / static_cast<double>(world.sims);
                if (sharePos >= 0.05 && sharePos <= 0.85 &&
                    static_cast<double>(hPos) / static_cast<double>(totalHits) >= kSureRate) {
                    rNec.push_back({sharePos, sp.posText});
                }
                const double shareNeg = static_cast<double>(allNeg) / static_cast<double>(world.sims);
                if (shareNeg >= 0.05 && shareNeg <= 0.85 &&
                    static_cast<double>(hNeg) / static_cast<double>(totalHits) >= kSureRate) {
                    rNec.push_back({shareNeg, sp.negText});
                }
            }
            std::sort(rNec.begin(), rNec.end(), [](const RivalNec& a, const RivalNec& b) {
                return a.share < b.share;
            });
            for (std::size_t i = 0; i < rNec.size() && i < 2; ++i)
                cell.necessary.push_back(rNec[i].text);
        }
    }

    // 2) 分层决策树挖掘（自己胜场 → 净胜局 → 关键对手赛果）
    TreeCollector col(world.sims, world.words, hit);
    std::vector<int> bTotal(static_cast<std::size_t>(m + 1), 0);
    std::vector<int> bHit(static_cast<std::size_t>(m + 1), 0);
    for (int k = 0; k <= m; ++k) {
        bTotal[static_cast<std::size_t>(k)] = countBits(ownBuckets[k]);
        bHit[static_cast<std::size_t>(k)]   = countAnd(ownBuckets[k], hit);
    }

    // 顶部连续必然档位（至少赢 sureTop 场）
    int sureTop = -1;
    for (int k = m; k >= 0; --k) {
        const int c = bTotal[static_cast<std::size_t>(k)];
        const int h = bHit[static_cast<std::size_t>(k)];
        if (c < minBucket || static_cast<double>(h) / static_cast<double>(c) < kSureRate) break;
        sureTop = k;
    }
    if (sureTop >= 0) {
        std::vector<std::uint64_t> mask(static_cast<std::size_t>(world.words), 0ULL);
        for (int k = sureTop; k <= m; ++k) orInto(mask, ownBuckets[k]);
        std::string txt;
        if (m == 0) txt = "赛程已结束";
        else if (sureTop == 0) txt = "自己剩余 " + std::to_string(m) + " 场无论输赢";
        else if (sureTop == m) txt = "自己剩余 " + std::to_string(m) + " 场全赢";
        else txt = "自己剩余 " + std::to_string(m) + " 场至少赢 " + std::to_string(sureTop) + " 场";
        col.addPath({{txt, SplitLayer::Own}}, mask);
    }

    // 底部连续必然档位（最多赢 sureBot 场，对第 8 名 / 淘汰区尤其常见）
    int sureBot = -1;
    if (sureTop != 0) {
        for (int k = 0; k <= m; ++k) {
            if (sureTop >= 0 && k >= sureTop) break;
            const int c = bTotal[static_cast<std::size_t>(k)];
            const int h = bHit[static_cast<std::size_t>(k)];
            if (c < minBucket || static_cast<double>(h) / static_cast<double>(c) < kSureRate) break;
            sureBot = k;
        }
        if (sureBot >= 0) {
            std::vector<std::uint64_t> mask(static_cast<std::size_t>(world.words), 0ULL);
            for (int k = 0; k <= sureBot; ++k) orInto(mask, ownBuckets[k]);
            std::string txt = (sureBot == 0)
                ? ("自己剩余 " + std::to_string(m) + " 场全输")
                : ("自己剩余 " + std::to_string(m) + " 场最多赢 " + std::to_string(sureBot) + " 场");
            col.addPath({{txt, SplitLayer::Own}}, mask);
        }
    }

    // 底部与顶部连续 0% 死路
    int deadBot = -1;
    for (int k = 0; k <= m; ++k) {
        if (bTotal[static_cast<std::size_t>(k)] < minBucket || bHit[static_cast<std::size_t>(k)] > 0) break;
        deadBot = k;
    }
    if (deadBot >= 0 && m > 0) {
        std::vector<std::uint64_t> mask(static_cast<std::size_t>(world.words), 0ULL);
        for (int k = 0; k <= deadBot; ++k) orInto(mask, ownBuckets[k]);
        col.addDead(deadBot == 0 ? ("自己剩余 " + std::to_string(m) + " 场全输")
                                 : ("自己剩余 " + std::to_string(m) + " 场最多赢 " + std::to_string(deadBot) + " 场"),
                    mask, 0);
    }
    int deadTop = m + 1;
    for (int k = m; k >= 0; --k) {
        if (k <= deadBot || bTotal[static_cast<std::size_t>(k)] < minBucket || bHit[static_cast<std::size_t>(k)] > 0) break;
        deadTop = k;
    }
    if (deadTop <= m && m > 0) {
        std::vector<std::uint64_t> mask(static_cast<std::size_t>(world.words), 0ULL);
        for (int k = deadTop; k <= m; ++k) orInto(mask, ownBuckets[k]);
        col.addDead(deadTop == m ? ("自己剩余 " + std::to_string(m) + " 场全赢")
                                 : ("自己剩余 " + std::to_string(m) + " 场至少赢 " + std::to_string(deadTop) + " 场"),
                    mask, 0);
    }

    // 对中间未封口的档位继续下钻
    const int loGrow = (sureBot >= 0) ? (sureBot + 1) : 0;
    const int hiGrow = (sureTop >= 0) ? (sureTop - 1) : m;
    for (int k = hiGrow; k >= loGrow; --k) {
        const int c = bTotal[static_cast<std::size_t>(k)];
        const int h = bHit[static_cast<std::size_t>(k)];
        if (c < minBucket || h == 0) continue;
        std::vector<CondAtom> base;
        if (m > 0) base.push_back({ownBucketText(k, m), SplitLayer::Own});
        if (static_cast<double>(h) / static_cast<double>(c) >= kSureRate) {
            col.addPath(base, ownBuckets[k]);
            continue;
        }
        std::vector<std::pair<int, int>> usedKeys;
        growTree(ownBuckets[k], base, false, 0, false, 0, splits, usedKeys, 0, 0, col);
    }

    // 补充拆不动的近似尾巴
    for (const auto& tl : col.tails) {
        const int c = countBits(tl.mask);
        if (c < minBucket) continue;
        const int h = countAnd(tl.mask, hit);
        if (static_cast<double>(h) / static_cast<double>(c) < kNearRate) continue;
        const std::vector<CondAtom> atoms = expandAtoms(tl.conds, tl.hasLo, tl.lo, tl.hasHi, tl.hi);
        if (atoms.empty()) continue;
        const std::string txt = joinAtoms(atoms);
        bool dup = false;
        for (const auto& p : col.paths) if (p.text == txt) { dup = true; break; }
        if (!dup) col.addPath(atoms, tl.mask);
    }

    // 排序并截断路径
    std::vector<std::size_t> order(col.paths.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        if (col.paths[a].certain != col.paths[b].certain) return col.paths[a].certain > col.paths[b].certain;
        if (std::fabs(col.paths[a].condProbPct - col.paths[b].condProbPct) > 1e-9)
            return col.paths[a].condProbPct > col.paths[b].condProbPct;
        return col.contributions[a] > col.contributions[b];
    });
    const double floorPct = std::max(0.1, totalProbPct * 0.02);
    double coveredContrib = 0.0;
    for (const std::size_t idx : order) {
        if (static_cast<int>(cell.paths.size()) >= kMaxPaths) break;
        if (!cell.paths.empty() && col.contributions[idx] < floorPct) continue;
        cell.paths.push_back(col.paths[idx]);
        coveredContrib += col.contributions[idx];
    }
    if (cell.paths.empty() && !order.empty()) {
        cell.paths.push_back(col.paths[order[0]]);
        coveredContrib = col.contributions[order[0]];
    }
    cell.residualPct = std::max(0.0, totalProbPct - coveredContrib);

    // 死路去重并保留概率最高的 kMaxDoomed 条
    std::sort(col.dead.begin(), col.dead.end(), [](const TreeCollector::DeadItem& a, const TreeCollector::DeadItem& b) {
        if (a.depth != b.depth) return a.depth < b.depth;
        return a.probPct > b.probPct;
    });
    for (const auto& d : col.dead) {
        if (static_cast<int>(cell.doomed.size()) >= kMaxDoomed) break;
        if (d.probPct < 1.0) continue;
        bool dup = false;
        for (const auto& ex : cell.doomed) if (ex.text == d.text) { dup = true; break; }
        if (!dup) cell.doomed.push_back({d.text, d.probPct});
    }

    // 3) 关键剩余对局影响度（按 |P(目标|主胜) - P(目标|客胜)| 降序取前 5 场）
    const int nMatches = static_cast<int>(matches.size());
    std::vector<CondLeverage> levs;
    levs.reserve(static_cast<std::size_t>(nMatches));
    for (int mi = 0; mi < nMatches; ++mi) {
        const std::vector<std::uint64_t>& wA = world.matchWinA[static_cast<std::size_t>(mi)];
        const int nA = countBits(wA);
        const int nB = world.sims - nA;
        if (nA < minLevSide || nB < minLevSide) continue;
        const int hA = countAnd(wA, hit);
        const int hB = totalHits - hA;
        const double pA = static_cast<double>(hA) / static_cast<double>(nA) * 100.0;
        const double pB = static_cast<double>(hB) / static_cast<double>(nB) * 100.0;
        const double dp = std::fabs(pA - pB);
        if (dp >= 0.5) levs.push_back({mi, pA, pB, dp});
    }
    std::sort(levs.begin(), levs.end(), [](const CondLeverage& a, const CondLeverage& b) {
        return a.deltaPct > b.deltaPct;
    });
    if (levs.size() > 5) levs.resize(5);
    cell.leverage = std::move(levs);
    return cell;
}

inline std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '<':  out += "\\u003c"; break;
            case '>':  out += "\\u003e"; break;
            case '&':  out += "\\u0026"; break;
            default:   out += static_cast<char>(c); break;
        }
    }
    return out;
}

inline std::string fmtPct1(double v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f", v);
    return buf;
}

inline void writeCellJson(std::ostringstream& os, const CellCondition& c) {
    os << "{\"k\":\"" << jsonEscape(c.kind) << "\",\"p\":\"" << jsonEscape(c.mainProb) << "\"";
    if (!c.msg.empty()) os << ",\"m\":\"" << jsonEscape(c.msg) << "\"";
    if (!c.necessary.empty()) {
        os << ",\"n\":[";
        for (std::size_t i = 0; i < c.necessary.size(); ++i)
            os << (i ? "," : "") << "\"" << jsonEscape(c.necessary[i]) << "\"";
        os << "]";
    }
    if (!c.paths.empty()) {
        os << ",\"pt\":[";
        for (std::size_t i = 0; i < c.paths.size(); ++i) {
            const CondPath& p = c.paths[i];
            os << (i ? "," : "") << "{\"t\":\"" << jsonEscape(p.text) << "\",\"cp\":" << fmtPct1(p.condProbPct)
               << ",\"hr\":" << fmtPct1(p.hitRatePct) << ",\"s\":" << (p.certain ? 1 : 0) << "}";
        }
        os << "]";
    }
    if (c.residualPct >= 0.1) os << ",\"res\":" << fmtPct1(c.residualPct);
    if (!c.doomed.empty()) {
        os << ",\"dm\":[";
        for (std::size_t i = 0; i < c.doomed.size(); ++i)
            os << (i ? "," : "") << "{\"t\":\"" << jsonEscape(c.doomed[i].text)
               << "\",\"cp\":" << fmtPct1(c.doomed[i].probPct) << "}";
        os << "]";
    }
    if (!c.leverage.empty()) {
        os << ",\"lv\":[";
        for (std::size_t i = 0; i < c.leverage.size(); ++i) {
            const CondLeverage& lv = c.leverage[i];
            os << (i ? "," : "") << "{\"i\":" << lv.matchIdx
               << ",\"a\":" << fmtPct1(lv.pFirstPct)
               << ",\"b\":" << fmtPct1(lv.pSecondPct)
               << ",\"d\":" << fmtPct1(lv.deltaPct) << "}";
        }
        os << "]";
    }
    os << "}";
}

}  // namespace cond_detail

inline ConditionReport analyzeConditions(const CumTable cum,
                                         const MatchList& matches,
                                         const ScoreArray nowScore,
                                         const RankMatrix allRes,
                                         const ReachResult& reach,
                                         std::int64_t simCount,
                                         const std::string& simLabel,
                                         std::uint64_t seed,
                                         const std::vector<CondGroupDef>& groupDefs = defaultCondGroups(),
                                         int condSamples = kCondSamples)
{
    using namespace cond_detail;
    ConditionReport rep;
    rep.enabled = true;
    rep.matchNames.reserve(matches.size());
    for (const auto& m : matches)
        rep.matchNames.emplace_back(upper(teamName(m.first)), upper(teamName(m.second)));

    int rem[kTeams]{};
    for (int mi = 0; mi < static_cast<int>(matches.size()); ++mi) {
        const int a = matches[static_cast<std::size_t>(mi)].first;
        const int b = matches[static_cast<std::size_t>(mi)].second;
        ++rem[a];
        ++rem[b];
        rep.teams[static_cast<std::size_t>(a)].ownMatchIndices.push_back(mi);
        rep.teams[static_cast<std::size_t>(b)].ownMatchIndices.push_back(mi);
    }

    CondWorld world;
    if (!matches.empty()) {
        world = buildCondWorld(cum, matches, nowScore, seed, condSamples);
        rep.samples = world.sims;
    } else {
        rep.samples = 0;
        world.sims  = 1;
        world.words = 1;
        int ranked[kTeams];
        deterministicRanks(nowScore, ranked);
        for (int t = 0; t < kTeams; ++t) {
            for (int p = 0; p < kTeams; ++p) world.rankBits[t][p].assign(1, 0ULL);
            world.net[t].assign(1, static_cast<std::int16_t>(nowScore[t][2]));
            world.ownWins[t].assign(1, 0);
        }
        for (int p = 0; p < kTeams; ++p) world.rankBits[ranked[p]][p][0] = 1ULL;
    }

    auto anyReach = [&](int t, int loP, int hiP) {
        if (!reach.analyzed) return true;
        for (int p = loP; p <= hiP; ++p) if (reach.reach[t][p]) return true;
        return false;
    };

    for (int t = 0; t < kTeams; ++t) {
        TeamConditions& tc = rep.teams[static_cast<std::size_t>(t)];
        tc.nameUpper = upper(teamName(t));
        tc.remCount  = rem[t];
        tc.minW      = nowScore[t][0];
        tc.maxW      = nowScore[t][0] + rem[t];

        std::vector<CondSplit> splits;
        std::vector<std::vector<std::uint64_t>> ownBuckets(
            static_cast<std::size_t>(rem[t] + 1),
            std::vector<std::uint64_t>(static_cast<std::size_t>(world.words), 0ULL));

        if (!matches.empty()) {
            splits = buildSplitsForTeam(world, nowScore, matches, rem, t);
            for (int s = 0; s < world.sims; ++s) {
                const int ow = static_cast<int>(world.ownWins[t][static_cast<std::size_t>(s)]);
                ownBuckets[static_cast<std::size_t>(ow)][static_cast<std::size_t>(s >> 6)] |=
                    (std::uint64_t{1} << (s & 63));
            }
        }

        tc.groups.resize(groupDefs.size());
        for (std::size_t g = 0; g < groupDefs.size(); ++g) {
            const int loP = groupDefs[g].lo;
            const int hiP = groupDefs[g].hi;
            std::int64_t cnt = 0;
            for (int p = loP; p <= hiP; ++p) cnt += allRes[t][p];
            const std::string pStr = formatProbCell(cnt, simCount, simLabel, anyReach(t, loP, hiP));
            tc.groups[g] =
                analyzeOneCell(world, nowScore, matches, reach, rem, splits, ownBuckets.data(), t, loP, hiP, pStr, groupDefs[g].label);
        }

        for (int p = 0; p < kTeams; ++p) {
            const bool rOk = !reach.analyzed || reach.reach[t][p];
            const std::string pStr = formatProbCell(allRes[t][p], simCount, simLabel, rOk);
            tc.ranks[static_cast<std::size_t>(p)] =
                analyzeOneCell(world, nowScore, matches, reach, rem, splits, ownBuckets.data(), t, p, p, pStr);
        }
    }
    return rep;
}

inline std::string condCss() {
    return u8R"CSS(        /* cpp-only:start */
        .cond-clickable {
            cursor: pointer;
            position: relative;
        }
        .cond-clickable .bar-container {
            transition: transform 0.14s ease, box-shadow 0.14s ease, border-color 0.14s ease;
        }
        .cond-clickable:hover .bar-container {
            border-color: #667eea;
            box-shadow: 0 2px 10px rgba(102, 126, 234, 0.25);
            transform: translateY(-1px);
        }
        .cond-hint {
            margin-top: 8px;
            color: #667085;
            font-size: 0.85em;
        }
        .cond-backdrop {
            display: none;
            position: fixed;
            inset: 0;
            background: rgba(17, 24, 39, 0.56);
            z-index: 9999;
            align-items: center;
            justify-content: center;
            padding: 20px;
        }
        .cond-backdrop.open {
            display: flex;
        }
        .cond-modal {
            background: #ffffff;
            color: #222;
            width: 100%;
            max-width: 680px;
            max-height: 85vh;
            border-radius: 14px;
            box-shadow: 0 24px 60px rgba(0, 0, 0, 0.28);
            display: flex;
            flex-direction: column;
            overflow: hidden;
            animation: condPopIn 0.16s ease-out;
        }
        @keyframes condPopIn {
            from { opacity: 0; transform: translateY(10px) scale(0.98); }
            to   { opacity: 1; transform: translateY(0) scale(1); }
        }
        .cond-head {
            padding: 16px 20px 12px;
            border-bottom: 1px solid #eef0f4;
            background: #fafbfe;
        }
        .cond-head-top {
            display: flex;
            align-items: flex-start;
            justify-content: space-between;
            gap: 12px;
        }
        .cond-title {
            font-size: 1.15em;
            font-weight: 800;
            color: #1f2937;
            display: flex;
            flex-wrap: wrap;
            align-items: center;
            gap: 8px;
        }
        .cond-prob-pill {
            display: inline-block;
            padding: 2px 10px;
            border-radius: 999px;
            background: #eef2ff;
            color: #4f46e5;
            font-size: 0.88em;
            font-weight: 800;
        }
        .cond-prob-pill.imp {
            background: #f1f5f9;
            color: #64748b;
        }
        .cond-prob-pill.lock {
            background: #e8f5e9;
            color: #2e7d32;
        }
        .cond-sub {
            margin-top: 6px;
            font-size: 0.84em;
            color: #64748b;
            line-height: 1.5;
        }
        .cond-close {
            flex: none;
            width: 32px;
            height: 32px;
            border: 1px solid #e2e8f0;
            border-radius: 8px;
            background: #fff;
            color: #475569;
            font-size: 18px;
            line-height: 1;
            cursor: pointer;
        }
        .cond-close:hover {
            background: #f1f5f9;
            color: #111;
        }
        .cond-tabs {
            display: flex;
            flex-wrap: nowrap;
            overflow-x: auto;
            gap: 6px;
            margin-top: 10px;
            padding-bottom: 2px;
        }
        .cond-pill {
            flex: none;
            padding: 4px 10px;
            border-radius: 999px;
            border: 1px solid #dbe1ea;
            background: #fff;
            color: #475569;
            font-size: 0.82em;
            font-weight: 600;
            cursor: pointer;
            white-space: nowrap;
        }
        .cond-pill:hover {
            border-color: #667eea;
            color: #4f46e5;
        }
        .cond-pill.active {
            background: #4f46e5;
            border-color: #4f46e5;
            color: #fff;
        }
        .cond-pill.imp {
            opacity: 0.55;
        }
        .cond-body {
            padding: 16px 20px 20px;
            overflow-y: auto;
            font-size: 0.92em;
            line-height: 1.6;
        }
        .cond-sec {
            margin-bottom: 16px;
        }
        .cond-sec:last-child {
            margin-bottom: 0;
        }
        .cond-sec-title {
            font-size: 0.92em;
            font-weight: 800;
            color: #334155;
            margin-bottom: 8px;
            display: flex;
            align-items: center;
            gap: 6px;
        }
        .cond-box {
            padding: 12px 14px;
            border-radius: 10px;
            background: #f8fafc;
            border: 1px solid #e2e8f0;
            color: #334155;
        }
        .cond-box.lock {
            background: #f0fdf4;
            border-color: #bbf7d0;
            color: #166534;
        }
        .cond-box.imp {
            background: #f8fafc;
            border-color: #cbd5e1;
            color: #475569;
        }
        .cond-nec-list {
            display: flex;
            flex-wrap: wrap;
            gap: 8px;
        }
        .cond-nec-chip {
            padding: 5px 10px;
            border-radius: 8px;
            background: #eef2ff;
            border: 1px solid #c7d2fe;
            color: #3730a3;
            font-weight: 700;
            font-size: 0.88em;
        }
        .cond-path-card {
            padding: 10px 12px;
            border-radius: 10px;
            border: 1px solid #e2e8f0;
            background: #ffffff;
            margin-bottom: 8px;
        }
        .cond-path-card:last-child {
            margin-bottom: 0;
        }
        .cond-path-top {
            display: flex;
            justify-content: space-between;
            align-items: flex-start;
            gap: 10px;
        }
        .cond-path-text {
            font-weight: 700;
            color: #1e293b;
        }
        .cond-badge {
            flex: none;
            font-size: 0.78em;
            font-weight: 700;
            padding: 2px 8px;
            border-radius: 999px;
            white-space: nowrap;
        }
        .cond-badge.sure { background: #dcfce7; color: #166534; }
        .cond-badge.near { background: #fef3c7; color: #92400e; }
        .cond-badge.doom { background: #fee2e2; color: #991b1b; }
        .cond-path-meta {
            margin-top: 4px;
            font-size: 0.83em;
            color: #64748b;
        }
        .cond-res {
            margin-top: 8px;
            font-size: 0.84em;
            color: #64748b;
        }
        .cond-lev-row {
            padding: 8px 10px;
            border-radius: 8px;
            background: #f8fafc;
            border: 1px solid #e2e8f0;
            margin-bottom: 6px;
        }
        .cond-lev-row:last-child {
            margin-bottom: 0;
        }
        .cond-lev-head {
            display: flex;
            justify-content: space-between;
            font-size: 0.86em;
            font-weight: 700;
            color: #1e293b;
            margin-bottom: 5px;
        }
        .cond-lev-bars {
            display: grid;
            grid-template-columns: 1fr 1fr;
            gap: 8px;
            font-size: 0.82em;
        }
        .cond-lev-side {
            background: #fff;
            border: 1px solid #e5e7eb;
            border-radius: 6px;
            padding: 4px 8px;
        }
        .cond-lev-bar-bg {
            height: 6px;
            border-radius: 999px;
            background: #e5e7eb;
            overflow: hidden;
            margin-top: 3px;
        }
        .cond-lev-bar-fill {
            height: 100%;
            background: linear-gradient(90deg, #667eea, #4f46e5);
        }
        .cond-foot {
            padding: 8px 20px 12px;
            border-top: 1px solid #eef0f4;
            background: #fafbfe;
            font-size: 0.78em;
            color: #64748b;
        }
        @media (max-width: 768px) {
            .cond-backdrop {
                align-items: flex-end;
                padding: 0;
            }
            .cond-modal {
                max-width: 100%;
                max-height: 86vh;
                border-radius: 16px 16px 0 0;
            }
            .cond-lev-bars {
                grid-template-columns: 1fr;
            }
        }
        /* cpp-only:end */
)CSS";
}

inline std::string condFooterHtml(const ConditionReport& cond) {
    using namespace cond_detail;
    std::ostringstream os;
    os << "\n    <!-- cpp-only:start -->\n"
       << "    <div class=\"cond-backdrop\" id=\"ivl-cond-backdrop\" role=\"dialog\" aria-modal=\"true\">\n"
       << "        <div class=\"cond-modal\" id=\"ivl-cond-modal\">\n"
       << "            <div class=\"cond-head\">\n"
       << "                <div class=\"cond-head-top\">\n"
       << "                    <div>\n"
       << "                        <div class=\"cond-title\" id=\"ivl-cond-title\"></div>\n"
       << "                        <div class=\"cond-sub\" id=\"ivl-cond-sub\"></div>\n"
       << "                    </div>\n"
       << "                    <button type=\"button\" class=\"cond-close\" id=\"ivl-cond-close\" aria-label=\"关闭\">×</button>\n"
       << "                </div>\n"
       << "                <div class=\"cond-tabs\" id=\"ivl-cond-tabs\"></div>\n"
       << "            </div>\n"
       << "            <div class=\"cond-body\" id=\"ivl-cond-body\"></div>\n"
       << "            <div class=\"cond-foot\" id=\"ivl-cond-foot\"></div>\n"
       << "        </div>\n"
       << "    </div>\n"
       << "    <script id=\"ivl-cond-data\" type=\"application/json\">";

    os << "{\"samples\":" << cond.samples << ",\"matches\":[";
    for (std::size_t i = 0; i < cond.matchNames.size(); ++i) {
        os << (i ? "," : "") << "[\"" << jsonEscape(cond.matchNames[i].first) << "\",\""
           << jsonEscape(cond.matchNames[i].second) << "\"]";
    }
    os << "],\"teams\":{";
    for (int t = 0; t < kTeams; ++t) {
        const TeamConditions& tc = cond.teams[static_cast<std::size_t>(t)];
        os << (t ? "," : "") << "\"" << jsonEscape(tc.nameUpper) << "\":{"
           << "\"rem\":" << tc.remCount << ",\"minW\":" << tc.minW << ",\"maxW\":" << tc.maxW << ",\"om\":[";
        for (std::size_t i = 0; i < tc.ownMatchIndices.size(); ++i)
            os << (i ? "," : "") << tc.ownMatchIndices[i];
        os << "],\"g\":[";
        for (int g = 0; g < 4; ++g) {
            if (g) os << ",";
            writeCellJson(os, tc.groups[static_cast<std::size_t>(g)]);
        }
        os << "],\"r\":[";
        for (int p = 0; p < kTeams; ++p) {
            if (p) os << ",";
            writeCellJson(os, tc.ranks[static_cast<std::size_t>(p)]);
        }
        os << "]}";
    }
    os << "}}</script>\n";

    os << u8R"JS(    <script>
        (function () {
            var dataEl = document.getElementById('ivl-cond-data');
            var backdrop = document.getElementById('ivl-cond-backdrop');
            if (!dataEl || !backdrop) return;
            var DATA = JSON.parse(dataEl.textContent);
            var GROUP_LABELS = ['胜者组', '附加组A', '附加组B', '淘汰'];

            function esc(s) {
                return String(s).replace(/&/g, '&amp;').replace(/</g, '&lt;')
                    .replace(/>/g, '&gt;').replace(/"/g, '&quot;');
            }

            function closeModal() {
                backdrop.classList.remove('open');
                document.body.style.overflow = '';
            }

            function renderModal(team, mode, idx) {
                var td = DATA.teams[team];
                if (!td) return;
                var cell = (mode === 'g') ? td.g[idx] : td.r[idx];
                if (!cell) return;
                var targetLabel = (mode === 'g') ? GROUP_LABELS[idx] : ('第' + (idx + 1) + '名');
                var pillCls = 'cond-prob-pill' + (cell.k === 'impossible' ? ' imp' : (cell.k === 'locked' ? ' lock' : ''));
                document.getElementById('ivl-cond-title').innerHTML =
                    '<span>' + esc(team) + ' · ' + esc(targetLabel) + '</span>' +
                    '<span class="' + pillCls + '">' + esc(cell.p) + '</span>';

                var oppList = (td.om || []).map(function (mi) {
                    var m = DATA.matches[mi];
                    return m ? (m[0] === team ? ('vs ' + m[1]) : ('vs ' + m[0])) : '';
                }).filter(Boolean);
                var sub = '当前 ' + td.minW + ' 胜，剩余 ' + td.rem + ' 场';
                if (oppList.length) sub += '（' + oppList.join(' / ') + '），最终 ' + td.minW + '–' + td.maxW + ' 胜';
                document.getElementById('ivl-cond-sub').textContent = sub;

                var tabs = document.getElementById('ivl-cond-tabs');
                var list = (mode === 'g') ? td.g : td.r;
                var tabsHtml = '';
                for (var i = 0; i < list.length; ++i) {
                    var lb = (mode === 'g') ? GROUP_LABELS[i] : ('第' + (i + 1) + '名');
                    var active = (i === idx) ? ' active' : '';
                    var imp = (list[i].k === 'impossible') ? ' imp' : '';
                    tabsHtml += '<button type="button" class="cond-pill' + active + imp + '" data-i="' + i + '">' + esc(lb) + '</button>';
                }
                tabs.innerHTML = tabsHtml;
                tabs.onclick = function (ev) {
                    var btn = ev.target.closest('button[data-i]');
                    if (!btn) return;
                    renderModal(team, mode, parseInt(btn.getAttribute('data-i'), 10));
                };

                var body = document.getElementById('ivl-cond-body');
                var h = '';
                if (cell.k === 'impossible' || cell.k === 'locked' || cell.k === 'rare') {
                    var bCls = 'cond-box' + (cell.k === 'locked' ? ' lock' : (cell.k === 'impossible' ? ' imp' : ''));
                    var hdr = cell.k === 'locked' ? '已数学锁定' : (cell.k === 'impossible' ? '为何数学上不可能' : '极罕见可达情形');
                    h += '<div class="cond-sec"><div class="cond-sec-title">' + hdr + '</div>' +
                         '<div class="' + bCls + '">' + esc(cell.m || '') + '</div></div>';
                } else {
                    if (cell.n && cell.n.length) {
                        h += '<div class="cond-sec"><div class="cond-sec-title">达成底线（必要条件）</div><div class="cond-nec-list">';
                        for (var ni = 0; ni < cell.n.length; ++ni)
                            h += '<span class="cond-nec-chip">' + esc(cell.n[ni]) + '</span>';
                        h += '</div></div>';
                    }
                    h += '<div class="cond-sec"><div class="cond-sec-title">主要达成路径</div>';
                    if (cell.pt && cell.pt.length) {
                        for (var pi = 0; pi < cell.pt.length; ++pi) {
                            var pt = cell.pt[pi];
                            var bCls2 = pt.s ? 'sure' : 'near';
                            var bTxt = pt.s ? ('必然达成 ' + pt.hr.toFixed(1) + '%') : ('高概率 ' + pt.hr.toFixed(1) + '%');
                            h += '<div class="cond-path-card"><div class="cond-path-top">' +
                                 '<span class="cond-path-text">' + esc(pt.t) + '</span>' +
                                 '<span class="cond-badge ' + bCls2 + '">' + bTxt + '</span></div>' +
                                 '<div class="cond-path-meta">该条件出现概率 ' + pt.cp.toFixed(1) + '%</div></div>';
                        }
                        if (cell.res && cell.res >= 0.1) {
                            h += '<div class="cond-res">另有 ' + cell.res.toFixed(1) + '% 的达成情形分散在多队同分互咬组合里，没有简单单条规律。</div>';
                        }
                    } else {
                        h += '<div class="cond-box">达成情形分散在多种胜负与小分组合里，暂未归纳出高纯度单一路径，可参考上方底线或下方关键对局。</div>';
                    }
                    h += '</div>';
                    if (cell.lv && cell.lv.length) {
                        h += '<div class="cond-sec"><div class="cond-sec-title">关键剩余对局影响</div>';
                        for (var li = 0; li < cell.lv.length; ++li) {
                            var lv = cell.lv[li];
                            var mp = DATA.matches[lv.i];
                            if (!mp) continue;
                            var wA = Math.max(0, Math.min(100, lv.a));
                            var wB = Math.max(0, Math.min(100, lv.b));
                            h += '<div class="cond-lev-row"><div class="cond-lev-head"><span>' + esc(mp[0]) + ' vs ' + esc(mp[1]) +
                                 '</span><span>影响度 ±' + lv.d.toFixed(1) + '%</span></div><div class="cond-lev-bars">' +
                                 '<div class="cond-lev-side">' + esc(mp[0]) + ' 胜 → <strong>' + lv.a.toFixed(1) + '%</strong>' +
                                 '<div class="cond-lev-bar-bg"><div class="cond-lev-bar-fill" style="width:' + wA + '%"></div></div></div>' +
                                 '<div class="cond-lev-side">' + esc(mp[1]) + ' 胜 → <strong>' + lv.b.toFixed(1) + '%</strong>' +
                                 '<div class="cond-lev-bar-bg"><div class="cond-lev-bar-fill" style="width:' + wB + '%"></div></div></div>' +
                                 '</div></div>';
                        }
                        h += '</div>';
                    }
                    if (cell.dm && cell.dm.length) {
                        h += '<div class="cond-sec"><div class="cond-sec-title">触发即基本无缘</div>';
                        for (var di = 0; di < cell.dm.length; ++di) {
                            var dm = cell.dm[di];
                            h += '<div class="cond-path-card"><div class="cond-path-top">' +
                                 '<span class="cond-path-text">' + esc(dm.t) + '</span>' +
                                 '<span class="cond-badge doom">基本无缘</span></div>' +
                                 '<div class="cond-path-meta">发生概率 ' + dm.cp.toFixed(1) + '%</div></div>';
                        }
                        h += '</div>';
                    }
                }
                body.innerHTML = h;
                document.getElementById('ivl-cond-foot').textContent = DATA.samples > 0
                    ? ('主概率沿用页面高精度模拟；达成路径与对局影响基于独立 ' + DATA.samples.toLocaleString() + ' 次样本挖掘，可达性结论为严格数学推导。')
                    : '剩余赛程已全部结束，所有名次均为确定性结果。';

                backdrop.classList.add('open');
                document.body.style.overflow = 'hidden';
            }

            // 绑定分组表与详细排名表所有概率单元格点击
            var gt = document.querySelector('table.group-table');
            if (gt && gt.tBodies[0]) {
                var gRows = gt.tBodies[0].rows;
                for (var ri = 0; ri < gRows.length; ++ri) {
                    var tName = gRows[ri].cells[0] ? gRows[ri].cells[0].textContent.trim() : '';
                    if (!DATA.teams[tName]) continue;
                    for (var ci = 1; ci <= 4 && ci < gRows[ri].cells.length; ++ci) {
                        var td = gRows[ri].cells[ci];
                        td.classList.add('cond-clickable');
                        td.setAttribute('title', '点击查看进入「' + GROUP_LABELS[ci - 1] + '」的条件');
                        td.setAttribute('data-cond-team', tName);
                        td.setAttribute('data-cond-mode', 'g');
                        td.setAttribute('data-cond-idx', String(ci - 1));
                    }
                }
                var gCard = gt.closest('.card');
                if (gCard) {
                    var h1 = document.createElement('div');
                    h1.className = 'cond-hint';
                    h1.textContent = '提示：点击任意概率格子可查看达成该名次/分组的条件与关键对局影响。';
                    gCard.appendChild(h1);
                }
            }

            var rt = document.querySelector('table.rank-table');
            if (rt && rt.tHead && rt.tHead.rows[0] && rt.tBodies[0]) {
                var ths = rt.tHead.rows[0].cells;
                var rRows = rt.tBodies[0].rows;
                for (var rj = 0; rj < rRows.length; ++rj) {
                    for (var cj = 1; cj < ths.length && cj < rRows[rj].cells.length; ++cj) {
                        var teamN = ths[cj].textContent.trim();
                        if (!DATA.teams[teamN]) continue;
                        var td2 = rRows[rj].cells[cj];
                        td2.classList.add('cond-clickable');
                        td2.setAttribute('title', '点击查看 ' + teamN + ' 获得第' + (rj + 1) + '名的条件');
                        td2.setAttribute('data-cond-team', teamN);
                        td2.setAttribute('data-cond-mode', 'r');
                        td2.setAttribute('data-cond-idx', String(rj));
                    }
                }
                var rCard = rt.closest('.card');
                if (rCard) {
                    var h2 = document.createElement('div');
                    h2.className = 'cond-hint';
                    h2.textContent = '提示：点击任意名次格子可查看拿下该名次的必经路径与关键对局。';
                    rCard.appendChild(h2);
                }
            }

            document.addEventListener('click', function (ev) {
                var td = ev.target.closest('td.cond-clickable');
                if (!td) return;
                renderModal(td.getAttribute('data-cond-team'), td.getAttribute('data-cond-mode'),
                            parseInt(td.getAttribute('data-cond-idx'), 10));
            });
            document.getElementById('ivl-cond-close').addEventListener('click', closeModal);
            backdrop.addEventListener('click', function (ev) {
                if (ev.target === backdrop) closeModal();
            });
            document.addEventListener('keydown', function (ev) {
                if (ev.key === 'Escape' && backdrop.classList.contains('open')) closeModal();
            });
        })();
    </script>
    <!-- cpp-only:end -->
)JS";
    return os.str();
}

}  // namespace ivl
