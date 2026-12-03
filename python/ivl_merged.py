import math
import argparse
import os
import time
import numpy as np
from numba import jit, njit, prange

FACTORIALS = [1, 1, 2, 6, 24, 120]

teams = ("act", "dou5", "fpx.zq", "gg", "gr", "mrc", "te", "wbg", "wolves", "asc")

parser = argparse.ArgumentParser(description='IVL联赛排名预测分析')
parser.add_argument('--no-input', action='store_true', help='跳过交互式输入，使用默认值')
parser.add_argument('--data', default='stats.txt',
                    help='stats数据文件路径（默认按 data/stats.txt 查找）')
parser.add_argument('--report', default=None,
                    help='报告输出路径（默认写到脚本所在目录 ivl_prediction_report.html）')
parser.add_argument('--sim', type=int, default=100000, choices=[100000, 1000000, 10000000],
                    help='模拟次数: 100000(10万)、1000000(100万) 或 10000000(1000万)，默认10万')
args = parser.parse_args()


# ---------------------------------------------------------------------------
# 路径解析（与 C++ 版同一套规则）
#   共享数据住仓库的 data/：当前目录 → 当前目录/data → 脚本目录及其各级父目录/data
#   产物（报告）落脚本所在目录，不管从哪儿调用都不撒在当前目录
# ---------------------------------------------------------------------------
SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))


def _candidate_bases():
    bases = [os.getcwd(), SCRIPT_DIR]
    base = SCRIPT_DIR
    for _ in range(4):
        parent = os.path.dirname(base)
        if parent == base:
            break
        bases.append(parent)
        base = parent
    seen, out = set(), []
    for b in bases:
        if b not in seen:
            seen.add(b)
            out.append(b)
    return out


def find_data_dir():
    """共享数据目录 data/ 的位置；找不到返回 None。"""
    for b in _candidate_bases():
        d = os.path.join(b, 'data')
        if os.path.isdir(d):
            return d
    return None


def resolve_data_file(name):
    """输入文件：优先用现存的那份；都不存在时按 data/ 落位（免得新文件撒在当前目录）。"""
    if os.path.isabs(name):
        return name
    for b in _candidate_bases():
        for cand in (os.path.join(b, name), os.path.join(b, 'data', name)):
            if os.path.exists(cand):
                return cand
    data_dir = find_data_dir()
    if data_dir is None or os.path.dirname(name):
        return name
    return os.path.join(data_dir, name)


STATS_PATH = resolve_data_file(args.data)
SCORE_PATH = resolve_data_file('now_score.json')
# 报告名跟着模拟次数走（与 C++ 版同一规则）：10万 → ivl_prediction_report.html，
# 100万/1000万 → ..._1M.html / ..._10M.html
_REPORT_SUFFIX = {1000000: '_1M', 10000000: '_10M'}.get(args.sim, '')
REPORT_PATH = args.report or os.path.join(SCRIPT_DIR, f'ivl_prediction_report{_REPORT_SUFFIX}.html')
TEAM_ORDER = list(teams)   # 载入 stats 后按 stats.txt 的实际顺序覆盖（决定 JSON 键序）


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


def load_stats_full_from_file(filepath="stats.txt"):
    """按 stats.txt 原始 36 列载入（前 12 列场均、中 12 列得失比、后 12 列场均净胜分；模拟仍然只用上面那 6 列）"""
    full = {}
    has_net = False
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
            if len(nums) >= STAT_CELLS:
                has_net = True
            while len(nums) < STAT_CELLS:
                nums.append(0.0)
            full[team_name] = nums[:STAT_CELLS]
    full["_has_net"] = has_net
    return full


STAT_COLS = 12    # 每套视图的列数（表头、热力色分组都按它）
STAT_CELLS = 36   # stats.txt 每行真正保留的数值个数：12 场均 + 12 得失比 + 12 场均净胜分


def stat_value(team, col):
    """得分表取数：越界或球队缺失返回 0.0（与 C++ statValue 同口径）"""
    row = STATS_FULL.get(team)
    if not row or col < 0 or col >= len(row):
        return 0.0
    return row[col]


DEFAULT_NOW_SCORE = {
    "gr": [0, 0, 0, 0],
    "gg": [0, 0, 0, 0],
    "wbg": [0, 0, 0, 0],
    "fpx.zq": [0, 0, 0, 0],
    "act": [0, 0, 0, 0],
    "te": [0, 0, 0, 0],
    "wolves": [0, 0, 0, 0],
    "mrc": [0, 0, 0, 0],
    "asc": [0, 0, 0, 0],
    "dou5": [0, 0, 0, 0],
}


def load_saved_scores(filepath=None):
    filepath = filepath or SCORE_PATH
    try:
        import json
        with open(filepath, 'r', encoding='utf-8') as f:
            data = json.load(f)
        if isinstance(data, dict) and all(t in data for t in teams):
            return data
        if isinstance(data, dict) and any(t in data for t in teams):
            # 队名只对上一部分（某队改过名，两边用了新旧两个名字）：能用多少用多少，
            # 但绝不回写这份文件（见 input_now_score）
            return {t: data.get(t, DEFAULT_NOW_SCORE[t]) for t in teams}
    except (FileNotFoundError, json.JSONDecodeError, OSError):
        pass
    return DEFAULT_NOW_SCORE


