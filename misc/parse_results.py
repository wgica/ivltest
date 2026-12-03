import re
import sys

teams = ["gr", "gg", "wbg", "fpx.zq", "wolves", "mrc", "te", "act", "dou5", "asc"]

# 队伍名归一化
# 注意：第 10 队现在叫 ASC（ASC 就是 GW 改名之后的），但历史页面里仍写着 GW，
# 所以两个名字都映射到 ASC，老数据照样能解析。
TEAM_MAP = {
    "gr": "GR", "GR": "GR",
    "成都gg": "GG", "gg": "GG", "成都GG": "GG",
    "北京wbg": "WBG", "wbg": "WBG", "北京WBG": "WBG",
    "fpx.zq": "FPX.ZQ", "FPX.ZQ": "FPX.ZQ",
    "成都wolves": "Wolves", "wolves": "Wolves", "成都Wolves": "Wolves",
    "mrc": "MRC", "MRC": "MRC",
    "te": "TE", "TE": "TE",
    "act": "ACT", "ACT": "ACT",
    "dou5": "DOU5", "DOU5": "DOU5",
    "asc": "ASC", "ASC": "ASC",
    "gw": "ASC", "GW": "ASC",
}


def normalize_team(name):
    return TEAM_MAP.get(name.strip(), name.strip())


def parse_matches(html_text):
    # 匹配每个 swiper-slide 块
    slides = re.findall(
        r'swiper-slide.*?<h6>(已结束|未开始)</h6>.*?<p>(.*?)</p>.*?'
        r'img_left.*?<h6>(.*?)</h6>.*?'
        r'img_right.*?<h6>(.*?)</h6>.*?'
        r'class="num\s*([\w]*)"><h6>(.*?)</h6><h5>(.*?)</h5>',
        html_text, re.DOTALL
    )

    matches = []
    for status, date, team_l, team_r, win_class, h6, h5 in slides:
        t_l = normalize_team(team_l)
        t_r = normalize_team(team_r)

        if win_class == "left_win":
            winner = t_l
        elif win_class == "right_win":
            winner = t_r
        else:
            winner = None  # 未开始

        matches.append({
            'date': date.strip(),
            'status': status,
            'team_l': t_l,
            'team_r': t_r,
            'winner': winner,
        })
    return matches


def build_cross_table(matches):
    # 10x10 表格，记录每对队伍的胜负
    # table[A][B] = {wins: A赢的次数, losses: A输的次数, pending: 未打次数}
    table = {}
    for a in teams:
        table[a] = {}
        for b in teams:
            table[a][b] = {'wins': 0, 'losses': 0, 'pending': 0}

    for m in matches:
        t_l = m['team_l'].lower()
        t_r = m['team_r'].lower()
        if t_l not in table or t_r not in table:
            continue
        if m['status'] == '未开始':
            table[t_l][t_r]['pending'] += 1
            table[t_r][t_l]['pending'] += 1
        elif m['winner'] is not None:
            w = m['winner'].lower()
            if w == t_l:
                table[t_l][t_r]['wins'] += 1
                table[t_r][t_l]['losses'] += 1
            else:
                table[t_r][t_l]['wins'] += 1
                table[t_l][t_r]['losses'] += 1

    return table


def generate_html(table, matches):
    team_upper = [t.upper() for t in teams]
    _generate_table_html(table, matches, team_upper)
    _generate_graph_html(table, team_upper)
    _generate_cycles_html(table, team_upper)


