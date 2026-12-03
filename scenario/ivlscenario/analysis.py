"""情景分析引擎：模拟剩余赛程 → 找出「到达目标名次」的条件与概率。

设计
----
1. 剩余比赛全部独立抽样（用 model.build_match_model 的
   (胜者, 净胜局, 平局记录) 分布），每抽一次得到一整套最终战绩，
   按平台排序键排名 —— 与主平台口径一致。
2. 条件按优先级分层展开：
       第一层 own   自己的胜场（自己剩余 m 场赢几场）
       第二层 net   最终净胜局门槛
       第三层 rival 其他队伍的结果（谁赢谁、谁必须输）
   低层条件只在高层的子集里寻找，天然满足「先靠自己、再比净胜、
   最后才指望别人」。
3. 每条路径 = 一组条件之合取，且在样本里达成率 100%（充分路径）。
   路径之间互斥（胜场桶不同 / 净胜局分段 / 对手条件取补集），
   概率可直接相加。
4. 多条路径按概率从高到低输出；概括不了的残差单独给出概率。
"""

from __future__ import annotations

from dataclasses import dataclass, field

import numpy as np

from .league import League
from .model import MatchModel, build_match_model
from .targets import Goal

DEFAULT_SIMS = 200_000
# 达成率视为「必然」的容差（抽样噪声）
SURE_RATE = 0.999
# 组内最少样本：max(60, sims // 800)，20 万次 → 250
MIN_GROUP_RATIO = 800
# 一条路径最多再叠加几层条件（自己胜场之外）
MAX_DEPTH = 3
# 一条路径里「对手条件」最多几条
MAX_RIVAL_COND = 2
# 拆到底仍不满足此达成率的组合，不单独列路径（进残差）
NEAR_RATE = 0.80
# 低于此达成率的组合直接当作死路
DEAD_RATE = 0.20
# 概率低于此值的对手条件不拿来当条件（太偏门，读者没法用）
MIN_ATOM_SHARE = 0.05
# 概率低于此值的路径不单独列出
MIN_PATH_SHARE = 0.001
# 队伍级条件（「某队至少输 k 场」）比单场条件更好读
TEAM_ATOM_BONUS = 1.12
# 净胜局条件比对手条件更贴近「靠自己」
NET_BONUS = 1.25
# 拆不动的近似分支最多补几条
MAX_TAILS = 4
MAX_PATHS = 10
MAX_DOOMED = 5
MAX_NOTES = 3

LAYER_ORDER = {"own": 0, "net": 1, "rival": 2}


@dataclass
class World:
    """一次模拟的结果集：每行是一次完整的赛季结局。"""

    league: League
    sims: int
    seed: int
    wins: np.ndarray      # (S, T) 最终胜场
    net: np.ndarray       # (S, T) 最终净胜局
    draws: np.ndarray     # (S, T) 最终平局记录
    ranks: np.ndarray     # (S, T) 最终名次（1 起）
    home_win: dict[tuple[str, str], np.ndarray]   # 每场比赛主队是否获胜 (S,)

    def team_index(self, team: str) -> int:
        return self.league.index(team)

    def own_flags(self, team: str) -> np.ndarray:
        """(S, m) 自己的每场剩余比赛是否获胜。"""
        name = self.league.resolve(team)
        cols = []
        for home, away in self.league.matches_of(name):
            w = self.home_win[(home, away)]
            cols.append(w if home == name else ~w)
        if not cols:
            return np.zeros((self.sims, 0), dtype=bool)
        return np.stack(cols, axis=1)


@dataclass
class Condition:
    """一条可读条件；layer = own / net / rival，对应优先级。"""

    text: str
    layer: str


