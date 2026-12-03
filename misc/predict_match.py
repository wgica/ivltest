import math
import argparse
import sys

FACTORIALS = [1, 1, 2, 6, 24, 120]

teams = ("act", "dou5", "fpx.zq", "gg", "gr", "mrc", "te", "wbg", "wolves", "asc")


def load_stats_from_file(filepath="stats.txt"):
    stats = {}
    with open(filepath, 'r', encoding='utf-8') as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            parts = line.split()
            if len(parts) < 8:
                continue
            team_name = parts[0].lower()
            nums = [float(p) for p in parts[1:]]
            stats[team_name] = [nums[0], nums[1], nums[2], nums[4], nums[5], nums[6]]
    return stats


def get_prob(mA, mB):
    scores = [(0, 5), (1, 3), (2, 2), (3, 1), (5, 0)]

    def p_pois(m, k):
        if m == 0:
            return 1.0 if k == 0 else 0.0
        return m ** k * math.exp(-m) / FACTORIALS[k]

    raw = [0.0] * 5
    s_raw = 0.0
    for i, (pA, pB) in enumerate(scores):
        p = p_pois(mA, pA) * p_pois(mB, pB)
        raw[i] = p
        s_raw += p

    if s_raw > 0:
        for i in range(5):
            raw[i] /= s_raw
    else:
        for i in range(5):
            raw[i] = 0.2
    return raw


def sim_round(p1, p2):
    res = []
    res.append(p1[0] * p2[0])
    res.append(p1[0] * p2[1] + p1[1] * p2[0])
    res.append(p1[0] * p2[2] + p1[2] * p2[0])
    res.append(p1[1] * p2[1])
    res.append(p1[0] * p2[3] + p1[3] * p2[0])
    res.append(p1[1] * p2[2] + p1[2] * p2[1])
    res.append(p1[1] * p2[3] + p1[2] * p2[2] + p1[3] * p2[1])
    res.append(p1[0] * p2[4] + p1[4] * p2[0])
    res.append(p1[2] * p2[3] + p1[3] * p2[2])
    res.append(p1[1] * p2[4] + p1[4] * p2[1])
    res.append(p1[3] * p2[3])
    res.append(p1[2] * p2[4] + p1[4] * p2[2])
    res.append(p1[3] * p2[4] + p1[4] * p2[3])
    res.append(p1[4] * p2[4])
    return res


def sim_bo3(statA, statB):
    res = [[[0.0 for _ in range(7)] for _ in range(5)] for _ in range(2)]
    diffs = [-10, -7, -5, -4, -3, -2, 0, 0, 2, 3, 4, 5, 7, 10]

    def get_round_pg(r):
        sA, hA = statA[r - 1], statA[r + 2]
        sB, hB = statB[r - 1], statB[r + 2]
        return sim_round(get_prob(sA, hB), get_prob(hA, sB))

    pg1 = get_round_pg(1)
    pg2 = get_round_pg(2)

    st2 = []
    for i, p1 in enumerate(pg1):
        if p1 == 0:
            continue
        for j, p2 in enumerate(pg2):
            if p2 == 0:
                continue
            d1 = diffs[i]
            nw1 = 1 if d1 > 0 else (-1 if d1 < 0 else 0)
            dc1 = 1 if d1 == 0 else 0
            d2 = diffs[j]
            nw2 = nw1 + (1 if d2 > 0 else (-1 if d2 < 0 else 0))
            dc2 = dc1 + (1 if d2 == 0 else 0)
            p_curr = p1 * p2
            if nw2 == 2:
                res[1][4][3] += p_curr
            elif nw2 == -2:
                res[0][0][3] += p_curr
            else:
                st2.append((d1 + d2, nw2, dc2, p_curr))

    pg3 = get_round_pg(3)
    for sd, nw, dc, p_st2 in st2:
        for k, p3 in enumerate(pg3):
            if p3 == 0:
                continue
            d3 = diffs[k]
            final_sd = sd + d3
            final_nw = nw + (1 if d3 > 0 else (-1 if d3 < 0 else 0))
            final_dc = dc + (1 if d3 == 0 else 0)
            final_p = p_st2 * p3
            if final_nw > 0:
                res[1][final_nw + 2][-final_dc + 3] += final_p
            elif final_nw < 0:
                res[0][final_nw + 2][final_dc + 3] += final_p
            else:
                if final_sd > 0:
                    res[1][2][-final_dc + 3] += final_p
                elif final_sd < 0:
                    res[0][2][final_dc + 3] += final_p
                else:
                    res[1][2][-final_dc + 3] += final_p / 2
                    res[0][2][final_dc + 3] += final_p / 2
    return res


