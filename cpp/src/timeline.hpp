#pragma once

#include <chrono>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace ivl {

namespace tl_detail {

struct TimelineMatch {
    int a = 0;
    int b = 0;
    int finished = 0;
    int winner = -1; // 0=A, 1=B, -1=未完赛
    int nwDeltaA = 0;
    int dcDeltaA = 0;
};

struct TimelineFrame {
    RankMatrix rk{};
    std::uint16_t rc[kTeams]{};
    double cl[3]{};
};

struct SprintTask {
    int mode = 0; // 0=rolling, 1=full
    int step = 0;
    std::array<std::array<std::array<double, kDetailCount>, kTeams>, kTeams> cum{};
    MatchList remaining;
    ScoreArray nowScore{};
    RankMatrix rankTable{};
    ReachResult reach;
    std::uint64_t seed = 0;
    ConditionReport cond;
};

inline std::vector<CondGroupDef> groupsForFormat(const std::string& fmt) {
    if (fmt == "fmt_8_4g") {
        return defaultCondGroups();
    }
    if (fmt == "fmt_8_playin") {
        return {
            {0, 3, "胜者组（前 4 名）"},
            {4, 7, "附加赛（第 5–8 名）"},
            {8, 9, "淘汰区（第 9–10 名）"},
        };
    }
    if (fmt == "fmt_6") {
        return {
            {0, 3, "胜者组（前 4 名）"},
            {4, 5, "败者组（第 5–6 名）"},
            {6, 9, "淘汰区（第 7–10 名）"},
        };
    }
    return {};
}

inline void writeCondReportJson(std::ostringstream& os, const ConditionReport& cond) {
    using namespace cond_detail;
    os << "{\"m\":[";
    for (std::size_t i = 0; i < cond.matchNames.size(); ++i) {
        os << (i ? "," : "") << "[\"" << jsonEscape(cond.matchNames[i].first) << "\",\""
           << jsonEscape(cond.matchNames[i].second) << "\"]";
    }
    os << "],\"t\":[";
    for (int t = 0; t < kTeams; ++t) {
        const TeamConditions& tc = cond.teams[static_cast<std::size_t>(t)];
        os << (t ? "," : "") << "{\"rem\":" << tc.remCount
           << ",\"mw\":" << tc.minW
           << ",\"xw\":" << tc.maxW
           << ",\"ow\":[";
        for (std::size_t i = 0; i < tc.ownMatchIndices.size(); ++i) {
            os << (i ? "," : "") << tc.ownMatchIndices[i];
        }
        os << "],\"g\":[";
        for (std::size_t g = 0; g < tc.groups.size(); ++g) {
            if (g) os << ",";
            writeCellJson(os, tc.groups[g]);
        }
        os << "],\"r\":[";
        for (int p = 0; p < kTeams; ++p) {
            if (p) os << ",";
            writeCellJson(os, tc.ranks[static_cast<std::size_t>(p)]);
        }
        os << "]}";
    }
    os << "]}";
}

inline void writeModeJson(std::ostringstream& os,
                          const std::vector<TimelineFrame>& frames,
                          const std::vector<const SprintTask*>& condTasks)
{
    os << "{\"frames\":[";
    os << std::fixed << std::setprecision(2);
    for (std::size_t k = 0; k < frames.size(); ++k) {
        const TimelineFrame& fr = frames[k];
        if (k) os << ",";
        os << "{\"rk\":[";
        for (int t = 0; t < kTeams; ++t) {
            if (t) os << ",";
            os << "[";
            for (int p = 0; p < kTeams; ++p) {
                if (p) os << ",";
                os << fr.rk[t][p];
            }
            os << "]";
        }
        os << "],\"rc\":[";
        for (int t = 0; t < kTeams; ++t) {
            if (t) os << ",";
            os << fr.rc[t];
        }
        os << "],\"cl\":[" << fr.cl[0] << "," << fr.cl[1] << "," << fr.cl[2] << "]}";
    }
    os << "],\"cond\":{";
    for (std::size_t i = 0; i < condTasks.size(); ++i) {
        const SprintTask* st = condTasks[i];
        if (i) os << ",";
        os << "\"" << st->step << "\":";
        writeCondReportJson(os, st->cond);
    }
    os << "}}";
}

}  // namespace tl_detail

