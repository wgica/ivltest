"""HTML 报告：把 Analysis 渲染成可保存、可分享的独立页面。

输出是单个自包含的 .html（无外部依赖），视觉沿用平台的紫蓝渐变卡片风格，
但内容与排版只服务于「到达某名次需要什么条件」这一件事。
"""

from __future__ import annotations

import html
from datetime import datetime

from .analysis import Analysis, Path
from .league import League

CSS = """
* { margin: 0; padding: 0; box-sizing: border-box; }
body {
    font-family: 'Microsoft YaHei', 'PingFang SC', sans-serif;
    background: linear-gradient(135deg, #667eea 0%, #764ba2 100%);
    min-height: 100vh; padding: 28px 20px 48px;
}
.container { max-width: 1080px; margin: 0 auto; }
h1 { text-align: center; color: #fff; font-size: 2.1em; text-shadow: 2px 2px 4px rgba(0,0,0,.3); }
.subtitle { text-align: center; color: rgba(255,255,255,.9); margin: 8px 0 26px; font-size: .95em; }
.card {
    background: #fff; border-radius: 12px; box-shadow: 0 10px 40px rgba(0,0,0,.15);
    padding: 26px 28px; margin-bottom: 22px;
}
.card h2 {
    color: #333; font-size: 1.25em; margin-bottom: 14px; padding-bottom: 9px;
    border-bottom: 2px solid #667eea;
}
.hero { display: flex; flex-wrap: wrap; align-items: baseline; gap: 14px; }
.hero .team { font-size: 1.9em; font-weight: 700; color: #333; }
.hero .goal { font-size: 1.05em; color: #666; }
.hero .prob { font-size: 2.2em; font-weight: 800; color: #667eea; margin-left: auto; }
.hero .prob.low { color: #d64545; }
.hero .prob.high { color: #2e9e5b; }
.bar { display: flex; height: 16px; border-radius: 8px; overflow: hidden; margin: 16px 0 6px; background: #eef0f5; }
.bar span { display: block; height: 100%; }
.legend { display: flex; flex-wrap: wrap; gap: 14px; font-size: .82em; color: #666; }
.legend i { display: inline-block; width: 10px; height: 10px; border-radius: 3px; margin-right: 5px; }
ol.paths { list-style: none; counter-reset: p; }
ol.paths > li {
    counter-increment: p; position: relative; padding: 14px 16px 14px 52px;
    border-radius: 10px; background: #f8f9fb; margin-bottom: 10px; border-left: 4px solid #667eea;
}
ol.paths > li.near { border-left-color: #e0a03c; background: #fdf9f2; }
ol.paths > li::before {
    content: counter(p); position: absolute; left: 14px; top: 14px;
    width: 26px; height: 26px; border-radius: 50%; background: #667eea; color: #fff;
    font-size: .85em; font-weight: 700; display: flex; align-items: center; justify-content: center;
}
ol.paths > li.near::before { background: #e0a03c; }
.path-head { display: flex; align-items: baseline; gap: 10px; flex-wrap: wrap; margin-bottom: 7px; }
.path-prob { font-weight: 800; font-size: 1.15em; color: #333; }
.tag {
    font-size: .72em; padding: 2px 8px; border-radius: 10px; background: #e8ebff; color: #4c5bd4;
}
.tag.near { background: #fbeccf; color: #9a6a12; }
.tag.own { background: #e4f3ff; color: #1f6fb2; }
.tag.net { background: #efe6ff; color: #6b3fb5; }
.tag.rival { background: #ffe9e4; color: #b4482c; }
.conds { color: #444; line-height: 1.85; font-size: .95em; }
.conds b { color: #667eea; }
small.dim { color: #8a8f9c; }
ul.plain { list-style: none; }
ul.plain li { padding: 7px 0 7px 18px; position: relative; color: #444; line-height: 1.7; }
ul.plain li::before { content: '·'; position: absolute; left: 4px; color: #667eea; font-weight: 700; }
ul.plain li.dead::before { content: '×'; color: #d64545; }
.note { color: #8a6d3b; background: #fff8e6; border-radius: 8px; padding: 10px 14px; font-size: .88em; margin-top: 12px; }
table.rank { width: 100%; border-collapse: collapse; font-size: .9em; }
table.rank th, table.rank td { padding: 7px 8px; text-align: left; border-bottom: 1px solid #eef0f5; }
table.rank th { color: #666; font-weight: 600; font-size: .85em; }
table.rank td.num { text-align: right; font-variant-numeric: tabular-nums; }
.mini { height: 8px; border-radius: 4px; background: #667eea; }
footer { text-align: center; color: rgba(255,255,255,.75); font-size: .8em; padding-top: 6px; }
"""