def _generate_table_html(table, matches, team_upper):
    html = """<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>IVL 对战记录表</title>
<style>
* { margin: 0; padding: 0; box-sizing: border-box; }
body {
    font-family: 'Segoe UI', 'Microsoft YaHei', sans-serif;
    background: linear-gradient(135deg, #1a1a2e 0%, #16213e 100%);
    padding: 30px;
    min-height: 100vh;
}
.container { max-width: 1100px; margin: 0 auto; }
h1 {
    text-align: center;
    color: #f8f9fa;
    margin-bottom: 30px;
    font-size: 2em;
}
.info {
    text-align: center;
    color: #aaa;
    margin-bottom: 20px;
    font-size: 0.9em;
}
.table-wrap {
    background: #f8f9fa;
    border-radius: 16px;
    padding: 20px;
    box-shadow: 0 8px 30px rgba(0,0,0,0.3);
    overflow-x: auto;
}
table {
    border-collapse: separate;
    border-spacing: 4px;
    width: 100%;
    table-layout: fixed;
}
th, td {
    text-align: center;
    padding: 12px 4px;
    border-radius: 6px;
    font-size: 0.95em;
    font-weight: 600;
}
th {
    background: #333;
    color: white;
    font-size: 1em;
}
th:first-child {
    background: #1a1a2e;
}
td:first-child {
    background: #333;
    color: white;
    font-weight: 700;
    font-size: 1em;
}
td.diagonal {
    background: #333;
    color: #666;
}
.cell-2-0 { background: #4CAF50; color: white; }
.cell-0-2 { background: #F44336; color: white; }
.cell-1-1 { background: #FF9800; color: white; }
.cell-1-0 { background: #81C784; color: #333; }
.cell-0-1 { background: #EF9A9A; color: #333; }
.cell-pending { background: #e0e0e0; color: #999; }
.legend {
    display: flex;
    justify-content: center;
    gap: 20px;
    margin-top: 20px;
    flex-wrap: wrap;
}
.legend-item {
    display: flex;
    align-items: center;
    gap: 8px;
    color: #ccc;
    font-size: 0.9em;
}
.legend-color {
    width: 24px;
    height: 24px;
    border-radius: 4px;
}
</style>
</head>
<body>
<div class="container">
    <h1>IVL 2025 夏季赛 对战记录表</h1>
    <div class="info">行队伍 vs 列队伍 · 共 """ + str(len(matches)) + """ 场比赛</div>
    <div class="table-wrap">
        <table>
            <thead>
                <tr>
                    <th>队伍</th>
"""
    for t in team_upper:
        html += f"                    <th>{t}</th>\n"
    html += "                </tr>\n            </thead>\n            <tbody>\n"

    for i, a in enumerate(teams):
        html += f"                <tr>\n                    <td>{team_upper[i]}</td>\n"
        for j, b in enumerate(teams):
            if i == j:
                html += '                    <td class="diagonal">—</td>\n'
            else:
                rec = table[a][b]
                w = rec['wins']
                l = rec['losses']
                p = rec['pending']
                if w == 2 and l == 0:
                    html += '                    <td class="cell-2-0">2:0</td>\n'
                elif w == 0 and l == 2:
                    html += '                    <td class="cell-0-2">0:2</td>\n'
                elif w == 1 and l == 1:
                    html += '                    <td class="cell-1-1">1:1</td>\n'
                elif w == 1 and l == 0:
                    html += '                    <td class="cell-1-0">1:0</td>\n'
                elif w == 0 and l == 1:
                    html += '                    <td class="cell-0-1">0:1</td>\n'
                elif p > 0:
                    html += f'                    <td class="cell-pending">未打{p}</td>\n'
                else:
                    html += '                    <td class="cell-pending">—</td>\n'
        html += "                </tr>\n"

    html += """            </tbody>
        </table>
    </div>
    <div class="legend">
        <div class="legend-item"><div class="legend-color cell-2-0"></div>2:0 双杀</div>
        <div class="legend-item"><div class="legend-color cell-1-1"></div>1:1 平分</div>
        <div class="legend-item"><div class="legend-color cell-0-2"></div>0:2 被双杀</div>
        <div class="legend-item"><div class="legend-color cell-1-0"></div>1:0 领先</div>
        <div class="legend-item"><div class="legend-color cell-0-1"></div>0:1 落后</div>
        <div class="legend-item"><div class="legend-color cell-pending"></div>未打</div>
    </div>
</div>
</body>
</html>"""

    with open("match_results_table.html", "w", encoding="utf-8") as f:
        f.write(html)
    print(f"对战记录表已生成: match_results_table.html")
    print(f"共解析 {len(matches)} 场比赛")


