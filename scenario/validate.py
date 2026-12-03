"""一致性校验：模型与平台逐字对齐、蒙特卡洛收敛、路径结论样本外复现。"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]     # <repo>/
sys.path.insert(0, str(ROOT / "scenario"))
sys.path.insert(0, str(ROOT / "python"))

try:
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
except Exception:
    pass

import numpy as np
import ivlscenario.model as M
from ivlscenario.league import load_league
from ivlscenario.analysis import simulate, analyze, SURE_RATE
from ivlscenario.targets import PRESETS

out = []
lg = load_league()

# ---- 1. 逐场比赛分布 vs 平台参考实现 ----
# 平台 sim_bo3 返回 res[win?1:0][nw+2][-dc+3]，这里展开成同样口径逐项对照。
import contextlib, io
REF = ROOT / "python" / "ivl_merged.py"
src = REF.read_text(encoding="utf-8")
# 截到 argparse 读参数之前：此时 get_prob / sim_round / sim_bo3 都已定义，
# 模块级的 print 与交互式 input 都被跳过/静音。
src = src.replace("now_score = input_now_score()", "now_score = load_saved_scores()")
cut = src.index("SIMULATION_COUNT = args.sim")
ns = {"__name__": "ivl_merged_head", "__file__": str(REF)}
with contextlib.redirect_stdout(io.StringIO()):
    exec(compile(src[:cut], "ivl_merged_head", "exec"), ns)

maxdiff = 0.0
checked = 0
worst_case = ""
for home, away in lg.remaining:
    a, b = lg.stats[home], lg.stats[away]
    mine = M.build_match_model(a, b)
    ref = ns["sim_bo3"](np.array(a, float), np.array(b, float))
    got = {}
    for i in range(len(mine.prob)):
        w, nw_, dc_, pr = mine.winner[i], mine.nw[i], mine.dc[i], mine.prob[i]
        k = (w, nw_, dc_)   # winner 已经是「前者（主队）是否获胜」
        got[k] = got.get(k, 0.0) + pr
    for win in (0, 1):
        for nw_ in (1, 2):
            for dc_ in range(0, 4):
                val = ref[win][nw_ + 2][-dc_ + 3]
                d = abs(got.get((win, nw_, dc_), 0.0) - val)
                if d > maxdiff:
                    maxdiff = d
                    worst_case = (f"{home}-{away} win={win} nw={nw_} dc={dc_} "
                                  f"ref={val:.6f} mine={got.get((win, nw_, dc_), 0.0):.6f}")
    checked += 1
out.append(f"[1] 逐场分布 vs 平台参考：{checked} 场，最大逐项偏差 {maxdiff:.3e}"
           + (f" —— {worst_case}" if maxdiff > 1e-9 else "（逐项一致）"))

# ---- 2. 蒙特卡洛收敛 ----
w_small = simulate(lg, sims=60_000, seed=7)
w_big = simulate(lg, sims=400_000, seed=7)
worst = 0.0
worst_team = ""
for t in lg.teams:
    ti = lg.index(t)
    for goal in (PRESETS["winners"], PRESETS["playoffs"]):
        p_small = float(goal.mask(w_small.ranks[:, ti]).mean())
        p_big = float(goal.mask(w_big.ranks[:, ti]).mean())
        d = abs(p_small - p_big)
        if d > worst:
            worst, worst_team = d, f"{t}/{goal.label}"
out.append(f"[2] 6万 vs 40万 次抽样：最大偏差 {worst:.3%}（{worst_team}），"
           f"60k 的标准误约 {1/np.sqrt(60000):.2%}")

# ---- 3. 路径样本外复现：用另一颗种子验证「必然路径」的达成率 ----
w_val = simulate(lg, sims=200_000, seed=999)
rows = []
for t in ["Gr", "ACT", "WBG", "Wolves", "GG", "MRC"]:
    a = analyze(w_big, t, PRESETS["winners"])
    ti = lg.index(t)
    m = len(lg.matches_of(t))
    for p in a.paths:
        if not p.certain:
            continue
        own = [c for c in p.conditions if c.layer == "own"]
        if len(own) != 1:
            continue
        txt = own[0].text
        if "至少赢" in txt:
            k = int(txt.split("至少赢")[1].split("场")[0])
            mask = w_val.own_flags(t).sum(axis=1) >= k
        elif "全赢" in txt:
            mask = w_val.own_flags(t).sum(axis=1) == m
        else:
            continue
        if mask.sum() < 100:
            continue
        rate = float(PRESETS["winners"].mask(w_val.ranks[:, ti])[mask].mean())
        rows.append((t, txt, rate))
for t, txt, rate in rows:
    flag = "OK" if rate >= 0.995 else ("⚠" if rate >= 0.98 else "✗")
    out.append(f"[3] {flag} {t}: {txt} → 样本外达成率 {rate:.4%}")
bad = [r for r in rows if r[2] < 0.995]
out.append(f"[3] 共验证 {len(rows)} 条靠自己单条件路径，样本外达成率 < 99.5% 的有 {len(bad)} 条")

# ---- 4. 口径自检：名次概率随名次单调不减 ----
viol = []
for t in lg.teams:
    ti = lg.index(t)
    prev = 0.0
    for r in range(1, lg.size + 1):
        cur = float((w_big.ranks[:, ti] <= r).mean())
        if cur < prev - 1e-9:
            viol.append((t, r, prev, cur))
        prev = cur
out.append(f"[4] 名次单调性检查：{'全部通过' if not viol else viol}")

print("\n".join(out))
