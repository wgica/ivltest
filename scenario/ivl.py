"""命令行入口：算出「某队到某名次要满足什么条件」，并给出达成概率。

用法示例
    python scenario/ivl.py                        # 全部队伍 → 胜者组
    python scenario/ivl.py WBG GG --goal playoffs # 指定队伍 → 附加赛区
    python scenario/ivl.py --goal place3 Cur     # 精确名次
    python scenario/ivl.py --all --html out.html # 全部队伍 + 导出网页

目标写法（--goal）
    winners / playoffs / playoff_a / playoff_b / final
    top6 / rank6 / place3 / 6

本脚本只读 data/，不依赖主预测平台的任何代码。
"""

from __future__ import annotations

import argparse
import json
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from ivlscenario.analysis import DEFAULT_SIMS, Analysis, analyze, simulate
from ivlscenario.league import load_league
from ivlscenario.report import write_html
from ivlscenario.targets import PRESETS, Goal, parse_goal

LAYER_NAME = {"own": "靠自己", "net": "比净胜", "rival": "看别人"}


def pct(x: float) -> str:
    if x >= 0.99995 or x <= 0.0:
        return "100%" if x >= 0.99995 else "0%"
    if x >= 0.0005:
        return f"{x * 100:.2f}%"
    return f"{x * 100:.3f}%"


def _rule(char: str = "─", width: int = 74) -> str:
    return char * width


def format_analysis(a: Analysis, show_notes: bool = True) -> list[str]:
    """把一个 Analysis 渲染成纯文本行。"""
    out: list[str] = []
    out.append("")
    out.append(_rule("═"))
    out.append(f"{a.team} · {a.goal.describe()} · 达成概率 {pct(a.prob)}")
    out.append(_rule("═"))

    sure = [p for p in a.paths if p.certain]
    near = [p for p in a.paths if not p.certain]

    if sure:
        out.append("")
        out.append(f"【达成条件】满足即进（共 {len(sure)} 条，按概率从高到低）")
        for i, p in enumerate(sure, 1):
            out.append(f"  {i}. {pct(p.prob):>8}  {p.text()}")

    if near:
        out.append("")
        out.append(f"【近似路径】条件满足时多数情况能进（共 {len(near)} 条）")
        for i, p in enumerate(near, 1):
            out.append(f"  {i}. {pct(p.prob):>8}  {p.text()}"
                       f"   （条件成立时 {p.rate * 100:.0f}% 达成）")

    if not sure and not near:
        out.append("")
        out.append("【达成条件】没有能用简单条件概括的路径，所有情形都依赖多队互咬的细微差别。")

    if a.necessary:
        out.append("")
        out.append("【至少要做到】达成样本里几乎总成立的底线")
        for c in a.necessary:
            out.append(f"  · {c.text}   [{LAYER_NAME.get(c.layer, c.layer)}]")

    if a.doomed:
        out.append("")
        out.append("【这样就悬了】")
        for text, prob in a.doomed:
            out.append(f"  × {text}   （{pct(prob)} 的情形）")

    out.append("")
    out.append(f"【名次分布】  路径覆盖 {pct(a.coverage)}，残差 {pct(a.residual)}")
    for rank, p in a.rank_dist:
        bar = "█" * max(0, int(round(p * 40)))
        out.append(f"  第 {rank:>2} 名  {pct(p):>8}  {bar}")

    if show_notes and a.notes:
        out.append("")
        for n in a.notes:
            out.append(f"  注：{n}")
    return out


def _goal_of(text: str) -> Goal:
    try:
        return parse_goal(text)
    except ValueError as exc:
        raise SystemExit(f"{exc}")


def _pick_teams(league, names: list[str]) -> list[str]:
    if not names:
        return list(league.teams)
    out: list[str] = []
    for n in names:
        try:
            out.append(league.resolve(n))
        except KeyError as exc:
            raise SystemExit(str(exc.args[0]))
    # 去重但保持顺序
    seen: set[str] = set()
    uniq = [t for t in out if not (t in seen or seen.add(t))]
    return uniq