LAYER_NAME = {"own": "靠自己", "net": "比净胜", "rival": "看别人"}
LAYER_ORDER = {"own": 0, "net": 1, "rival": 2}
LAYER_COLOR = {"own": "#667eea", "net": "#8b5cf6", "rival": "#f2765c"}


def _esc(text: str) -> str:
    return html.escape(text, quote=False)


def _pct(x: float) -> str:
    if x >= 0.9995:
        return "100%"
    if x >= 0.01:
        return f"{x * 100:.2f}%"
    if x >= 0.0005:
        return f"{x * 100:.2f}%"
    if x <= 0.0:
        return "0%"
    return f"{x * 100:.3f}%"


def _prob_class(prob: float) -> str:
    if prob >= 0.7:
        return "high"
    if prob < 0.15:
        return "low"
    return ""


def _cond_html(text: str) -> str:
    # 高亮队名后的动作词，让「谁必须怎样」一眼可见
    for word in ("至少赢", "全赢", "赢", "击败", "至少输", "最多输", "全输", "至少", "最多"):
        if word in text:
            return _esc(text).replace(_esc(word), f"<b>{_esc(word)}</b>", 1)
    return _esc(text)


def _path_html(index: int, path: Path) -> str:
    cls = "" if path.certain else " near"
    tag_cls = "near" if not path.certain else path.layer
    tag_text = "必然达成" if path.certain else f"约 {path.rate:.0%} 达成"
    ordered = sorted(path.conditions, key=lambda c: LAYER_ORDER.get(c.layer, 9))
    conds = "，且 ".join(_cond_html(c.text) for c in ordered)
    return (
        f'<li class="{cls.strip()}">'
        f'<div class="path-head">'
        f'<span class="path-prob">{_pct(path.prob)}</span>'
        f'<span class="tag {tag_cls}">{_esc(tag_text)}</span>'
        f'<span class="tag {path.layer}">{LAYER_NAME[path.layer]}</span>'
        f'</div>'
        f'<div class="conds">{conds}</div>'
        f'</li>'
    )


def _rank_table(a: Analysis) -> str:
    rows = []
    for rank, p in a.rank_dist:
        rows.append(
            f'<tr><td>第 {rank} 名</td>'
            f'<td class="num">{_pct(p)}</td>'
            f'<td style="width:45%"><div class="mini" style="width:{max(p * 100, 0.6):.1f}%"></div></td></tr>'
        )
    if not rows:
        return ""
    return ('<table class="rank"><thead><tr><th>最终名次</th><th>概率</th><th></th></tr></thead>'
            f'<tbody>{"".join(rows)}</tbody></table>')