def _generate_graph_html(table, team_upper):
    import math

    # 队伍颜色
    team_colors = {
        "GR": "#e74c3c", "GG": "#3498db", "WBG": "#e67e22",
        "FPX.ZQ": "#9b59b6", "WOLVES": "#2ecc71", "MRC": "#1abc9c",
        "TE": "#f39c12", "ACT": "#e91e63", "DOU5": "#00bcd4", "ASC": "#795548",
    }

    # 找出所有2:0关系
    edges = []
    for i, a in enumerate(teams):
        for j, b in enumerate(teams):
            if i == j:
                continue
            rec = table[a][b]
            if rec['wins'] == 2 and rec['losses'] == 0:
                edges.append((team_upper[i], team_upper[j]))

    # 圆形布局
    cx, cy = 400, 400
    radius = 290
    node_r = 38
    positions = {}
    for i, t in enumerate(team_upper):
        angle = -math.pi / 2 + 2 * math.pi * i / 10
        x = cx + radius * math.cos(angle)
        y = cy + radius * math.sin(angle)
        positions[t] = (x, y)

    # 生成SVG
    svg_parts = []
    svg_parts.append(f'<svg width="800" height="800" viewBox="0 0 800 800" xmlns="http://www.w3.org/2000/svg">')

    # 箭头标记定义 - 为每个队伍生成一个
    svg_parts.append('<defs>')
    for t in team_upper:
        color = team_colors.get(t, "#666")
        svg_parts.append(
            f'<marker id="arrow-{t}" markerWidth="12" markerHeight="12" refX="10" refY="4" '
            f'orient="auto" markerUnits="strokeWidth">'
            f'<path d="M0,0 L0,8 L10,4 z" fill="{color}"/></marker>'
        )
    svg_parts.append('</defs>')

    # 绘制边（箭头）
    for src, dst in edges:
        sx, sy = positions[src]
        dx, dy = positions[dst]
        # 计算方向向量并缩短
        vx = dx - sx
        vy = dy - sy
        dist = math.sqrt(vx * vx + vy * vy)
        ux, uy = vx / dist, vy / dist
        # 缩短起止点
        x1 = sx + ux * node_r
        y1 = sy + uy * node_r
        x2 = dx - ux * (node_r + 6)
        y2 = dy - uy * (node_r + 6)
        color = team_colors.get(src, "#666")
        svg_parts.append(
            f'<line x1="{x1:.1f}" y1="{y1:.1f}" x2="{x2:.1f}" y2="{y2:.1f}" '
            f'stroke="{color}" stroke-width="3" marker-end="url(#arrow-{src})" opacity="0.8"/>'
        )

    # 绘制节点
    for t in team_upper:
        x, y = positions[t]
        color = team_colors.get(t, "#666")
        svg_parts.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="{node_r}" fill="{color}" stroke="white" stroke-width="2"/>')
        svg_parts.append(
            f'<text x="{x:.1f}" y="{y + 1:.1f}" text-anchor="middle" dominant-baseline="middle" '
            f'fill="white" font-size="14" font-weight="700" font-family="sans-serif">{t}</text>'
        )

    svg_parts.append('</svg>')
    svg_content = '\n'.join(svg_parts)

    html = f"""<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>IVL 双杀关系图</title>
<style>
* {{ margin: 0; padding: 0; box-sizing: border-box; }}
body {{
    font-family: 'Segoe UI', 'Microsoft YaHei', sans-serif;
    background: linear-gradient(135deg, #1a1a2e 0%, #16213e 100%);
    padding: 30px;
    min-height: 100vh;
}}
.container {{ max-width: 900px; margin: 0 auto; }}
h1 {{
    text-align: center;
    color: #f8f9fa;
    margin-bottom: 10px;
    font-size: 2em;
}}
.info {{
    text-align: center;
    color: #aaa;
    margin-bottom: 20px;
    font-size: 0.9em;
}}
.graph-wrap {{
    background: #f8f9fa;
    border-radius: 16px;
    padding: 20px;
    box-shadow: 0 8px 30px rgba(0,0,0,0.3);
    display: flex;
    justify-content: center;
}}
.graph-wrap svg {{ max-width: 100%; height: auto; }}
.legend {{
    display: flex;
    justify-content: center;
    gap: 15px;
    margin-top: 15px;
    flex-wrap: wrap;
}}
.legend-item {{
    display: flex;
    align-items: center;
    gap: 6px;
    color: #ccc;
    font-size: 0.85em;
}}
.legend-line {{
    width: 30px;
    height: 3px;
    border-radius: 2px;
}}
</style>
</head>
<body>
<div class="container">
    <h1>IVL 双杀关系有向图</h1>
    <div class="info">A → B 表示 A 对 B 双杀（2:0）· 共 {len(edges)} 组双杀关系</div>
    <div class="graph-wrap">
{svg_content}
    </div>
    <div class="legend">
"""
    for t in team_upper:
        color = team_colors.get(t, "#666")
        html += f'        <div class="legend-item"><div class="legend-line" style="background:{color};"></div>{t}</div>\n'
    html += """    </div>
</div>
</body>
</html>"""

    with open("dominance_graph.html", "w", encoding="utf-8") as f:
        f.write(html)
    print(f"双杀关系图已生成: dominance_graph.html")
    print(f"共 {len(edges)} 组双杀关系")