def main(argv: list[str] | None = None) -> int:
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass

    ap = argparse.ArgumentParser(
        prog="ivl.py",
        description="IVL 名次情景分析：某队到达某个名次需要满足什么条件、概率多少。")
    ap.add_argument("teams", nargs="*", help="队名（大小写不敏感），留空 = 全部队伍")
    ap.add_argument("--goal", "-g", default="winners",
                    help="目标名次：winners/playoffs/playoff_a/playoff_b/final/top6/place3/6")
    ap.add_argument("--sims", "-n", type=int, default=DEFAULT_SIMS, help="模拟次数")
    ap.add_argument("--seed", "-s", type=int, default=20260101, help="随机种子")
    ap.add_argument("--html", metavar="PATH", help="额外导出一份 HTML 报告")
    ap.add_argument("--json", metavar="PATH", help="额外导出一份 JSON")
    ap.add_argument("--list", action="store_true", help="只列出队伍与赛程概况")
    ap.add_argument("--quiet", action="store_true", help="不打印正文（配合 --html）")
    args = ap.parse_args(argv)

    league = load_league()
    goal = _goal_of(args.goal)

    if args.list:
        print(f"共 {league.size} 队，剩余 {len(league.remaining)} 场未打")
        for name, rec, pos in league.standings():
            print(f"  {pos:>2}. {name:<8} {rec.wins}胜{rec.losses}负 "
                  f"净胜局{rec.net_rounds:+d} 平局{rec.draws} 剩{league.match_count_of(name)}场")
        print("\n可选目标：" + " / ".join(PRESETS))
        return 0

    teams = _pick_teams(league, args.teams)

    t0 = time.time()
    world = simulate(league, sims=args.sims, seed=args.seed)
    t_sim = time.time() - t0

    analyses = [analyze(world, team, goal) for team in teams]

    lines: list[str] = []
    lines.append(f"IVL 名次情景分析 · {goal.describe()}")
    lines.append(f"蒙特卡洛 {args.sims:,} 次 · seed {args.seed} · 模拟耗时 {t_sim:.2f}s")

    # 多队时先给一张总览表（按概率降序），细节在下面
    if len(analyses) > 1:
        lines.append("")
        lines.append("【总览】按达成概率降序")
        for rank, a in enumerate(sorted(analyses, key=lambda x: -x.prob), 1):
            sure = sum(1 for p in a.paths if p.certain)
            near = len(a.paths) - sure
            lines.append(f"  {rank:>2}. {a.team:<8} {pct(a.prob):>8}   "
                         f"必然路径 {sure} 条 / 近似 {near} 条")

    for a in analyses:
        lines.extend(format_analysis(a))
    lines.append("")
    lines.append("条件优先级：靠自己 > 比净胜局 > 指望其他队伍；同一队伍的多条路径各自独立计概率。")
    text = "\n".join(lines)

    if not args.quiet:
        print(text)
        print(f"\n（总耗时 {time.time() - t0:.2f}s）")

    if args.html:
        path = write_html(args.html, league, analyses, args.seed, args.sims)
        print(f"HTML 报告已写入：{path}")

    if args.json:
        payload = {
            "goal": {"rank": goal.rank, "exact": goal.exact, "label": goal.describe()},
            "sims": args.sims,
            "seed": args.seed,
            "teams": [
                {
                    "team": a.team,
                    "prob": a.prob,
                    "coverage": a.coverage,
                    "residual": a.residual,
                    "necessary": [{"text": c.text, "layer": c.layer} for c in a.necessary],
                    "paths": [
                        {
                            "text": p.text(),
                            "prob": p.prob,
                            "rate": p.rate,
                            "certain": p.certain,
                            "layer": p.layer,
                            "conditions": [{"text": c.text, "layer": c.layer}
                                           for c in p.conditions],
                        }
                        for p in a.paths
                    ],
                    "doomed": [{"text": t, "prob": p} for t, p in a.doomed],
                    "rank_dist": [{"rank": r, "prob": p} for r, p in a.rank_dist],
                }
                for a in analyses
            ],
        }
        Path(args.json).write_text(
            json.dumps(payload, ensure_ascii=False, indent=2), encoding="utf-8")
        print(f"JSON 已写入：{args.json}")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