def _bar(a: Analysis) -> str:
    """充分路径 / 近似路径 / 残差 的堆叠条。"""
    sure = sum(p.prob for p in a.paths if p.certain)
    near = sum(p.prob for p in a.paths if not p.certain)
    rest = max(0.0, a.prob - sure - near)
    miss = max(0.0, 1.0 - a.prob)
    segs = [
        (sure, "#667eea", "必然路径"),
        (near, "#e0a03c", "近似路径"),
        (rest, "#9aa3b2", "其他达成情形"),
    ]
    bars = "".join(
        f'<span style="width:{w * 100:.2f}%;background:{c}" title="{n} {_pct(w)}"></span>'
        for w, c, n in segs if w > 0
    )
    legend = "".join(
        f'<span><i style="background:{c}"></i>{n} {_pct(w)}</span>'
        for w, c, n in segs if w > 0.0005
    )
    legend += f'<span><i style="background:#eef0f5"></i>未达成 {_pct(miss)}</span>'
    return f'<div class="bar">{bars}</div><div class="legend">{legend}</div>'


def render(league: League, analyses: list[Analysis], seed: int, sims: int) -> str:
    now = datetime.now().strftime("%Y-%m-%d %H:%M")
    cards = []
    for a in analyses:
        sure = [p for p in a.paths if p.certain]
        near = [p for p in a.paths if not p.certain]

        blocks = []
        if sure:
            blocks.append("<h2>达成条件（满足即进）</h2>"
                          '<ol class="paths">'
                          + "".join(_path_html(i + 1, p) for i, p in enumerate(sure))
                          + "</ol>")
        if near:
            blocks.append("<h2>近似路径（条件满足时多数情况能进）</h2>"
                          '<ol class="paths">'
                          + "".join(_path_html(i + 1, p) for i, p in enumerate(near))
                          + "</ol>")
        if not sure and not near:
            blocks.append('<h2>达成条件</h2><ul class="plain"><li>没有能用简单条件概括的路径，'
                          f'所有情形都依赖多队同分的细微互咬（总概率 {_pct(a.prob)}）。</li></ul>')

        nec = "".join(f"<li>{_cond_html(c.text)}</li>" for c in a.necessary)
        need = (f'<h2>至少要做到</h2><ul class="plain">{nec}</ul>') if nec else ""

        dead = "".join(f'<li class="dead">{_cond_html(t)} <small class="dim">'
                       f'（{_pct(p)} 的情形）</small></li>' for t, p in a.doomed)
        if dead:
            dead = f'<h2>这样就悬了</h2><ul class="plain">{dead}</ul>'

        rank_tbl = _rank_table(a)
        notes = "".join(f'<div class="note">{_esc(n)}</div>' for n in a.notes)

        pred = a.best_single()
        hint = ""
        if pred is not None and len(pred.conditions) == 1:
            hint = (f'<div class="note">最强的单条条件：{_cond_html(pred.conditions[0].text)} '
                    f'→ 只要做到这一步就稳进，概率 {_pct(pred.prob)}。</div>')

        cards.append(f"""
<section class="card">
  <div class="hero">
    <span class="team">{_esc(a.team)}</span>
    <span class="goal">{_esc(a.goal.describe())}</span>
    <span class="prob {_prob_class(a.prob)}">{_pct(a.prob)}</span>
  </div>
  {_bar(a)}
  {hint}
  {''.join(blocks)}
  {need}
  {dead}
  <h2>最终名次分布</h2>
  {rank_tbl}
  {notes}
</section>""")

    return f"""<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>IVL 名次情景分析</title>
<style>{CSS}</style>
</head>
<body>
<div class="container">
  <h1>IVL 名次情景分析</h1>
  <div class="subtitle">到达目标名次需要满足什么条件 · 蒙特卡洛 {sims:,} 次 · seed {seed} · 生成于 {now}</div>
  {''.join(cards)}
  <footer>条件优先级：靠自己 &gt; 比净胜局 &gt; 指望其他队伍；路径按概率从高到低排列。</footer>
</div>
</body>
</html>
"""


def write_html(path: str, league: League, analyses: list[Analysis], seed: int, sims: int) -> str:
    text = render(league, analyses, seed, sims)
    with open(path, "w", encoding="utf-8") as fh:
        fh.write(text)
    return path