def _find_all_cycles(edges, nodes):
    """在有向图中找出所有简单环"""
    node_idx = {n: i for i, n in enumerate(nodes)}
    adj = {n: [] for n in nodes}
    for src, dst in edges:
        adj[src].append(dst)

    cycles = []

    def dfs(start, current, path, visited):
        for nxt in adj[current]:
            if nxt == start and len(path) >= 2:
                cycles.append(list(path))
            elif nxt not in visited and node_idx[nxt] > node_idx[start]:
                visited.add(nxt)
                path.append(nxt)
                dfs(start, nxt, path, visited)
                path.pop()
                visited.remove(nxt)

    for node in nodes:
        dfs(node, node, [node], {node})

    # 按环长度排序
    cycles.sort(key=lambda c: len(c))
    return cycles


def _generate_cycles_html(table, team_upper):
    import math

    team_colors = {
        "GR": "#e74c3c", "GG": "#3498db", "WBG": "#e67e22",
        "FPX.ZQ": "#9b59b6", "WOLVES": "#2ecc71", "MRC": "#1abc9c",
        "TE": "#f39c12", "ACT": "#e91e63", "DOU5": "#00bcd4", "ASC": "#795548",
    }

    # 找出所有2:0关系
    edges = []
    for i, a in enumerate(teams):
        for j, b in enumerate(teams):
            if i == j:
                continue
            rec = table[a][b]
            if rec['wins'] == 2 and rec['losses'] == 0:
                edges.append((team_upper[i], team_upper[j]))

    # 找出所有环
    cycles = _find_all_cycles(edges, team_upper)

    # 生成每个环的SVG
    def draw_cycle_svg(cycle):
        n = len(cycle)
        svg_size = 300
        cx, cy = svg_size / 2, svg_size / 2
        radius = 95
        node_r = 30

        positions = []
        for i in range(n):
            angle = -math.pi / 2 + 2 * math.pi * i / n
            x = cx + radius * math.cos(angle)
            y = cy + radius * math.sin(angle)
            positions.append((x, y))

        parts = [f'<svg width="{svg_size}" height="{svg_size}" viewBox="0 0 {svg_size} {svg_size}" xmlns="http://www.w3.org/2000/svg">']
        parts.append(f'<defs><marker id="cyclearrow" markerWidth="10" markerHeight="10" refX="8" refY="3" orient="auto" markerUnits="strokeWidth"><path d="M0,0 L0,6 L9,3 z" fill="#e74c3c"/></marker></defs>')

        # 绘制边
        for i in range(n):
            sx, sy = positions[i]
            dx, dy = positions[(i + 1) % n]
            vx, vy = dx - sx, dy - sy
            dist = math.sqrt(vx * vx + vy * vy)
            ux, uy = vx / dist, vy / dist
            x1 = sx + ux * node_r
            y1 = sy + uy * node_r
            x2 = dx - ux * (node_r + 5)
            y2 = dy - uy * (node_r + 5)
            color = team_colors.get(cycle[i], "#666")
            parts.append(
                f'<line x1="{x1:.1f}" y1="{y1:.1f}" x2="{x2:.1f}" y2="{y2:.1f}" '
                f'stroke="{color}" stroke-width="2.5" marker-end="url(#cyclearrow)" opacity="0.85"/>'
            )

        # 绘制节点
        for i in range(n):
            x, y = positions[i]
            color = team_colors.get(cycle[i], "#666")
            parts.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="{node_r}" fill="{color}" stroke="white" stroke-width="2"/>')
            parts.append(
                f'<text x="{x:.1f}" y="{y + 1:.1f}" text-anchor="middle" dominant-baseline="middle" '
                f'fill="white" font-size="12" font-weight="700" font-family="sans-serif">{cycle[i]}</text>'
            )

        parts.append('</svg>')
        return '\n'.join(parts)

    # 构建HTML
    cycle_cards = ""
    if cycles:
        for idx, cycle in enumerate(cycles):
            arrow_str = " → ".join(cycle) + " → " + cycle[0]
            svg = draw_cycle_svg(cycle)
            cycle_cards += f"""
        <div class="cycle-card">
            <div class="cycle-header">环 #{idx + 1} <span class="cycle-length">{len(cycle)}队</span></div>
            <div class="cycle-chain">{arrow_str}</div>
            <div class="cycle-svg">{svg}</div>
        </div>"""
    else:
        cycle_cards = '<div style="text-align:center; color:#999; padding:40px;">未发现双杀循环</div>'

    html = f"""<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>IVL 双杀循环图</title>
<style>
* {{ margin: 0; padding: 0; box-sizing: border-box; }}
body {{
    font-family: 'Segoe UI', 'Microsoft YaHei', sans-serif;
    background: linear-gradient(135deg, #1a1a2e 0%, #16213e 100%);
    padding: 30px;
    min-height: 100vh;
}}
.container {{ max-width: 1000px; margin: 0 auto; }}
h1 {{
    text-align: center;
    color: #f8f9fa;
    margin-bottom: 10px;
    font-size: 2em;
}}
.info {{
    text-align: center;
    color: #aaa;
    margin-bottom: 30px;
    font-size: 0.95em;
}}
.cycles-grid {{
    display: grid;
    grid-template-columns: repeat(auto-fill, minmax(320px, 1fr));
    gap: 20px;
}}
.cycle-card {{
    background: #f8f9fa;
    border-radius: 16px;
    padding: 20px;
    box-shadow: 0 4px 20px rgba(0,0,0,0.2);
    text-align: center;
}}
.cycle-header {{
    font-size: 1.2em;
    font-weight: 700;
    color: #333;
    margin-bottom: 10px;
    display: flex;
    justify-content: center;
    align-items: center;
    gap: 10px;
}}
.cycle-length {{
    background: #e74c3c;
    color: white;
    font-size: 0.7em;
    padding: 3px 10px;
    border-radius: 12px;
}}
.cycle-chain {{
    font-size: 0.9em;
    color: #666;
    margin-bottom: 15px;
    word-break: break-all;
    line-height: 1.6;
}}
.cycle-svg {{
    display: flex;
    justify-content: center;
}}
.cycle-svg svg {{ max-width: 100%; height: auto; }}
</style>
</head>
<body>
<div class="container">
    <h1>IVL 双杀循环检测</h1>
    <div class="info">A → B 表示 A 对 B 双杀 · 共发现 {len(cycles)} 个循环</div>
    <div class="cycles-grid">
{cycle_cards}
    </div>
</div>
</body>
</html>"""

    with open("cycles_graph.html", "w", encoding="utf-8") as f:
        f.write(html)
    print(f"双杀循环图已生成: cycles_graph.html")
    print(f"共 {len(cycles)} 个循环")
    for i, c in enumerate(cycles):
        print(f"  环#{i+1} ({len(c)}队): {' → '.join(c)} → {c[0]}")


def main():
    filepath = "results/match_results.txt"
    if len(sys.argv) > 1:
        filepath = sys.argv[1]

    with open(filepath, 'r', encoding='utf-8') as f:
        html_text = f.read()

    matches = parse_matches(html_text)
    table = build_cross_table(matches)
    generate_html(table, matches)


if __name__ == "__main__":
    main()