@dataclass
class Path:
    """一条充分路径：条件合取 → 必然达成。"""

    conditions: list[Condition]
    prob: float            # 条件同时成立的概率
    count: int             # 条件成立的样本数
    hits: int              # 其中达成的样本数
    layer: str = "own"     # 最深的层次，用于展示

    @property
    def rate(self) -> float:
        """条件成立的前提下，达成目标的概率。"""
        return self.hits / self.count if self.count else 0.0

    @property
    def certain(self) -> bool:
        """True = 条件成立就必然达成（充分条件）。"""
        return self.rate >= SURE_RATE

    @property
    def contribution(self) -> float:
        """这条路径为总概率贡献了多少（= P(条件) × P(达成|条件)）。"""
        return self.prob * self.rate

    def text(self) -> str:
        conds = sorted(self.conditions, key=lambda c: LAYER_ORDER[c.layer])
        return "，且 ".join(c.text for c in conds)


@dataclass
class Analysis:
    team: str
    goal: Goal
    sims: int
    seed: int
    prob: float                            # 达成目标的总体概率
    rank_dist: list[tuple[int, float]]     # 最终名次分布
    own_matches: tuple[tuple[str, str], ...]
    necessary: list[Condition]             # 经验必要条件
    paths: list[Path]                      # 充分路径（降序）
    coverage: float                        # 全部列出路径覆盖的概率
    residual: float                        # 未能概括的残差
    doomed: list[tuple[str, float]]        # 「这样就没戏了」的情形
    notes: list[str] = field(default_factory=list)

    def best_single(self) -> Path | None:
        """只需一条条件（不含其他队伍）就能确保达成的最大路径。"""
        for p in self.paths:
            if all(c.layer != "rival" for c in p.conditions):
                return p
        return None


def simulate(league: League, sims: int = DEFAULT_SIMS, seed: int = 20260101) -> World:
    """对剩余赛程做 sims 次独立抽样。"""
    rng = np.random.default_rng(seed)
    n = league.size
    index = {t: i for i, t in enumerate(league.teams)}

    wins = np.zeros((sims, n), dtype=np.int32)
    net = np.zeros((sims, n), dtype=np.int32)
    draws = np.zeros((sims, n), dtype=np.int32)
    for t, rec in league.records.items():
        i = index[t]
        wins[:, i] = rec.wins
        net[:, i] = rec.net_rounds
        draws[:, i] = rec.draws

    home_win: dict[tuple[str, str], np.ndarray] = {}
    for match in league.remaining:
        home, away = match
        i, j = index[home], index[away]
        model: MatchModel = build_match_model(league.stats[home], league.stats[away])
        cum = np.cumsum(model.prob)
        cum[-1] = 1.0
        pick = np.minimum(np.searchsorted(cum, rng.random(sims), side="right"),
                          len(model.prob) - 1)

        w = np.asarray(model.winner, dtype=np.int32)[pick]      # 1 = 主队赢
        d_nw = np.asarray(model.nw, dtype=np.int32)[pick]
        d_dc = np.asarray(model.dc, dtype=np.int32)[pick]

        wins[:, i] += w
        wins[:, j] += 1 - w
        net[:, i] += d_nw
        net[:, j] -= d_nw
        draws[:, i] += d_dc
        draws[:, j] -= d_dc
        home_win[match] = w.astype(bool)

    key = (-wins.astype(np.int64) * 10000
           - net.astype(np.int64) * 100
           - draws.astype(np.int64))
    order = np.argsort(key, axis=1, kind="stable")     # 同键按队伍索引稳定排序
    ranks = np.empty_like(order, dtype=np.int32)
    np.put_along_axis(ranks, order, np.arange(1, n + 1, dtype=np.int32)[None, :], axis=1)

    return World(league, sims, seed, wins, net, draws, ranks, home_win)


# ---------------------------------------------------------------------------
# 可切分条件：一对互补的布尔掩码 + 两种写法
# ---------------------------------------------------------------------------
@dataclass(frozen=True)
class Split:
    pos_text: str
    neg_text: str
    pos: np.ndarray
    neg: np.ndarray
    layer: str            # "net" | "rival"
    key: tuple            # 同一分支内去重：同一队伍/同一维度只用一次
    bonus: float
    value: int | None = None   # net 条件的门槛值