HALF_SCORES = [(0, 5), (1, 3), (2, 2), (3, 1), (5, 0)]
HALF_SCORES_REV = [(5, 0), (3, 1), (2, 2), (1, 3), (0, 5)]  # 求生在左，监管在右
ROUND_SCORES = [(0, 10), (1, 8), (2, 7), (2, 6), (3, 6), (3, 5),
                (4, 4), (5, 5), (5, 3), (6, 3), (6, 2), (7, 2), (8, 1), (10, 0)]


def generate_match_html(team_a, team_b, stats):
    statA = stats[team_a]
    statB = stats[team_b]

    # 计算每局预测
    rounds_data = []
    for r in range(1, 4):
        sA, hA = statA[r - 1], statA[r + 2]
        sB, hB = statB[r - 1], statB[r + 2]

        half1_probs = get_prob(sA, hB)
        half2_probs = get_prob(hA, sB)
        round_probs = sim_round(half1_probs, half2_probs)

        rounds_data.append({
            'round': r,
            'sA': sA, 'hA': hA, 'sB': sB, 'hB': hB,
            'half1': half1_probs,
            'half2': half2_probs,
            'combined': round_probs
        })

    # 计算BO3总预测
    bo3_res = sim_bo3(statA, statB)
    win_a = sum(bo3_res[1][i][j] for i in range(5) for j in range(7))
    win_b = sum(bo3_res[0][i][j] for i in range(5) for j in range(7))

    # 提取所有非零BO3结果
    bo3_outcomes = []
    for winner in range(2):
        for nw in range(5):
            for dc in range(7):
                p = bo3_res[winner][nw][dc]
                if p > 0:
                    bo3_outcomes.append((winner, nw - 2, dc - 3, p))
    bo3_outcomes.sort(key=lambda x: -x[3])

    team_a_upper = team_a.upper()
    team_b_upper = team_b.upper()

    # 生成颜色
    color_a = "#4CAF50"
    color_b = "#2196F3"

    html = f"""<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>{team_a_upper} vs {team_b_upper} 对战预测</title>
<style>
* {{ margin: 0; padding: 0; box-sizing: border-box; }}
body {{
    font-family: 'Segoe UI', 'Microsoft YaHei', sans-serif;
    background: linear-gradient(135deg, #1a1a2e 0%, #16213e 100%);
    color: #333;
    padding: 20px;
    min-height: 100vh;
}}
.container {{ max-width: 1200px; margin: 0 auto; }}
.header {{
    text-align: center;
    padding: 30px 20px;
    background: #f8f9fa;
    border-radius: 16px;
    margin-bottom: 20px;
    box-shadow: 0 4px 20px rgba(0,0,0,0.3);
}}
.vs-display {{
    display: flex;
    align-items: center;
    justify-content: center;
    gap: 30px;
    margin-bottom: 20px;
}}
.team-name {{
    font-size: 2.5em;
    font-weight: 800;
    padding: 15px 40px;
    border-radius: 12px;
    color: white;
}}
.team-a {{ background: {color_a}; }}
.team-b {{ background: {color_b}; }}
.vs-text {{ font-size: 2em; font-weight: 700; color: #666; }}
.win-bar-container {{
    height: 50px;
    border-radius: 25px;
    overflow: hidden;
    display: flex;
    box-shadow: inset 0 2px 5px rgba(0,0,0,0.2);
}}
.win-bar-a {{
    background: {color_a};
    display: flex;
    align-items: center;
    justify-content: center;
    color: white;
    font-weight: 700;
    font-size: 1.2em;
    transition: width 0.5s;
}}
.win-bar-b {{
    background: {color_b};
    display: flex;
    align-items: center;
    justify-content: center;
    color: white;
    font-weight: 700;
    font-size: 1.2em;
    transition: width 0.5s;
}}
.section-title {{
    font-size: 1.5em;
    font-weight: 700;
    color: #f8f9fa;
    margin: 30px 0 15px 0;
    padding-left: 15px;
    border-left: 4px solid #666;
}}
.round-card {{
    background: #f8f9fa;
    border-radius: 16px;
    padding: 25px;
    margin-bottom: 20px;
    box-shadow: 0 4px 15px rgba(0,0,0,0.2);
}}
.round-title {{
    font-size: 1.4em;
    font-weight: 700;
    margin-bottom: 20px;
    color: #333;
    padding-bottom: 10px;
    border-bottom: 2px solid #e0e0e0;
}}
.half-grid {{
    display: grid;
    grid-template-columns: 1fr 1fr;
    gap: 20px;
    margin-bottom: 20px;
}}
.half-card {{
    background: white;
    border-radius: 12px;
    padding: 20px;
    border: 1px solid #e0e0e0;
}}
.half-title {{
    font-size: 1.1em;
    font-weight: 600;
    margin-bottom: 15px;
    text-align: center;
}}
.half-title .survivor {{ color: #4CAF50; }}
.half-title .hunter {{ color: #F44336; }}
.score-row {{
    display: flex;
    align-items: center;
    gap: 12px;
    margin-bottom: 10px;
}}
.score-label {{
    width: 70px;
    font-weight: 700;
    font-size: 1.1em;
    text-align: center;
    padding: 6px 10px;
    border-radius: 6px;
    background: #f0f0f0;
}}
.score-bar-bg {{
    flex: 1;
    height: 32px;
    background: #f0f0f0;
    border-radius: 6px;
    overflow: hidden;
    position: relative;
}}
.score-bar {{
    height: 100%;
    border-radius: 6px;
    transition: width 0.5s;
}}
.bar-a {{ background: {color_a}; }}
.bar-b {{ background: {color_b}; }}
.bar-neutral {{ background: #9E9E9E; }}
.score-prob {{
    font-size: 0.9em;
    font-weight: 700;
    color: #555;
    width: 55px;
    text-align: right;
}}
.combined-section {{
    background: white;
    border-radius: 12px;
    padding: 20px;
    border: 1px solid #e0e0e0;
}}
.combined-title {{
    font-size: 1.1em;
    font-weight: 600;
    margin-bottom: 15px;
    text-align: center;
}}
.combined-grid {{
    display: grid;
    grid-template-columns: repeat(auto-fill, minmax(150px, 1fr));
    gap: 10px;
}}
.combined-item {{
    background: #f8f9fa;
    border-radius: 8px;
    padding: 10px;
    text-align: center;
    border: 1px solid #e0e0e0;
}}
.combined-score {{
    font-size: 1.3em;
    font-weight: 700;
    margin-bottom: 5px;
}}
.combined-bar-bg {{
    height: 8px;
    background: #f0f0f0;
    border-radius: 4px;
    overflow: hidden;
    margin: 5px 0;
}}
.combined-bar {{
    height: 100%;
    border-radius: 4px;
}}
.combined-prob {{
    font-size: 0.9em;
    font-weight: 600;
    color: #666;
}}
.bo3-table {{
    background: #f8f9fa;
    border-radius: 16px;
    padding: 25px;
    box-shadow: 0 4px 15px rgba(0,0,0,0.2);
}}
.bo3-table table {{
    width: 100%;
    border-collapse: collapse;
}}
.bo3-table th {{
    background: #333;
    color: white;
    padding: 12px;
    font-size: 1em;
    font-weight: 600;
}}
.bo3-table th:first-child {{ border-radius: 6px 0 0 0; }}
.bo3-table th:last-child {{ border-radius: 0 6px 0 0; }}
.bo3-table td {{
    padding: 10px 12px;
    text-align: center;
    border-bottom: 1px solid #e0e0e0;
}}
.bo3-table tr:hover {{ background: #f0f0f0; }}
.winner-a {{ color: {color_a}; font-weight: 700; }}
.winner-b {{ color: {color_b}; font-weight: 700; }}
.stat-info {{
    display: flex;
    justify-content: center;
    gap: 30px;
    margin-top: 10px;
    font-size: 0.9em;
    color: #888;
}}
.stat-item {{
    display: flex;
    gap: 5px;
}}
.stat-label {{ color: #aaa; }}
.stat-value {{ font-weight: 600; color: #555; }}
</style>
</head>
<body>
<div class="container">
    <div class="header">
        <div class="vs-display">
            <div class="team-name team-a">{team_a_upper}</div>
            <div class="vs-text">VS</div>
            <div class="team-name team-b">{team_b_upper}</div>
        </div>
        <div class="win-bar-container">
            <div class="win-bar-a" style="width: {win_a*100:.1f}%;">{win_a*100:.1f}%</div>
            <div class="win-bar-b" style="width: {win_b*100:.1f}%;">{win_b*100:.1f}%</div>
        </div>
        <div class="stat-info">
            <div class="stat-item"><span class="stat-label">胜率:</span> <span class="stat-value">{win_a*100:.1f}% : {win_b*100:.1f}%</span></div>
        </div>
    </div>
"""

    # 各局预测
    for rd in rounds_data:
        r = rd['round']
        html += f"""
    <div class="round-card">
        <div class="round-title">第 {r} 局</div>
        <div class="half-grid">
            <div class="half-card">
                <div class="half-title">
                    <span class="survivor">{team_a_upper}</span> 求生 vs <span class="hunter">{team_b_upper}</span> 监管
                </div>
                <div style="text-align:center; font-size:0.85em; color:#888; margin-bottom:10px;">
                    求生期望 {rd['sA']:.2f} vs 监管期望 {rd['hB']:.2f}
                </div>
"""
        for i, (sa, sb) in enumerate(HALF_SCORES):
            p = rd['half1'][i]
            bar_color = color_a if sa > sb else (color_b if sa < sb else "#9E9E9E")
            html += f"""
                <div class="score-row">
                    <div class="score-label">{sa}:{sb}</div>
                    <div class="score-bar-bg">
                        <div class="score-bar" style="width: {p*100:.1f}%; background: {bar_color};"></div>
                    </div>
                    <div class="score-prob">{p*100:.1f}%</div>
                </div>"""

        html += f"""
            </div>
            <div class="half-card">
                <div class="half-title">
                    <span class="survivor">{team_b_upper}</span> 求生 vs <span class="hunter">{team_a_upper}</span> 监管
                </div>
                <div style="text-align:center; font-size:0.85em; color:#888; margin-bottom:10px;">
                    求生期望 {rd['sB']:.2f} vs 监管期望 {rd['hA']:.2f}
                </div>
"""
        for i, (sa, sb) in enumerate(HALF_SCORES_REV):
            p = rd['half2'][4 - i]  # 反转概率数组
            bar_color = color_b if sa > sb else (color_a if sa < sb else "#9E9E9E")
            html += f"""
                <div class="score-row">
                    <div class="score-label">{sa}:{sb}</div>
                    <div class="score-bar-bg">
                        <div class="score-bar" style="width: {p*100:.1f}%; background: {bar_color};"></div>
                    </div>
                    <div class="score-prob">{p*100:.1f}%</div>
                </div>"""

        html += f"""
            </div>
        </div>
        <div class="combined-section">
            <div class="combined-title">第 {r} 局总比分预测</div>
            <div class="combined-grid">
"""
        max_p = max(rd['combined']) if max(rd['combined']) > 0 else 1
        for i, (sa, sb) in enumerate(ROUND_SCORES):
            p = rd['combined'][i]
            if p < 0.0001:
                continue
            bar_color = color_a if sa > sb else (color_b if sa < sb else "#9E9E9E")
            html += f"""
                <div class="combined-item">
                    <div class="combined-score">{sa}:{sb}</div>
                    <div class="combined-bar-bg">
                        <div class="combined-bar" style="width: {p/max_p*100:.1f}%; background: {bar_color};"></div>
                    </div>
                    <div class="combined-prob">{p*100:.2f}%</div>
                </div>"""

        html += """
            </div>
        </div>
    </div>"""

    # BO3总预测
    html += """
    <div class="section-title">BO3 总预测</div>
    <div class="bo3-table">
        <table>
            <thead>
                <tr>
                    <th>胜者</th>
                    <th>比分</th>
                    <th>平局数</th>
                    <th>概率</th>
                    <th>概率分布</th>
                </tr>
            </thead>
            <tbody>
"""
    max_outcome_p = bo3_outcomes[0][3] if bo3_outcomes else 1
    for winner, nw, dc, p in bo3_outcomes:
        winner_name = team_a_upper if winner == 1 else team_b_upper
        winner_class = "winner-a" if winner == 1 else "winner-b"
        if nw == 0:
            score_str = "2:2 (比小分)"
        else:
            score_a = 2 if nw > 0 else 2 + nw
            score_b = 2 if nw < 0 else 2 - nw
            score_str = f"{score_a}:{score_b}"
        dc_str = f"{dc}局" if dc != 0 else "无"
        bar_color = color_a if winner == 1 else color_b

        html += f"""
                <tr>
                    <td class="{winner_class}">{winner_name}</td>
                    <td>{score_str}</td>
                    <td>{dc_str}</td>
                    <td>{p*100:.2f}%</td>
                    <td style="width:200px;">
                        <div style="background:#f0f0f0; height:24px; border-radius:4px; overflow:hidden;">
                            <div style="width:{p/max_outcome_p*100:.1f}%; height:100%; background:{bar_color}; border-radius:4px;"></div>
                        </div>
                    </td>
                </tr>"""

    html += """
            </tbody>
        </table>
    </div>
</div>
</body>
</html>"""

    with open("match_prediction.html", "w", encoding="utf-8") as f:
        f.write(html)
    print(f"对战预测HTML已生成: match_prediction.html")
    print(f"{team_a_upper} 胜率: {win_a*100:.1f}%  |  {team_b_upper} 胜率: {win_b*100:.1f}%")


def main():
    parser = argparse.ArgumentParser(description='IVL对战预测')
    parser.add_argument('team_a', help='队伍A名称')
    parser.add_argument('team_b', help='队伍B名称')
    parser.add_argument('--data', default='stats.txt', help='stats数据文件路径')
    args = parser.parse_args()

    team_a = args.team_a.lower()
    team_b = args.team_b.lower()

    if team_a not in teams:
        print(f"错误: 未知队伍 '{team_a}'，可选: {', '.join(teams)}")
        sys.exit(1)
    if team_b not in teams:
        print(f"错误: 未知队伍 '{team_b}'，可选: {', '.join(teams)}")
        sys.exit(1)
    if team_a == team_b:
        print("错误: 两支队伍不能相同")
        sys.exit(1)

    stats = load_stats_from_file(args.data)
    if team_a not in stats:
        print(f"错误: 在stats文件中找不到队伍 '{team_a}' 的数据")
        sys.exit(1)
    if team_b not in stats:
        print(f"错误: 在stats文件中找不到队伍 '{team_b}' 的数据")
        sys.exit(1)

    generate_match_html(team_a, team_b, stats)


if __name__ == "__main__":
    main()