inline int runTimelineMode(const std::string& inPath,
                           const std::string& outPath,
                           std::int64_t simCount,
                           int reqThreads,
                           std::uint64_t seed,
                           int condSprint,
                           int condSamples)
{
    using namespace tl_detail;

    std::ifstream in(inPath, std::ios::binary);
    if (!in) {
        std::cerr << "错误: 无法打开 timeline 输入文件 " << inPath << "\n";
        return 1;
    }

    std::string seasonId;
    std::string formatCode;
    int totalMatches = 0;
    int finishedMatches = 0;
    bool hasMeta = false;
    bool hasTeams = false;

    League tlLeague;
    tlLeague.names.resize(kTeams);
    tlLeague.stats.resize(kTeams);
    std::vector<TimelineMatch> matches;
    std::array<std::array<double, 6>, kTeams> fullStats{};
    int fullReadCount = 0;
    std::vector<std::array<std::array<double, 6>, kTeams>> rollStats;
    std::vector<int> rollReadCounts;
    std::vector<std::array<std::array<double, 6>, kTeams>> priorStats;
    std::vector<int> priorReadCounts;
    bool hasPriorStats = false;

    std::string line;
    while (std::getline(in, line)) {
        stripBom(line);
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        const std::vector<std::string> parts = splitWhitespace(line);
        if (parts.empty()) continue;

        if (parts[0] == "META" && parts.size() >= 5) {
            seasonId = parts[1];
            formatCode = parts[2];
            totalMatches = std::atoi(parts[3].c_str());
            finishedMatches = std::atoi(parts[4].c_str());
            if (totalMatches <= 0 || finishedMatches < 0 || finishedMatches > totalMatches) {
                std::cerr << "错误: timeline META 参数越界\n";
                return 1;
            }
            rollStats.resize(static_cast<std::size_t>(finishedMatches + 1));
            rollReadCounts.assign(static_cast<std::size_t>(finishedMatches + 1), 0);
            priorStats.resize(static_cast<std::size_t>(finishedMatches + 1));
            priorReadCounts.assign(static_cast<std::size_t>(finishedMatches + 1), 0);
            hasMeta = true;
        } else if (parts[0] == "TEAMS" && parts.size() == 1 + static_cast<std::size_t>(kTeams)) {
            for (int t = 0; t < kTeams; ++t) {
                tlLeague.names[static_cast<std::size_t>(t)] = toLowerAscii(parts[static_cast<std::size_t>(1 + t)]);
            }
            hasTeams = true;
        } else if (parts[0] == "MATCH" && parts.size() >= 7) {
            TimelineMatch m;
            m.a = std::atoi(parts[1].c_str());
            m.b = std::atoi(parts[2].c_str());
            m.finished = std::atoi(parts[3].c_str());
            m.winner = std::atoi(parts[4].c_str());
            m.nwDeltaA = std::atoi(parts[5].c_str());
            m.dcDeltaA = std::atoi(parts[6].c_str());
            if (m.a < 0 || m.a >= kTeams || m.b < 0 || m.b >= kTeams || m.a == m.b) {
                std::cerr << "错误: timeline MATCH 队伍编号越界\n";
                return 1;
            }
            matches.push_back(m);
        } else if (parts[0] == "FULLSTATS" && parts.size() >= 8) {
            const int t = std::atoi(parts[1].c_str());
            if (t < 0 || t >= kTeams) {
                std::cerr << "错误: timeline FULLSTATS 队伍编号越界\n";
                return 1;
            }
            for (int k = 0; k < 6; ++k) {
                fullStats[static_cast<std::size_t>(t)][static_cast<std::size_t>(k)] =
                    std::strtod(parts[static_cast<std::size_t>(2 + k)].c_str(), nullptr);
            }
            ++fullReadCount;
        } else if (parts[0] == "ROLLSTATS" && parts.size() >= 9) {
            const int step = std::atoi(parts[1].c_str());
            const int t = std::atoi(parts[2].c_str());
            if (step < 0 || step > finishedMatches || t < 0 || t >= kTeams) {
                std::cerr << "错误: timeline ROLLSTATS 下标越界\n";
                return 1;
            }
            for (int k = 0; k < 6; ++k) {
                rollStats[static_cast<std::size_t>(step)][static_cast<std::size_t>(t)][static_cast<std::size_t>(k)] =
                    std::strtod(parts[static_cast<std::size_t>(3 + k)].c_str(), nullptr);
            }
            ++rollReadCounts[static_cast<std::size_t>(step)];
        } else if (parts[0] == "PRIORSTATS" && parts.size() >= 9) {
            const int step = std::atoi(parts[1].c_str());
            const int t = std::atoi(parts[2].c_str());
            if (step < 0 || step > finishedMatches || t < 0 || t >= kTeams) {
                std::cerr << "错误: timeline PRIORSTATS 下标越界\n";
                return 1;
            }
            for (int k = 0; k < 6; ++k) {
                priorStats[static_cast<std::size_t>(step)][static_cast<std::size_t>(t)][static_cast<std::size_t>(k)] =
                    std::strtod(parts[static_cast<std::size_t>(3 + k)].c_str(), nullptr);
            }
            ++priorReadCounts[static_cast<std::size_t>(step)];
            hasPriorStats = true;
        }
    }

    const std::vector<CondGroupDef> groupDefs = groupsForFormat(formatCode);
    if (!hasMeta || !hasTeams || groupDefs.empty() ||
        static_cast<int>(matches.size()) != totalMatches || fullReadCount < kTeams) {
        std::cerr << "错误: timeline 输入文件结构不完整 (" << inPath << ")\n";
        return 1;
    }
    for (int k = 0; k <= finishedMatches; ++k) {
        if (rollReadCounts[static_cast<std::size_t>(k)] < kTeams) {
            std::cerr << "错误: timeline 第 " << k << " 步 ROLLSTATS 缺失\n";
            return 1;
        }
        if (hasPriorStats && priorReadCounts[static_cast<std::size_t>(k)] < kTeams) {
            std::cerr << "错误: timeline 第 " << k << " 步 PRIORSTATS 缺失\n";
            return 1;
        }
    }

    int threads = reqThreads;
    if (threads <= 0) threads = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
    if (threads > 64) threads = 64;

    if (condSamples < 64) condSamples = 64;
    condSamples = ((condSamples + 63) / 64) * 64;

    const League* prevLeague = gLeague;
    struct LeagueGuard {
        const League* oldPtr;
        ~LeagueGuard() { gLeague = oldPtr; }
    } guard{prevLeague};
    tlLeague.stats = std::vector<std::array<double, 6>>(fullStats.begin(), fullStats.end());
    gLeague = &tlLeague;

    // 预计算每一步 k=0..finishedMatches 的累计积分
    std::vector<std::array<std::array<int, 4>, kTeams>> scoresPerStep(
        static_cast<std::size_t>(finishedMatches + 1));
    for (int k = 0; k < finishedMatches; ++k) {
        scoresPerStep[static_cast<std::size_t>(k + 1)] = scoresPerStep[static_cast<std::size_t>(k)];
        auto& sc = scoresPerStep[static_cast<std::size_t>(k + 1)];
        const TimelineMatch& m = matches[static_cast<std::size_t>(k)];
        if (m.finished && (m.winner == 0 || m.winner == 1)) {
            if (m.winner == 0) {
                sc[static_cast<std::size_t>(m.a)][0] += 1;
                sc[static_cast<std::size_t>(m.b)][1] += 1;
            } else {
                sc[static_cast<std::size_t>(m.b)][0] += 1;
                sc[static_cast<std::size_t>(m.a)][1] += 1;
            }
            sc[static_cast<std::size_t>(m.a)][2] += m.nwDeltaA;
            sc[static_cast<std::size_t>(m.b)][2] -= m.nwDeltaA;
            sc[static_cast<std::size_t>(m.a)][3] += m.dcDeltaA;
            sc[static_cast<std::size_t>(m.b)][3] -= m.dcDeltaA;
        }
    }

    // 预计算全季实力 ResultTable（mode=1 共享）
    ResultTable fullTable{};
    std::memset(fullTable, 0, sizeof(fullTable));
    for (int i = 0; i < kTeams; ++i) {
        for (int j = i + 1; j < kTeams; ++j) {
            simBo3(fullStats[static_cast<std::size_t>(i)].data(),
                   fullStats[static_cast<std::size_t>(j)].data(),
                   fullTable[i][j]);
        }
    }

    const std::string simLabel = simShortLabel(simCount);
    const auto tStart = std::chrono::steady_clock::now();
    double simMs = 0.0;
    double reachMs = 0.0;

    const int numModes = hasPriorStats ? 3 : 2; // 0=rolling, 1=full, 2=prior
    std::vector<TimelineFrame> framesPerMode[3];
    for (int m = 0; m < numModes; ++m)
        framesPerMode[m].resize(static_cast<std::size_t>(finishedMatches + 1));
    std::vector<SprintTask> sprintTasks;

    for (int k = 0; k <= finishedMatches; ++k) {
        MatchList remaining;
        remaining.reserve(static_cast<std::size_t>(totalMatches - k));
        for (int mi = k; mi < totalMatches; ++mi) {
            const TimelineMatch& m = matches[static_cast<std::size_t>(mi)];
            // 查表仅填充上三角 (i < j)，必须将对阵索引规范化为 (min, max)
            remaining.emplace_back(std::min(m.a, m.b), std::max(m.a, m.b));
        }

        ScoreArray nowSc{};
        for (int t = 0; t < kTeams; ++t)
            for (int c = 0; c < 4; ++c)
                nowSc[t][c] = scoresPerStep[static_cast<std::size_t>(k)][static_cast<std::size_t>(t)][static_cast<std::size_t>(c)];

        SimOutput outs[3];
        CumTable cums[3]{};
        std::uint64_t stepSeeds[3]{};
        RankMatrix unionHits{};
        std::memset(unionHits, 0, sizeof(unionHits));

        for (int mode = 0; mode < numModes; ++mode) {
            if (mode == 0 || mode == 2) {
                ResultTable stepTable{};
                std::memset(stepTable, 0, sizeof(stepTable));
                const auto& st = (mode == 0)
                    ? rollStats[static_cast<std::size_t>(k)]
                    : priorStats[static_cast<std::size_t>(k)];
                for (int i = 0; i < kTeams; ++i) {
                    for (int j = i + 1; j < kTeams; ++j) {
                        simBo3(st[static_cast<std::size_t>(i)].data(),
                               st[static_cast<std::size_t>(j)].data(),
                               stepTable[i][j]);
                    }
                }
                flattenCumulative(stepTable, remaining, cums[mode]);
            } else {
                flattenCumulative(fullTable, remaining, cums[mode]);
            }

            stepSeeds[mode] =
                seed ^ (static_cast<std::uint64_t>(mode) * 0x9E3779B97F4A7C15ULL) ^
                (static_cast<std::uint64_t>(k) * 0xBF58476D1CE4E5B9ULL);

            const auto ts0 = std::chrono::steady_clock::now();
            outs[mode] = runSimulation(cums[mode], remaining, nowSc, simCount, threads, stepSeeds[mode]);
            const auto ts1 = std::chrono::steady_clock::now();
            simMs += std::chrono::duration<double, std::milli>(ts1 - ts0).count();

            for (int t = 0; t < kTeams; ++t)
                for (int p = 0; p < kTeams; ++p)
                    unionHits[t][p] += outs[mode].rankTable[t][p];
        }

        // 数学可达性与实力模型无关，每步只算一次并共享给全部模式（速度提升 2–3×）
        const auto tr0 = std::chrono::steady_clock::now();
        const ReachResult reach = computeReachable(nowSc, remaining, &unionHits, 200000);
        const auto tr1 = std::chrono::steady_clock::now();
        reachMs += std::chrono::duration<double, std::milli>(tr1 - tr0).count();

        std::uint16_t rcMask[kTeams]{};
        for (int t = 0; t < kTeams; ++t) {
            std::uint16_t mask = 0;
            for (int p = 0; p < kTeams; ++p) {
                if (!reach.analyzed || reach.reach[t][p])
                    mask = static_cast<std::uint16_t>(mask | (1U << p));
            }
            rcMask[t] = mask;
        }

        const bool isSprint = (condSprint > 0 && !remaining.empty() && static_cast<int>(remaining.size()) <= condSprint);
        for (int mode = 0; mode < numModes; ++mode) {
            TimelineFrame& fr = framesPerMode[mode][static_cast<std::size_t>(k)];
            std::memcpy(fr.rk, outs[mode].rankTable, sizeof(fr.rk));
            std::memcpy(fr.rc, rcMask, sizeof(fr.rc));
            fr.cl[0] = outs[mode].winnerLine;
            fr.cl[1] = outs[mode].playoffALine;
            fr.cl[2] = outs[mode].playoffBLine;

            if (isSprint) {
                SprintTask task;
                task.mode = mode;
                task.step = k;
                for (int i = 0; i < kTeams; ++i)
                    for (int j = 0; j < kTeams; ++j)
                        for (int d = 0; d < kDetailCount; ++d)
                            task.cum[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)][static_cast<std::size_t>(d)] = cums[mode][i][j][d];
                task.remaining = remaining;
                std::memcpy(task.nowScore, nowSc, sizeof(task.nowScore));
                std::memcpy(task.rankTable, outs[mode].rankTable, sizeof(task.rankTable));
                task.reach = reach;
                task.seed = stepSeeds[mode] ^ 0xA5A5A5A5A5A5A5A5ULL;
                sprintTasks.push_back(std::move(task));
            }
        }
    }

    // 并行执行冲刺期条件挖掘（gLeague 只读，无共享写状态）
    const auto tc0 = std::chrono::steady_clock::now();
    if (!sprintTasks.empty()) {
        const int nTasks = static_cast<int>(sprintTasks.size());
        const int nWorkers = std::min(threads, nTasks);
        auto condWorker = [&](int wid) {
            for (int ti = wid; ti < nTasks; ti += nWorkers) {
                SprintTask& st = sprintTasks[static_cast<std::size_t>(ti)];
                CumTable localCum{};
                for (int i = 0; i < kTeams; ++i)
                    for (int j = 0; j < kTeams; ++j)
                        for (int d = 0; d < kDetailCount; ++d)
                            localCum[i][j][d] = st.cum[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)][static_cast<std::size_t>(d)];
                st.cond = analyzeConditions(localCum, st.remaining, st.nowScore, st.rankTable, st.reach,
                                            simCount, simLabel, st.seed, groupDefs, condSamples);
            }
        };
        if (nWorkers <= 1) {
            condWorker(0);
        } else {
            std::vector<std::thread> pool;
            pool.reserve(static_cast<std::size_t>(nWorkers));
            for (int w = 1; w < nWorkers; ++w) pool.emplace_back(condWorker, w);
            condWorker(0);
            for (auto& th : pool) th.join();
        }
    }
    const auto tc1 = std::chrono::steady_clock::now();
    const double condMs = std::chrono::duration<double, std::milli>(tc1 - tc0).count();

    std::vector<const SprintTask*> condByMode[3];
    for (const SprintTask& st : sprintTasks) {
        condByMode[st.mode].push_back(&st);
    }

    std::ostringstream os;
    os << "{\"seasonId\":\"" << cond_detail::jsonEscape(seasonId) << "\""
       << ",\"format\":\"" << cond_detail::jsonEscape(formatCode) << "\""
       << ",\"simCount\":" << simCount
       << ",\"condSamples\":" << (condSprint > 0 ? condSamples : 0)
       << ",\"condSprint\":" << condSprint
       << ",\"modes\":{\"rolling\":";
    writeModeJson(os, framesPerMode[0], condByMode[0]);
    if (hasPriorStats) {
        os << ",\"prior\":";
        writeModeJson(os, framesPerMode[2], condByMode[2]);
    }
    os << ",\"full\":";
    writeModeJson(os, framesPerMode[1], condByMode[1]);
    os << "}}";

    std::ofstream out(outPath, std::ios::binary);
    if (!out) {
        std::cerr << "错误: 无法写入 timeline 输出文件 " << outPath << "\n";
        return 1;
    }
    out << os.str();

    const auto tEnd = std::chrono::steady_clock::now();
    const double totalSec = std::chrono::duration<double>(tEnd - tStart).count();
    std::cout << "[timeline] " << seasonId << " (" << formatCode << "): "
              << (finishedMatches + 1) << " 帧×" << numModes << " | sim=" << simCount
              << " | 耗时 " << std::fixed << std::setprecision(2) << totalSec << "s"
              << " (模拟 " << std::setprecision(2) << (simMs / 1000.0) << "s"
              << ", 可达性 " << std::setprecision(2) << (reachMs / 1000.0) << "s"
              << ", 条件 " << std::setprecision(2) << (condMs / 1000.0) << "s, "
              << sprintTasks.size() << " 任务)\n";
    return 0;
}

}  // namespace ivl