def _rival_splits(world: World, team: str) -> list[Split]:
    """「其他队伍」条件：某队至少输几场、某队全胜、单场谁赢谁。"""
    league = world.league
    splits: list[Split] = []

    for other in league.teams:
        if other == team:
            continue
        ms = league.matches_of(other)
        if not ms:
            continue
        losses = np.zeros(world.sims, dtype=np.int32)
        for home, away in ms:
            w = world.home_win[(home, away)]
            losses += (~w) if other == home else w
        top = int(losses.max())
        for k in range(1, top + 1):
            splits.append(Split(f"{other} 至少输 {k} 场", f"{other} 最多输 {k - 1} 场",
                                losses >= k, losses < k, "rival", ("team", other),
                                TEAM_ATOM_BONUS))
        splits.append(Split(f"{other} 全胜", f"{other} 至少输 1 场",
                            losses == 0, losses > 0, "rival", ("team", other),
                            TEAM_ATOM_BONUS))

    for match in league.remaining:
        home, away = match
        w = world.home_win[match]
        splits.append(Split(f"{home} 击败 {away}", f"{away} 击败 {home}",
                            w, ~w, "rival", ("match", home, away), 1.0))
    # 太偏门的条件不当条件用
    return [s for s in splits
            if min(float(s.pos.mean()), float(s.neg.mean())) >= MIN_ATOM_SHARE]


def _net_splits(net_ti: np.ndarray) -> list[Split]:
    """「最终净胜局 ≥ t」这一维度的候选门槛。"""
    vals = np.unique(net_ti)
    cand = vals[:-1]
    if len(cand) > 24:
        cand = cand[np.linspace(0, len(cand) - 1, 24).round().astype(int)]
    out: list[Split] = []
    for i, t in enumerate(cand):
        t = int(t)
        # 净胜局门槛之间是嵌套的，允许多次切，才能刻出
        # 「-2 ≤ 净胜局 < 5」这种区间
        out.append(Split(f"最终净胜局 ≥ {t:+d}", f"最终净胜局 < {t:+d}",
                         net_ti >= t, net_ti < t, "net", ("net", i), NET_BONUS, t))
    return out


def _score(mask: np.ndarray, hit: np.ndarray, split: Split, mg: int) -> float:
    """切分质量：优先「切完能让某个分支 100% 或 0%」。

    纯信息增益会挑出两边都还是乱七八糟的切法，读者看完仍然不知道
    要指望什么；这里以「能封口多少样本」为主，封不了口时退化为
    「把达成与落空分得多开」。
    """
    left = mask & split.pos
    right = mask & split.neg
    nl, nr = int(left.sum()), int(right.sum())
    if nl < mg or nr < mg:
        return -1.0
    hl = int(hit[left].sum())
    hr = int(hit[right].sum())
    if hl == 0 and hr == 0:
        return -1.0
    pure = 0
    if hl and hl / nl >= SURE_RATE:
        pure += nl
    if hr and hr / nr >= SURE_RATE:
        pure += nr
    if pure:
        return pure * split.bonus
    sep = abs(hl / nl - hr / nr)
    return sep * (nl + nr) / max(nl + nr, 1) * split.bonus * 0.5


# ---------------------------------------------------------------------------
# 分析主体
# ---------------------------------------------------------------------------
class _Collector:
    """收集路径、覆盖与死路。"""

    def __init__(self, sims: int, hit: np.ndarray) -> None:
        self.sims = sims
        self.hit = hit
        self.paths: list[Path] = []
        self.covered = np.zeros(sims, dtype=bool)
        self.doomed: list[tuple[str, float, int]] = []   # (文本, 概率, 深度)
        # 拆不动但达成率不低的分支：去重后作为「近似路径」补充
        self.tail: list[tuple[list[Condition], int | None, int | None, np.ndarray]] = []

    def add(self, conds: list[Condition], mask: np.ndarray) -> None:
        c = int(mask.sum())
        h = int(self.hit[mask].sum())
        layer = max((cnd.layer for cnd in conds), key=lambda x: LAYER_ORDER[x], default="own")
        self.paths.append(Path(list(conds), c / self.sims, c, h, layer))
        self.covered |= mask

    def dead(self, text: str, mask: np.ndarray, depth: int) -> None:
        self.doomed.append((text, int(mask.sum()) / self.sims, depth))


