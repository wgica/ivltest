"""比赛模型：BRD（比分分布）模型。

与主平台（python/ivl_merged.py 与 cpp/src/main.cpp）使用的是**同一套数学**，
但这里是独立实现，不 import 平台的任何代码：

    get_prob   单局比分的泊松归一（5 种小分）
    sim_round  一局 14 种小分差
    sim_bo3    一场 BO3 的 70 维结果分布

结果分布按 (胜者, 净胜局, 平局记录) 聚合，三者就是排名键的全部维度，
所以「一场比赛的分布」可以直接当「一次判定的分布」用。
"""

from __future__ import annotations

from dataclasses import dataclass

# 与平台逐字一致的常量
FACTORIALS = (1, 1, 2, 6, 24, 120)
ROUND_SCORES = ((0, 5), (1, 3), (2, 2), (3, 1), (5, 0))
DIFFS = (-10, -7, -5, -4, -3, -2, 0, 0, 2, 3, 4, 5, 7, 10)


def _poisson_pmf(mean: float, k: int) -> float:
    """泊松分布 P(k)；mean == 0 时退化为「只能是 0」。"""
    if mean == 0.0:
        return 1.0 if k == 0 else 0.0
    return mean ** k * math_exp(-mean) / FACTORIALS[k]


def math_exp(x: float) -> float:
    """单独包一层，方便在测试里替换，也避免局部 import 的名字遮蔽。"""
    import math

    return math.exp(x)


def get_prob(mean_a: float, mean_b: float) -> list[float]:
    """单局 5 种小分的概率（泊松乘积后归一）。"""
    raw = [_poisson_pmf(mean_a, a) * _poisson_pmf(mean_b, b) for a, b in ROUND_SCORES]
    total = sum(raw)
    if total > 0.0:
        return [p / total for p in raw]
    return [0.2] * 5          # 与平台一致：归一失败回落 0.2


def sim_round(p1: list[float], p2: list[float]) -> list[float]:
    """一局的 14 种小分差概率（p1/p2 是上下半场各自的 5 种小分分布）。"""
    return [
        p1[0] * p2[0],
        p1[0] * p2[1] + p1[1] * p2[0],
        p1[0] * p2[2] + p1[2] * p2[0],
        p1[1] * p2[1],
        p1[0] * p2[3] + p1[3] * p2[0],
        p1[1] * p2[2] + p1[2] * p2[1],
        p1[1] * p2[3] + p1[2] * p2[2] + p1[3] * p2[1],
        p1[0] * p2[4] + p1[4] * p2[0],
        p1[2] * p2[3] + p1[3] * p2[2],
        p1[1] * p2[4] + p1[4] * p2[1],
        p1[3] * p2[3],
        p1[2] * p2[4] + p1[4] * p2[2],
        p1[3] * p2[4] + p1[4] * p2[3],
        p1[4] * p2[4],
    ]


def _acc(table: dict, winner: int, nw: int, dc: int, p: float) -> None:
    if p <= 0.0:
        return
    key = (winner, nw, dc)
    table[key] = table.get(key, 0.0) + p


def sim_bo3(stat_a, stat_b) -> dict[tuple[int, int, int], float]:
    """一场 BO3 的结果分布。

    返回 {(胜者, 净胜局, 平局记录): 概率}，全部从 stat_a（前者）的视角：
    胜者 1 = 前者赢，0 = 前者输；净胜局/平局记录也是前者的增量。
    平局记录是**净**记录（一场比赛内双方互为相反数），与平台的
    「平局记录合计为 0」一致。
    """
    pg = []
    for r in range(3):
        s_a, h_a = stat_a[r], stat_a[r + 3]
        s_b, h_b = stat_b[r], stat_b[r + 3]
        pg.append(sim_round(get_prob(s_a, h_b), get_prob(h_a, s_b)))

    table: dict[tuple[int, int, int], float] = {}
    st2: list[tuple[int, int, int, float]] = []

    for i, p1 in enumerate(pg[0]):
        if p1 == 0.0:
            continue
        d1 = DIFFS[i]
        nw1 = (d1 > 0) - (d1 < 0)
        dc1 = 1 if d1 == 0 else 0
        for j, p2 in enumerate(pg[1]):
            if p2 == 0.0:
                continue
            d2 = DIFFS[j]
            nw2 = nw1 + ((d2 > 0) - (d2 < 0))
            dc2 = dc1 + (1 if d2 == 0 else 0)
            p_curr = p1 * p2
            if nw2 == 2:                      # 2:0 提前结束
                _acc(table, 1, 2, 0, p_curr)
            elif nw2 == -2:
                _acc(table, 0, -2, 0, p_curr)
            else:
                st2.append((d1 + d2, nw2, dc2, p_curr))

    for sd, nw, dc, p_st2 in st2:
        for k, p3 in enumerate(pg[2]):
            if p3 == 0.0:
                continue
            d3 = DIFFS[k]
            final_sd = sd + d3
            final_nw = nw + ((d3 > 0) - (d3 < 0))
            final_dc = dc + (1 if d3 == 0 else 0)
            p = p_st2 * p3
            if final_nw > 0:
                _acc(table, 1, final_nw, final_dc, p)
            elif final_nw < 0:
                _acc(table, 0, final_nw, final_dc, p)
            elif final_sd > 0:
                _acc(table, 1, 0, final_dc, p)
            elif final_sd < 0:
                _acc(table, 0, 0, final_dc, p)
            else:                              # 小分也平：对半拆
                _acc(table, 1, 0, final_dc, p / 2.0)
                _acc(table, 0, 0, final_dc, p / 2.0)

    return table


@dataclass(frozen=True)
class MatchModel:
    """一场比赛的抽样表：三列等长，prob 已归一。"""

    winner: tuple[int, ...]     # 1 = 前者赢，0 = 前者输
    nw: tuple[int, ...]         # 前者视角的净胜局增量
    dc: tuple[int, ...]         # 前者视角的平局记录增量
    prob: tuple[float, ...]

    @property
    def first_win_prob(self) -> float:
        return sum(p for w, p in zip(self.winner, self.prob) if w == 1)

    @property
    def second_win_prob(self) -> float:
        return 1.0 - self.first_win_prob

    def total(self) -> float:
        return sum(self.prob)


def build_match_model(stat_first, stat_second) -> MatchModel:
    """按平台口径建表；概率为 0 的格子直接丢掉（抽样时更快）。"""
    table = sim_bo3(stat_first, stat_second)
    items = [(w, nw, dc, p) for (w, nw, dc), p in sorted(table.items()) if p > 0.0]
    return MatchModel(
        winner=tuple(i[0] for i in items),
        nw=tuple(i[1] for i in items),
        dc=tuple(i[2] for i in items),
        prob=tuple(i[3] for i in items),
    )