def score_match_count(filepath=None):
    """文件里能对上 teams 的队数（读不到 / 解析失败返回 0）。"""
    filepath = filepath or SCORE_PATH
    try:
        import json
        with open(filepath, 'r', encoding='utf-8') as f:
            data = json.load(f)
    except (FileNotFoundError, json.JSONDecodeError, OSError):
        return 0
    if not isinstance(data, dict):
        return 0
    return sum(1 for t in teams if t in data)


def save_scores(now_score, filepath=None):
    import json
    filepath = filepath or SCORE_PATH
    # 键序按 stats.txt（TEAM_ORDER），换行符固定 LF：这样和 C++ 版写的 now_score.json
    # 逐字节一致，两个版本来回跑不会互相"重排"这份共享数据。
    ordered = {t: now_score[t] for t in TEAM_ORDER if t in now_score}
    for t, v in now_score.items():
        if t not in ordered:
            ordered[t] = v
    with open(filepath, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(ordered, f, indent=2, ensure_ascii=False)


def input_now_score():
    saved_scores = load_saved_scores()
    file_present = os.path.exists(SCORE_PATH)
    matched = score_match_count(SCORE_PATH) if file_present else 0
    # 文件在、但队名没全部对上：绝不能回写 —— 一写就会把对不上的队整条抹掉，等于静默丢战绩。
    unreadable = file_present and matched != len(teams)

    def warn_unreadable():
        print(f"警告: {os.path.abspath(SCORE_PATH)} 存在，但只匹配到 {matched}/{len(teams)} 支队伍"
              f"（多半是队名对不上：某队改过名，两边用了不同名字）。")
        print("      本次按已读到的部分计算，且**不覆盖**该文件；"
              "要用它请先运行 cpp\\build\\ivlscore.exe 面板把队名改一致。\n")

    if args.no_input:
        if unreadable:
            warn_unreadable()
            return saved_scores
        print("使用已保存的积分数据\n")
        save_scores(saved_scores)
        return saved_scores

    now_score = {}
    print("请输入各队伍当前积分 (格式: 胜场 败场 净胜局 平局记录)")
    print("直接按回车使用上次保存的值\n")
    typed = False
    for team in teams:
        saved = saved_scores.get(team, DEFAULT_NOW_SCORE.get(team, [0, 0, 0, 0]))
        prompt = f"{team.upper()} [{saved[0]} {saved[1]} {saved[2]} {saved[3]}]: "
        try:
            user_input = input(prompt).strip()
            if user_input:
                values = list(map(int, user_input.split()))
                if len(values) == 4:
                    now_score[team] = values
                    typed = True
                else:
                    print(f"  格式错误，使用上次保存的值")
                    now_score[team] = saved
            else:
                now_score[team] = saved
        except ValueError:
            print(f"  输入错误，使用上次保存的值")
            now_score[team] = saved

    if unreadable and not typed:
        warn_unreadable()
        return now_score
    save_scores(now_score)
    print(f"\n积分数据已自动保存: {os.path.abspath(SCORE_PATH)}\n")
    return now_score


stats = load_stats_from_file(STATS_PATH)
STATS_FULL = load_stats_full_from_file(STATS_PATH)
TEAM_ORDER = list(stats.keys()) or list(teams)
print(f"stats 数据: {os.path.abspath(STATS_PATH)}")
print(f"积分文件  : {os.path.abspath(SCORE_PATH)}")
now_score = input_now_score()


def get_all_possible_matches():
    matches = []
    for i, t1 in enumerate(teams):
        for j in range(i + 1, len(teams)):
            t2 = teams[j]
            matches.append((t1, t2))
    return matches


DEFAULT_REMAINING_MATCHES = get_all_possible_matches()


def load_remaining_matches(filepath="remaining_matches.txt"):
    matches = []
    try:
        with open(filepath, 'r', encoding='utf-8') as f:
            for line in f:
                line = line.strip()
                if not line or line.startswith('#'):
                    continue
                parts = line.split()
                if len(parts) >= 2:
                    t1 = parts[0].lower()
                    t2 = parts[1].lower()
                    if t1 in teams and t2 in teams and t1 != t2:
                        matches.append((t1, t2))
    except FileNotFoundError:
        pass
    return matches


# 暂时禁用 remaining_matches.txt，改为模拟所有两两对阵
# remaining_matches = load_remaining_matches()
remaining_matches = get_all_possible_matches()
print(f"模拟模式: 全部 {len(remaining_matches)} 场两两对阵")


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
    scores = [(0, 10), (1, 8), (2, 7), (2, 6), (3, 6), (3, 5),
              (4, 4), (5, 5), (5, 3), (6, 3), (6, 2), (7, 2), (8, 1), (10, 0)]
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
    res = [[[0 for _ in range(7)] for _ in range(5)] for i in range(2)]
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


@njit
def ran_sel(res_flat):
    r = np.random.random()
    for idx in range(len(res_flat)):
        r -= res_flat[idx]
        if r < 0:
            i = idx // 35
            j = (idx % 35) // 7
            k = idx % 7
            return i, j, k
    return 0, 0, 0


team_index = {t: i for i, t in enumerate(teams)}

resall = np.zeros((10, 10, 70), dtype=np.float64)

for t1, t2 in remaining_matches:
    i = team_index[t1]
    j = team_index[t2]
    if i < j:
        res = sim_bo3(stats[t1], stats[t2])
        idx = 0
        for ii in range(2):
            for jj in range(5):
                for kk in range(7):
                    resall[i, j, idx] = res[ii][jj][kk]
                    idx += 1
    else:
        res = sim_bo3(stats[t2], stats[t1])
        idx = 0
        for ii in range(2):
            for jj in range(5):
                for kk in range(7):
                    resall[j, i, idx] = res[ii][jj][kk]
                    idx += 1

matches_array = np.zeros((len(remaining_matches), 2), dtype=np.int32)
for idx, (t1, t2) in enumerate(remaining_matches):
    matches_array[idx, 0] = team_index[t1]
    matches_array[idx, 1] = team_index[t2]

now_score_array = np.zeros((10, 4), dtype=np.int32)
for i, t in enumerate(teams):
    now_score_array[i] = now_score[t]


@njit
def one_test_numba(resall_arr, matches_arr, now_score_arr):
    new_score = np.copy(now_score_arr)
    n_matches = matches_arr.shape[0]
    
    for m in range(n_matches):
        i = matches_arr[m, 0]
        j = matches_arr[m, 1]
        
        if i < j:
            res = resall_arr[i, j]
        else:
            res = resall_arr[j, i]
        
        winner, nw, dc = ran_sel(res)
        nw -= 2
        dc -= 3
        
        if winner == 1:
            new_score[i, 0] += 1
            new_score[j, 1] += 1
        else:
            new_score[i, 1] += 1
            new_score[j, 0] += 1
        new_score[i, 2] += nw
        new_score[j, 2] -= nw
        new_score[i, 3] += dc
        new_score[j, 3] -= dc
    
    keys = np.zeros(10, dtype=np.float64)
    for i in range(10):
        keys[i] = -new_score[i, 0] * 10000 - new_score[i, 2] * 100 - new_score[i, 3]
    
    ranked = np.argsort(keys)
    return ranked, new_score


@njit
def seed_numba(seed):
    # numba 的随机数要在 njit 里播种：Python 层的 np.random.seed() 根本管不到它
    # （实测在 Python 层 seed 之后，njit 里的 np.random.random() 仍然接着往下走）。
    np.random.seed(seed)


SIMULATION_COUNT = args.sim
if SIMULATION_COUNT == 100000:
    SIM_LABEL = "100k"
elif SIMULATION_COUNT == 1000000:
    SIM_LABEL = "1M"
else:
    SIM_LABEL = "10M"

def simulate(score_array, res_table, matches_arr, seed):
    """跑 SIMULATION_COUNT 次，返回 (各队各名次计数, 胜者组线, 附加组A线, 附加组B线)。

    同种子同次数 → 两次调用抽到的随机序列完全一样，
    这样"上一次 vs 这一次"的差值就只来自积分/赛程的变化，不带抽样噪声。
    """
    seed_numba(seed)
    all_res = np.zeros((10, 10), dtype=np.int64)
    winner_line_sum = 0.0
    playoff_a_line_sum = 0.0
    playoff_b_line_sum = 0.0

    for _ in range(SIMULATION_COUNT):
        ranked, new_score = one_test_numba(res_table, matches_arr, score_array)

        for pos in range(10):
            all_res[ranked[pos], pos] += 1

        rank4_score = new_score[ranked[3]][0]
        rank5_score = new_score[ranked[4]][0]
        rank6_score = new_score[ranked[5]][0]
        rank7_score = new_score[ranked[6]][0]
        rank8_score = new_score[ranked[7]][0]
        rank9_score = new_score[ranked[8]][0]

        winner_line_sum += (rank4_score + rank5_score) / 2
        playoff_a_line_sum += (rank6_score + rank7_score) / 2
        playoff_b_line_sum += (rank8_score + rank9_score) / 2

    return (all_res, winner_line_sum / SIMULATION_COUNT,
            playoff_a_line_sum / SIMULATION_COUNT,
            playoff_b_line_sum / SIMULATION_COUNT)


SIM_SEED = 20260101   # 与 C++ 版默认种子同一个数

print("----Stage 1----")
start_time = time.time()

if remaining_matches:
    print(f"模拟次数: {SIMULATION_COUNT:,} ({SIM_LABEL})")
    (all_res, winner_line,
     playoff_a_line, playoff_b_line) = simulate(now_score_array, resall, matches_array, SIM_SEED)
else:
    all_res = np.zeros((10, 10), dtype=np.int64)
    print("无剩余比赛，直接输出当前排名")
    ranked = np.lexsort((-now_score_array[:, 3], -now_score_array[:, 2], -now_score_array[:, 0]))
    for pos in range(10):
        all_res[ranked[pos], pos] = SIMULATION_COUNT
    
    rank4_score = now_score_array[ranked[3]][0]
    rank5_score = now_score_array[ranked[4]][0]
    rank6_score = now_score_array[ranked[5]][0]
    rank7_score = now_score_array[ranked[6]][0]
    rank8_score = now_score_array[ranked[7]][0]
    rank9_score = now_score_array[ranked[8]][0]
    
    winner_line = (rank4_score + rank5_score) / 2
    playoff_a_line = (rank6_score + rank7_score) / 2
    playoff_b_line = (rank8_score + rank9_score) / 2

print(f"胜者组分数线: {winner_line:.2f}胜")
print(f"附加组A分数线: {playoff_a_line:.2f}胜")
print(f"附加组B分数线: {playoff_b_line:.2f}胜")
print("----Stage 2----")


def format_prob(count):
    # 概率显示三档（与 C++ 版逐字一致）：
    #   count >= 10 且 prob >= 0.01%  → 两位小数百分比（20.25%）
    #   count >= 10 且 prob <  0.01%  → 1 位有效数字百分比（0.004%、0.0003%）
    #   count <  10                   → "N次/<次数>"（样本太少，百分比误差大）；0 次显示"未出现"
    if count >= 10:
        prob = count / SIMULATION_COUNT * 100
        if prob >= 0.01:
            return f"{prob:.2f}%"
        decimals = -int(math.floor(math.log10(prob)))
        # "1 位有效数字"：若四舍五入到 decimals 位会进位到上一档（0.0099% → 0.010%），
        # 就少留一位，显示成 0.01%。整数比较，与 C++ 版完全同式。
        if 200 * count * (10 ** decimals) >= 19 * SIMULATION_COUNT:
            decimals -= 1
        return f"{prob:.{decimals}f}%"
    if count == 0:
        return f"未出现/{SIM_LABEL}"
    return f"{count}次/{SIM_LABEL}"


# ---------------------------------------------------------------------------
# 差值徽标（与 C++ 版 fmtDelta / deltaSpan 逐字对齐）
# ---------------------------------------------------------------------------
DELTA_EPS = 0.005   # 小于半个显示单位就记作 ±0.00，免得页面上出现 "-0.00"


def fmt2(v):
    return f"{v:.2f}"


def short_float(v):
    """与 C++ shortFloat 同口径：17 有效数字，排序脚本用 data-v 原始值"""
    return repr(float(v))


def fmt_ratio(v, has_ratio):
    """得失比单元格：没有这份数据（老格式 stats.txt 只有 12 列）时显示 --"""
    if not has_ratio or not (v > 0.0):
        return "--"
    return fmt2(v)


def fmt_net(v, has_net):
    """场均净胜分单元格：带正负号的两位小数（-5.00 ~ +5.00，0 附近显示 0.00）；老格式缺列时显示 --"""
    if not has_net:
        return "--"
    if abs(v) < 0.005:
        return "0.00"
    return f"{v:+.2f}"


# 红→黄→绿热力色（「队伍平均得分」表的数据格底色），与 C++ heatColor 逐位一致：
#   t = 0   → #F8696B 红
#   t = 0.5 → #FFEB84 黄
#   t = 1   → #63BE7B 绿
# 两段各自线性插值，通道四舍五入到整数（用 floor(x + 0.5)，与 C++ 的 +0.5 截断一致）。
HEAT_RED = (248.0, 105.0, 107.0)
HEAT_YELLOW = (255.0, 235.0, 132.0)
HEAT_GREEN = (99.0, 190.0, 123.0)


def heat_color(t):
    t = float(t)
    if t != t:  # NaN
        t = 0.0
    if t < 0.0:
        t = 0.0
    elif t > 1.0:
        t = 1.0
    if t <= 0.5:
        src, dst, u = HEAT_RED, HEAT_YELLOW, t * 2.0
    else:
        src, dst, u = HEAT_YELLOW, HEAT_GREEN, (t - 0.5) * 2.0
    channels = [int(math.floor(src[k] + (dst[k] - src[k]) * u + 0.5)) for k in range(3)]
    return '#%02X%02X%02X' % (channels[0], channels[1], channels[2])


def fmt_delta(v, unit):
    if abs(v) < DELTA_EPS:
        return "±0.00" + unit
    return f"{v:+.2f}" + unit


def html_escape(s):
    return (str(s).replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")
            .replace('"', "&quot;").replace("'", "&#39;"))


def delta_span(v, unit, higher_is_better, note):
    """差值徽标：higher_is_better 决定涨是绿还是红（概率/胜场涨=好，平均位次涨=差）。"""
    kind = "flat"
    if v > DELTA_EPS:
        kind = "good" if higher_is_better else "bad"
    elif v < -DELTA_EPS:
        kind = "bad" if higher_is_better else "good"
    return (f'<span class="delta {kind}" title="{html_escape(note)}">'
            f'{fmt_delta(v, unit)}</span>')


def avg_rank_in(table, team):
    """某个结果矩阵里某队的平均位次（1..10）。"""
    return sum(int(table[team][j]) * (j + 1) for j in range(10)) / SIMULATION_COUNT


def generate_html_report(all_res, teams, winner_line, playoff_a_line, playoff_b_line,
                         prev_result=None, compare_label=""):
    # prev_result: "上一次模拟"的结果（.bak 存档重跑同一套模拟）；
    # 缺省 = 自己，差值全 0（对应 C++ 版没有 .bak 时的行为）。
    if prev_result is None:
        prev_result = (all_res, winner_line, playoff_a_line, playoff_b_line)
    prev_table, prev_winner_line, prev_playoff_a_line, prev_playoff_b_line = prev_result

    def bar_cell(count, prev_count, cls):
        """概率单元格：进度条保持原样，差值挂在进度条外侧、单元格的右下角。"""
        prob = count / SIMULATION_COUNT * 100
        d_prob = (count - prev_count) / SIMULATION_COUNT * 100
        note = f"上次 {format_prob(prev_count)} → 本次 {format_prob(count)}"
        return f"""
                        <td>
                            <div class="bar-container">
                                <div class="bar {cls}" style="width:{prob}%"></div>
                                <div class="bar-text prob-value">{format_prob(count)}</div>
                            </div>
                            <div class="delta-row">{delta_span(d_prob, "%", True, note)}</div>
                        </td>"""

    team_data = []
    for i, t in enumerate(teams):
        avg_rank = sum(p * (j + 1) for j, p in enumerate(all_res[i])) / SIMULATION_COUNT
        team_data.append((t, i, avg_rank))
    team_data.sort(key=lambda x: x[2])

    html_content = """<!DOCTYPE html>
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
        /* 队伍平均得分表：列分组配色沿用 group-table 色板，行首按当前排名沿用 rank-table 色板 */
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
    </style>
</head>
<body>
    <div class="container">
        <h1>🏆 IVL联赛排名预测分析</h1>
        <div class="subtitle">基于蒙特卡洛模拟的__SIMCOUNT__次预测结果</div>

        <div class="delta-toggle">
            <label class="delta-switch">
                <input type="checkbox" id="delta-toggle-input">
                <span class="delta-switch-track"></span>
                <span>显示与上次模拟的差值</span>
            </label>
            <span class="delta-toggle-hint">__COMPARE__</span>
        </div>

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
                <tbody>"""

    for t, i, avg_rank in team_data:
        winner_count = sum(int(v) for v in all_res[i][0:4])
        a_count = sum(int(v) for v in all_res[i][4:6])
        b_count = sum(int(v) for v in all_res[i][6:8])
        eliminate_count = sum(int(v) for v in all_res[i][8:10])
        prev_winner = sum(int(prev_table[i][k]) for k in range(0, 4))
        prev_a = sum(int(prev_table[i][k]) for k in range(4, 6))
        prev_b = sum(int(prev_table[i][k]) for k in range(6, 8))
        prev_eliminate = sum(int(prev_table[i][k]) for k in range(8, 10))
        prev_avg = avg_rank_in(prev_table, i)

        html_content += f"""
                    <tr>
                        <td class="team-name">{t.upper()}</td>{bar_cell(winner_count, prev_winner, "group-winner")}{bar_cell(a_count, prev_a, "group-a")}{bar_cell(b_count, prev_b, "group-b")}{bar_cell(eliminate_count, prev_eliminate, "group-eliminate")}
                        <td class="avg-rank">{avg_rank:.2f}<div class="delta-row">{delta_span(avg_rank - prev_avg, "", False, f"上次 {fmt2(prev_avg)} → 本次 {fmt2(avg_rank)}")}</div></td>
                    </tr>"""

    html_content += """
                </tbody>
            </table>
            </div>
        </div>

        <div class="card">
            <h2>📈 详细排名概率分布</h2>
            <div class="prob-scroll">
            <table class="rank-table">
                <thead>
                    <tr>
                        <th>名次</th>"""
    for t, i, avg_rank in team_data:
        html_content += f"""
                        <th>{t.upper()}</th>"""
    html_content += """
                    </tr>
                </thead>
                <tbody>"""

    rank_bar_classes = ['bar-gold', 'bar-silver', 'bar-bronze', 'bar-green', 'bar-sky', 'bar-sky', 'bar-purple', 'bar-purple', 'bar-red', 'bar-red']
    rank_labels = ['第1名', '第2名', '第3名', '第4名', '第5名', '第6名', '第7名', '第8名', '第9名', '第10名']

    for j in range(10):
        html_content += f"""
                    <tr>
                        <td class="team-name">{rank_labels[j]}</td>"""
        for t, i, avg_rank in team_data:
            count = int(all_res[i][j])
            prev_count = int(prev_table[i][j])
            html_content += bar_cell(count, prev_count, rank_bar_classes[j])
        html_content += """
                    </tr>"""

    html_content += """
                </tbody>
            </table>
            </div>
        </div>

        <div class="card">
            <h2>📊 队伍平均得分</h2>
            <div class="stat-view-toggle">
                <button type="button" class="stat-view-btn active" data-view="avg" onclick="ivlSwitchStatView(this)">平均分</button>
                <button type="button" class="stat-view-btn" data-view="ratio" onclick="ivlSwitchStatView(this)">得失比</button>
                <button type="button" class="stat-view-btn" data-view="net" onclick="ivlSwitchStatView(this)">场均净胜分</button>
            </div>
"""

    # 名次 → 与「详细排名概率分布」同一套首列渐变（rank-1 / rank-2 / rank-5-6 …）
    rank_classes = ['rank-1', 'rank-2', 'rank-3', 'rank-4', 'rank-5-6',
                    'rank-5-6', 'rank-7-8', 'rank-7-8', 'rank-9-10', 'rank-9-10']

    # 三张视图共用同一套表头（列完全相同），只有 rowspan 那一列的文案跟着视图走：0=场均, 1=得失比, 2=场均净胜分
    def stats_head(view):
        avgs = ('求生平均<br>AVGS', '求生得失比<br>RATIOS', '求生净胜<br>NETS')[view]
        avgh = ('监管平均<br>AVGH', '监管得失比<br>RATIOH', '监管净胜<br>NETH')[view]
        both = ('BO1-3双边平均得分', 'BO1-3双边得失比', 'BO1-3双边净胜分')[view]
        avg = ('总平均<br>AVG', '总得失比<br>RATIO', '总净胜<br>NET')[view]
        return f"""
                <colgroup>
                    <col style="width: 13%;">
                    <col span="12" style="width: 7.25%;">
                </colgroup>
                <thead>
                    <tr>
                        <th class="th-team" rowspan="2" data-sort-type="rank" data-col="0" onclick="ivlSortBy(this)">得分情况</th>
                        <th class="th-survivor" colspan="3">求生者BO1-3</th>
                        <th class="th-survivor" rowspan="2" data-sort-type="num" data-col="4" onclick="ivlSortBy(this)">{avgs}</th>
                        <th class="th-hunter" colspan="3">监管者BO1-3</th>
                        <th class="th-hunter" rowspan="2" data-sort-type="num" data-col="8" onclick="ivlSortBy(this)">{avgh}</th>
                        <th class="th-both" colspan="3">{both}</th>
                        <th class="th-both" rowspan="2" data-sort-type="num" data-col="12" onclick="ivlSortBy(this)">{avg}</th>
                    </tr>
                    <tr>
                        <th class="th-survivor" data-sort-type="num" data-col="1" onclick="ivlSortBy(this)">G1S</th>
                        <th class="th-survivor" data-sort-type="num" data-col="2" onclick="ivlSortBy(this)">G2S</th>
                        <th class="th-survivor" data-sort-type="num" data-col="3" onclick="ivlSortBy(this)">G3S</th>
                        <th class="th-hunter" data-sort-type="num" data-col="5" onclick="ivlSortBy(this)">G1H</th>
                        <th class="th-hunter" data-sort-type="num" data-col="6" onclick="ivlSortBy(this)">G2H</th>
                        <th class="th-hunter" data-sort-type="num" data-col="7" onclick="ivlSortBy(this)">G3H</th>
                        <th class="th-both" data-sort-type="num" data-col="9" onclick="ivlSortBy(this)">G1</th>
                        <th class="th-both" data-sort-type="num" data-col="10" onclick="ivlSortBy(this)">G2</th>
                        <th class="th-both" data-sort-type="num" data-col="11" onclick="ivlSortBy(this)">G3</th>
                    </tr>
                </thead>
"""

    show_ratio = any(stat_value(t, c) > 0.0 for t in [x for (x, _i, _r) in team_data]
                     for c in range(STAT_COLS, STAT_COLS * 2))
    show_net = bool(STATS_FULL.get("_has_net", False))

    # 一张视图的 <tbody>：view=0 场均（0..11），1 得失比（12..23），2 场均净胜分（24..35）。
    # 每列单独归一化：三张视图量纲完全不同，各自现算一套 min/max，不能共用。
    def stats_table_body(view):
        base = STAT_COLS * view
        names = [t for (t, _i, _r) in team_data]
        lo = [0.0] * STAT_COLS
        hi = [0.0] * STAT_COLS
        for c in range(STAT_COLS):
            vals = [stat_value(t, base + c) for t in names]
            if vals:
                lo[c] = min(vals)
                hi[c] = max(vals)
        out = ""
        for pos, (t, _i, _avg_rank) in enumerate(team_data):
            out += f"""
                    <tr data-rank="{pos}">
                        <td class="stat-team {rank_classes[pos] if pos < len(rank_classes) else rank_classes[-1]}">{t.upper()}</td>"""
            for c in range(STAT_COLS):
                cell_cls = 'stat-cell survivor-cell' if c < 4 else ('stat-cell hunter-cell' if c < 8 else 'stat-cell both-cell')
                value = stat_value(t, base + c)
                # 得失比/场均净胜分缺数据时写 "--"，不涂底色（否则整列 0 会被判成居中黄色）
                bg = ''
                has_cell = True if view == 0 else ((show_ratio and value > 0.0) if view == 1 else show_net)
                if has_cell:
                    span = hi[c] - lo[c]
                    tt = (value - lo[c]) / span if span > 0 else 0.5
                    bg = f' style="background:{heat_color(tt)}"'
                text = fmt2(value) if view == 0 else (fmt_ratio(value, show_ratio) if view == 1 else fmt_net(value, show_net))
                out += f"""
                        <td class="{cell_cls}" data-v="{short_float(value)}"{bg}>{text}</td>"""
            out += """
                    </tr>"""
        return out

    html_content += f"""            <div class="table-scroll" id="stat-view-avg">
            <table class="stats-table">""" + stats_head(0) + """                <tbody>""" + stats_table_body(0) + """
                </tbody>
            </table>
            </div>
"""
    html_content += f"""            <div class="table-scroll" id="stat-view-ratio" style="display: none;">
            <table class="stats-table">""" + stats_head(1) + """                <tbody>""" + stats_table_body(1) + """
                </tbody>
            </table>
            </div>
"""
    html_content += f"""            <div class="table-scroll" id="stat-view-net" style="display: none;">
            <table class="stats-table">""" + stats_head(2) + """                <tbody>""" + stats_table_body(2) + """
                </tbody>
            </table>
            </div>
"""

    html_content += """            <div class="stats-note">数值取自 data/stats.txt：按已结束比赛逐半场统计的场均得分（求生者/监管者各分 BO1-3，AVGS/AVGH 为该角色总场均，G1-G3/AVG 为每局双边场均）；切到「得失比」则把每个格子换成 <span style="color:#63BE7B">己方得分 ÷ 对方得分</span>（0 抓 0 跑 = 0/5，1 抓 1 跑 = 1/3），AVG 即全赛季总得分 ÷ 总失分；切到「场均净胜分」则显示 <span style="color:#63BE7B">(总得分 − 总失分) ÷ 半场数</span>（单半场 -5 ~ +5，基准线严格为 0，与单图胜负线性等价）。中间数据格按<span style="color:#63BE7B">每列自身的高低</span>着色：<span style="color:#F8696B">红=该列最差</span>、黄=居中、<span style="color:#63BE7B">绿=该列最好</span>。点击带 ⇅ 的表头按该列排序，第一列底色始终对应当前排名。</div>
        </div>

        <div class="card">
            <h2>🎯 预测摘要</h2>
            <div class="summary-grid">"""

    html_content += f"""
                <div class="summary-card" style="grid-column: 1 / -1; text-align: center; padding: 30px;">
                    <h3 style="color: #333; margin-bottom: 20px;">📊 晋级分数线预测</h3>
                    <div style="display: flex; justify-content: center; gap: 24px 60px; flex-wrap: wrap;">
                        <div style="color: #333;">
                            <div style="font-size: 1.2em; opacity: 0.7;">胜者组</div>
                            <div style="font-size: 3.5em; font-weight: 800; color: #4CAF50;">{winner_line:.2f}<span style="font-size: 0.5em;">胜</span></div>
                            <div class="delta-row" style="text-align: center; font-size: 1.4em;">{delta_span(winner_line - prev_winner_line, "胜", True, "相对上一次模拟的分数线变化")}</div>
                        </div>
                        <div style="color: #333;">
                            <div style="font-size: 1.2em; opacity: 0.7;">附加组A</div>
                            <div style="font-size: 3.5em; font-weight: 800; color: #FF9800;">{playoff_a_line:.2f}<span style="font-size: 0.5em;">胜</span></div>
                            <div class="delta-row" style="text-align: center; font-size: 1.4em;">{delta_span(playoff_a_line - prev_playoff_a_line, "胜", True, "相对上一次模拟的分数线变化")}</div>
                        </div>
                        <div style="color: #333;">
                            <div style="font-size: 1.2em; opacity: 0.7;">附加组B</div>
                            <div style="font-size: 3.5em; font-weight: 800; color: #2196F3;">{playoff_b_line:.2f}<span style="font-size: 0.5em;">胜</span></div>
                            <div class="delta-row" style="text-align: center; font-size: 1.4em;">{delta_span(playoff_b_line - prev_playoff_b_line, "胜", True, "相对上一次模拟的分数线变化")}</div>
                        </div>
                    </div>
                    <div style="color: #666; margin-top: 20px; font-size: 0.9em;">
                        * 分数线 = 相邻名次队伍胜场数的平均值
                    </div>
                </div>"""
    
    for t, i, avg_rank in team_data:
        most_likely_rank = np.argmax(all_res[i]) + 1
        current_wins = now_score[t][0]
        net_wins = now_score[t][2]
        net_wins_str = f"+{net_wins}" if net_wins > 0 else str(net_wins)
        net_wins_color = "#4CAF50" if net_wins > 0 else ("#F44336" if net_wins < 0 else "#666")
        
        html_content += f"""
                <div class="summary-card">
                    <h3>{t.upper()}</h3>
                    <div style="font-size: 1.2em; margin-bottom: 5px;">当前胜场<span style="font-size: 0.75em; color: #888; margin-left: 8px;">净胜局</span></div>
                    <div class="value" style="font-size: 2.5em;">{current_wins}<span style="font-size: 0.5em; color: {net_wins_color}; font-weight: normal; margin-left: 8px;">{net_wins_str}</span></div>
                    <div style="margin-top: 10px; opacity: 0.9;">
                        平均位次: <strong>{avg_rank:.2f}</strong> {delta_span(avg_rank - avg_rank_in(prev_table, i), "", False, f"上次 {fmt2(avg_rank_in(prev_table, i))} → 本次 {fmt2(avg_rank)}")}<br>
                        最可能名次: <strong>第{most_likely_rank}名</strong>
                    </div>
                </div>"""

    html_content += """
            </div>
        </div>

    </div>

    <script>
        // 差值开关：只在 body 上挂一个 class，所有 .delta 一次性显隐，不逐个改 DOM
        (function () {
            var input = document.getElementById('delta-toggle-input');
            if (!input) return;
            var KEY = 'ivl-show-delta';
            var saved = null;
            try { saved = window.localStorage.getItem(KEY); } catch (e) { saved = null; }
            if (saved === '1') input.checked = true;
            function apply() {
                document.body.classList.toggle('show-delta', input.checked);
                try { window.localStorage.setItem(KEY, input.checked ? '1' : '0'); } catch (e) {}
            }
            input.addEventListener('change', apply);
            apply();
        })();

        // 队伍平均得分表：点表头按该列排序（升序/降序切换），第一列可回到当前排名顺序
        // 平均分/得失比两张表各自记状态，互不干扰
        var ivlSortState = {};
        function ivlSortBy(th) {
            var table = th.closest('table');
            if (!table) return;
            if (!table.ivlKey) {
                table.ivlKey = 't' + (ivlSortState.__n = (ivlSortState.__n || 0) + 1);
            }
            var state = ivlSortState[table.ivlKey] || (ivlSortState[table.ivlKey] = { col: -1, desc: true });
            var tbody = table.tBodies[0];
            var rows = Array.prototype.slice.call(tbody.rows);
            var col = parseInt(th.getAttribute('data-col'), 10);
            var kind = th.getAttribute('data-sort-type');
            if (state.col === col) state.desc = !state.desc;
            else { state.col = col; state.desc = (kind === 'num'); }
            var desc = state.desc;
            var val = function (tr) {
                if (col === 0) return tr.getAttribute('data-rank') | 0;
                var cell = tr.cells[col];
                var raw = cell ? cell.getAttribute('data-v') : null;
                return raw === null ? Number.NEGATIVE_INFINITY : parseFloat(raw);
            };
            rows.sort(function (a, b) {
                var d = val(a) - val(b);
                if (d !== 0) return desc ? -d : d;
                return ((a.getAttribute('data-rank') | 0) - (b.getAttribute('data-rank') | 0));
            });
            for (var k = 0; k < rows.length; ++k) tbody.appendChild(rows[k]);
            var heads = table.tHead.querySelectorAll('th[data-col]');
            for (var h = 0; h < heads.length; ++h) {
                heads[h].classList.remove('sorted-asc', 'sorted-desc');
                if (parseInt(heads[h].getAttribute('data-col'), 10) === col)
                    heads[h].classList.add(desc ? 'sorted-desc' : 'sorted-asc');
            }
        }
        // 平均分 / 得失比 / 场均净胜分视图切换：只切容器的 display，DOM 不重建，排序状态各自保留
        function ivlSwitchStatView(btn) {
            var view = btn.getAttribute('data-view');
            var box = btn.parentNode;
            var btns = box.getElementsByTagName('button');
            for (var i = 0; i < btns.length; ++i) {
                btns[i].className = 'stat-view-btn' + (btns[i] === btn ? ' active' : '');
            }
            var card = box.parentNode;
            var panels = card.getElementsByClassName('table-scroll');
            for (var j = 0; j < panels.length; ++j) {
                var on = panels[j].id === 'stat-view-' + view;
                panels[j].style.display = on ? '' : 'none';
            }
            try { window.localStorage.setItem('ivl-stat-view', view); } catch (e) {}
        }
        (function () {
            var want = null;
            try { want = window.localStorage.getItem('ivl-stat-view'); } catch (e) { want = null; }
            if (want !== 'ratio' && want !== 'net') return;
            var btn = document.querySelector('.stat-view-btn[data-view="' + want + '"]');
            if (btn) ivlSwitchStatView(btn);
        })();
    </script>
</body>
</html>"""

    html_content = html_content.replace("__SIMCOUNT__", f"{SIMULATION_COUNT:,}")
    html_content = html_content.replace("__COMPARE__", html_escape(compare_label))
    report_dir = os.path.dirname(os.path.abspath(REPORT_PATH))
    os.makedirs(report_dir, exist_ok=True)   # --report 指向的目录不存在就建出来
    with open(REPORT_PATH, 'w', encoding='utf-8', newline='\n') as f:
        f.write(html_content)
    print(f"HTML报告已生成: {os.path.abspath(REPORT_PATH)}")


# ---- 基准：把"上一次"的存档重跑一遍，报告里的差值就是它和本次之差 ----
#   上一版积分 = <积分文件>.bak（抓数据脚本写新的之前会先备份旧的那份）。
#   同一条种子、同一次模拟次数，所以差异只来自"积分变了"。
#   Python 版的赛程固定是全部两两对阵（见上文 remaining_matches），所以只换积分重跑。
prev_result = (all_res, winner_line, playoff_a_line, playoff_b_line)   # 缺基准时 = 自己，差值全 0
compare_label = "没有找到上一次的存档（.bak），差值按 0 显示"
_score_bak = SCORE_PATH + ".bak"
if score_match_count(_score_bak) == len(teams):
    _prev_score_data = load_saved_scores(_score_bak)
    _prev_score_array = np.zeros((10, 4), dtype=np.int32)
    for _i, _t in enumerate(teams):
        _prev_score_array[_i] = _prev_score_data[_t]
    if remaining_matches:
        prev_result = simulate(_prev_score_array, resall, matches_array, SIM_SEED)
        compare_label = ("对比基准：上一次模拟（上一版积分 + 当前赛程 "
                         + str(len(remaining_matches)) + " 场，同种子同次数）")
print(compare_label)

for i, t in enumerate(teams):
    print(t, end=" ")
    print(format_prob(sum(all_res[i][0:4])), end=" ")
    print(format_prob(sum(all_res[i][4:6])), end=" ")
    print(format_prob(sum(all_res[i][6:8])), end=" ")
    print(format_prob(sum(all_res[i][8:10])), end=" ")
    ax = 0
    for j, p in enumerate(all_res[i]):
        ax += p * (j + 1)
    print("{:.2f}".format(ax / SIMULATION_COUNT))
    for j in all_res[i]:
        print(format_prob(j), sep="", end=" ")
    print("")

generate_html_report(all_res, teams, winner_line, playoff_a_line, playoff_b_line,
                      prev_result=prev_result, compare_label=compare_label)

end_time = time.time()
elapsed_time = end_time - start_time
print(f"\n计算用时: {elapsed_time:.2f} 秒")