def _net_text(lo: int | None, hi: int | None) -> str | None:
    """净胜局区间 → 人话。"""
    if lo is None and hi is None:
        return None
    if hi is None:
        return f"最终净胜局 ≥ {lo:+d}"
    if lo is None:
        return f"最终净胜局 < {hi:+d}"
    if hi - lo == 1:
        return f"最终净胜局 = {lo:+d}"
    return f"最终净胜局在 {lo:+d} ~ {hi - 1:+d} 之间"


def _expand(conds: list[Condition], lo: int | None, hi: int | None) -> list[Condition]:
    text = _net_text(lo, hi)
    out = list(conds)
    if text is not None:
        out.append(Condition(text, "net"))
    return out


def _leaf_text(conds: list[Condition], lo: int | None, hi: int | None) -> str:
    """叶子的完整描述，用于死路去重（避免「≥ +0 且 < +0」这类自相矛盾）。"""
    return "，且 ".join(c.text for c in _expand(conds, lo, hi))


def _grow(node: np.ndarray, conds: list[Condition], lo: int | None, hi: int | None,
          splits: list[Split], used_key: frozenset, rivals: int, depth: int,
          col: _Collector, mg: int) -> None:
    """贪心决策树：只在 100% / 0% 处封口，否则继续拆，拆不动就留残差。

    lo/hi 是当前分支的净胜局区间（lo 含、hi 不含），同一维度的多次
    切分合并成一条区间条件，不会出现「≥ +1 且 ≥ +2」的重复表述。
    """
    c = int(node.sum())
    if c < mg:
        return
    hit = col.hit
    h = int(hit[node].sum())
    if h == 0:
        if conds or lo is not None or hi is not None:
            col.dead(_leaf_text(conds, lo, hi), node, depth)
        return
    rate = h / c
    if rate >= SURE_RATE:
        col.add(_expand(conds, lo, hi), node)
        return
    if depth >= MAX_DEPTH:
        # 拆到头了：达成率够高的记为「基本满足」，够低的记为死路
        if rate >= NEAR_RATE:
            col.add(_expand(conds, lo, hi), node)
        elif rate <= DEAD_RATE:
            col.dead(_leaf_text(conds, lo, hi), node, depth)
        return

    best, best_score = None, 0.0
    for s in splits:
        if s.key in used_key:
            continue
        if s.layer == "rival" and rivals >= MAX_RIVAL_COND:
            continue
        if int((node & s.pos).sum()) == c or int((node & s.neg).sum()) == c:
            continue                     # 已经整体落在这一侧，切了没意义
        sc = _score(node, hit, s, mg)
        if sc > best_score:
            best, best_score = s, sc
    if best is None:
        col.tail.append((conds, lo, hi, node))
        return

    used2 = used_key | {best.key}
    if best.layer == "net":
        t = int(best.value)
        lo2 = t if lo is None else max(lo, t)
        hi2 = t if hi is None else min(hi, t)
        _grow(node & best.pos, conds, lo2, hi, splits, used2, rivals, depth + 1, col, mg)
        _grow(node & best.neg, conds, lo, hi2, splits, used2, rivals, depth + 1, col, mg)
        return

    pos_conds = conds + [Condition(best.pos_text, best.layer)]
    neg_conds = conds + [Condition(best.neg_text, best.layer)]
    extra = 1 if best.layer == "rival" else 0
    _grow(node & best.pos, pos_conds, lo, hi, splits, used2, rivals + extra,
          depth + 1, col, mg)
    _grow(node & best.neg, neg_conds, lo, hi, splits, used2, rivals + extra,
          depth + 1, col, mg)


def analyze(world: World, team: str, goal: Goal, max_paths: int = MAX_PATHS) -> Analysis:
    league = world.league
    name = league.resolve(team)
    ti = league.index(name)
    sims = world.sims
    mg = max(60, sims // MIN_GROUP_RATIO)
    own = league.matches_of(name)
    m = len(own)

    hit = goal.mask(world.ranks[:, ti])
    prob = float(hit.mean())
    rank_dist = [(r, float((world.ranks[:, ti] == r).mean()))
                 for r in range(1, league.size + 1)]
    rank_dist = [x for x in rank_dist if x[1] > 0.0]
    col = _Collector(sims, hit)

    # ---- 没有剩余比赛：结果是确定的 ----
    if m == 0:
        rank = int(world.ranks[0, ti])
        ok = goal.hit(rank)
        cond = [Condition(f"赛程已结束，最终第 {rank} 名", "own")]
        paths = [Path(cond, prob, sims, sims if ok else 0, "own")]
        return Analysis(name, goal, sims, world.seed, prob, rank_dist, own, [], paths,
                        prob if ok else 0.0, 0.0 if ok else prob, [], [])

    flags = world.own_flags(name)
    win_count = flags.sum(axis=1)
    net_ti = world.net[:, ti]
    net_splits = _net_splits(net_ti)
    rival_splits = _rival_splits(world, name)
    splits = net_splits + rival_splits

    def own_text(k: int) -> str:
        if k == m:
            return f"自己剩余 {m} 场全赢"
        if k == 0:
            return f"自己剩余 {m} 场全输"
        return f"自己剩余 {m} 场赢 {k} 场"

    bucket = {k: (win_count == k) for k in range(m + 1)}

    # ---- 第一层：自己的胜场（从全赢往下找连续的必然档位）----
    sure_k = None
    for k in range(m, -1, -1):
        sub = bucket[k]
        if int(sub.sum()) < mg or float(hit[sub].mean()) < SURE_RATE:
            break
        sure_k = k
    if sure_k is not None:
        text = (f"自己剩余 {m} 场至少赢 {sure_k} 场" if sure_k > 0
                else f"自己剩余 {m} 场无论输赢")
        col.add([Condition(text, "own")], win_count >= sure_k)

    # ---- 赢太少就彻底没戏（从 0 往上连续的 0% 档位）----
    doomed_upto = -1
    for k in range(0, m + 1):
        sub = bucket[k]
        if int(sub.sum()) < mg:
            break
        if int(hit[sub].sum()) == 0:
            doomed_upto = k
        else:
            break
    if doomed_upto >= 0:
        col.dead(f"自己剩余 {m} 场最多赢 {doomed_upto} 场"
                 if doomed_upto > 0 else f"自己剩余 {m} 场全输",
                 win_count <= doomed_upto, 0)

    # ---- 其余档位逐个拆：净胜局 → 其他队伍 ----
    top_k = m if sure_k is None else sure_k - 1
    for k in range(top_k, -1, -1):
        sub = bucket[k]
        c = int(sub.sum())
        if c < mg:
            continue
        if int(hit[sub].sum()) == 0:
            continue
        base = [Condition(own_text(k), "own")]
        if float(hit[sub].mean()) >= SURE_RATE:
            col.add(base, sub)
            continue
        _grow(sub, base, None, None, splits, frozenset(), 0, 0, col, mg)

    # ---- 拆不动的分支：分支间互相重叠，去重后取达成率最高的补几条 ----
    seen: set[str] = set()
    tails: list[tuple[float, int, list[Condition], np.ndarray]] = []
    for conds, lo, hi, mask in col.tail:
        n = int(mask.sum())
        if n < mg:
            continue
        h = int(hit[mask].sum())
        if h / n < NEAR_RATE:
            continue
        text = _leaf_text(conds, lo, hi)
        if text in seen:
            continue
        seen.add(text)
        tails.append((n / sims * (h / n), n, _expand(conds, lo, hi), mask))
    tails.sort(key=lambda x: (-x[0], -x[1]))
    for _, _, conds, mask in tails[:MAX_TAILS]:
        if conds:
            col.add(conds, mask)

    # ---- 经验必要条件：达成情形里 SURE_RATE 以上都成立的界限 ----
    necessary: list[Condition] = []
    if hit.any():
        idx = int((1.0 - SURE_RATE) * int(hit.sum()))
        min_wins = int(np.sort(win_count[hit])[idx])
        if min_wins > 0:
            necessary.append(Condition(f"自己剩余 {m} 场至少赢 {min_wins} 场", "own"))
        min_net = int(np.sort(net_ti[hit])[idx])
        necessary.append(Condition(f"最终净胜局 ≥ {min_net:+d}", "net"))
        # 对手侧：在达成样本里，哪些「至少输 k 场」几乎总成立；
        # 取能成立的最宽松阈值（k 最小），太容易成立的（>0.85）不算条件。
        # 每队本赛季总场次 = 已打 + 剩余，输场 = 总场次 - 最终胜场。
        totals = np.array([league.records[t].played + league.match_count_of(t)
                           for t in league.teams])
        losses = totals[None, :] - world.wins
        strong: list[tuple[float, str]] = []
        sample_ok = int(hit.sum()) >= 200
        for other in range(league.size if sample_ok else 0):
            if other == ti:
                continue
            for k in range(1, int(losses[:, other].max()) + 1):
                pos = losses[:, other] >= k
                share = float(pos.mean())
                if share > 0.85:      # 太容易成立，不算条件
                    continue
                if share < 0.05:      # 再往上就太罕见了，没有说服力
                    break
                if float(pos[hit].mean()) >= SURE_RATE:
                    strong.append((share, f"{league.teams[other]} 至少输 {k} 场"))
                    break
        strong.sort(key=lambda x: x[0])
        for _, text in strong[:2]:
            necessary.append(Condition(text, "rival"))

    # ---- 死路：只要「这样说就完了」的短条件，长条件的说服力不值得占版面 ----
    seen: set[str] = set()
    doomed: list[tuple[str, float]] = []
    short = [(t, p) for t, p, d in col.doomed if d <= 1 and p >= 0.01]
    short.sort(key=lambda x: -x[1])
    for text, p in short:
        if text in seen:
            continue
        seen.add(text)
        doomed.append((text, p))
        if len(doomed) >= MAX_DOOMED:
            break

    # ---- 排序与截断：充分路径在前，按贡献（条件概率 × 达成率）降序 ----
    # 用户要求「概率大的排前面」：先充分路径，再按条件出现概率降序（贡献作平手时的次序）
    col.paths.sort(key=lambda p: (not p.certain, -p.prob, -p.contribution))
    floor = max(MIN_PATH_SHARE, prob * 0.02)
    kept = [p for p in col.paths if p.contribution >= floor]
    if not kept and col.paths:
        kept = col.paths[:1]
    shown = kept[:max_paths]
    coverage = float(sum(p.contribution for p in shown))
    residual = max(0.0, prob - coverage)

    notes: list[str] = []
    if residual > max(0.005, prob * 0.03):
        notes.append(f"另有 {residual:.2%} 的达成情形分散在多队同分互咬的组合里，"
                     f"没有能简单说清的条件。")
    if len(kept) > len(shown):
        notes.append(f"共 {len(kept)} 条有效路径，这里只列概率最高的 {len(shown)} 条。")
    return Analysis(name, goal, sims, world.seed, prob, rank_dist, own, necessary,
                    shown, coverage, residual, doomed, notes[:MAX_NOTES])


def sub_depth(k: int, m: int) -> int:
    """胜场桶已经是第一层，桶内还可再叠加几层条件。"""
    return min(1, MAX_DEPTH) if k == m else 0
