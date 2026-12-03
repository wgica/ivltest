"""联赛状态：队伍顺序、强度参数、当前战绩、剩余赛程。

数据全部来自仓库根目录 data/（唯一真源）：本包只读取、不写入，
也不 import 主平台的任何代码。
"""

from __future__ import annotations

import json
from dataclasses import dataclass
from pathlib import Path

# 本包位于 <repo>/scenario/ivlscenario/，数据在 <repo>/data/
DEFAULT_DATA_DIR = Path(__file__).resolve().parents[2] / "data"

# data/stats.txt 每行 "队名 + 12 个浮点数"。主程序只取索引 [0][1][2][4][5][6]：
# 前 3 个是求生者侧强度，后 3 个是监管者侧强度（见 cpp/src/main.cpp:530-578）。
STAT_INDEXES = (0, 1, 2, 4, 5, 6)

# 排序键的进制：胜场 > 净胜局 > 平局记录（与 cpp/src/main.cpp:685-691 逐字一致）
WIN_BASE = 10000
NET_BASE = 100


@dataclass(frozen=True)
class Record:
    """一支队伍的战绩。net_rounds = 净胜局，draws = 平局记录。"""

    wins: int
    losses: int
    net_rounds: int
    draws: int

    @property
    def played(self) -> int:
        return self.wins + self.losses

    @property
    def sort_key(self) -> int:
        """平台排序键：越小越靠前。"""
        return -self.wins * WIN_BASE - self.net_rounds * NET_BASE - self.draws

    def advance(self, won: bool, net_rounds: int, draws: int) -> "Record":
        """接一场比赛之后的战绩（净胜局/平局记录是**本方视角**的增量）。"""
        if won:
            return Record(self.wins + 1, self.losses,
                          self.net_rounds + net_rounds, self.draws + draws)
        return Record(self.wins, self.losses + 1,
                      self.net_rounds + net_rounds, self.draws + draws)


@dataclass(frozen=True)
class League:
    """一个赛季的静态快照：队伍顺序 + 强度 + 战绩 + 剩余赛程。"""

    teams: tuple[str, ...]           # 权威顺序，等于 stats.txt 的行序
    stats: dict[str, tuple[float, ...]]
    records: dict[str, Record]
    remaining: tuple[tuple[str, str], ...]   # (主队, 客队)

    @property
    def size(self) -> int:
        return len(self.teams)

    def index(self, team: str) -> int:
        return self.teams.index(team) if team in self.teams else self._resolve(team)

    def _resolve(self, name: str) -> int:
        low = name.strip().lower()
        for i, t in enumerate(self.teams):
            if t.lower() == low:
                return i
        raise KeyError(f"未知队伍：{name}（可选：{', '.join(self.teams)}）")

    def resolve(self, name: str) -> str:
        """把任意大小写的队名解析成权威写法。"""
        return self.teams[self._resolve(name)]

    def record_of(self, team: str) -> Record:
        return self.records[self.resolve(team)]

    def matches_of(self, team: str) -> tuple[tuple[str, str], ...]:
        """该队剩余的比赛（保持赛程顺序，主客分明）。"""
        name = self.resolve(team)
        return tuple(m for m in self.remaining if name in m)

    def opponents_of(self, team: str) -> tuple[str, ...]:
        name = self.resolve(team)
        return tuple(away if home == name else home for home, away in self.matches_of(name))

    def standings(self) -> list[tuple[str, Record, int]]:
        """当前排名：(队名, 战绩, 名次)。名次 1 起。"""
        order = sorted(range(self.size), key=lambda i: self.teams[i])
        order = sorted(order, key=lambda i: self.records[self.teams[i]].sort_key)
        return [(self.teams[i], self.records[self.teams[i]], pos + 1)
                for pos, i in enumerate(order)]

    def match_count_of(self, team: str) -> int:
        return len(self.matches_of(team))


def _read_text(path: Path) -> str:
    return path.read_text(encoding="utf-8")


def load_stats(path: Path) -> tuple[tuple[str, ...], dict[str, tuple[float, ...]]]:
    teams: list[str] = []
    stats: dict[str, tuple[float, ...]] = {}
    for raw in _read_text(path).splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split()
        if len(parts) < 13:
            raise ValueError(f"stats.txt 行格式不对：{raw!r}")
        name = parts[0]
        nums = tuple(float(x) for x in parts[1:13])
        teams.append(name)
        stats[name] = tuple(nums[i] for i in STAT_INDEXES)
    if not teams:
        raise ValueError("stats.txt 在吗？一行队伍都没读到")
    return tuple(teams), stats


def load_scores(path: Path, teams: tuple[str, ...]) -> dict[str, Record]:
    raw = json.loads(_read_text(path))
    records: dict[str, Record] = {}
    for key, val in raw.items():
        name = next((t for t in teams if t.lower() == str(key).lower()), None)
        if name is None:
            raise ValueError(f"now_score.json 里的队伍对不上 stats.txt：{key!r}")
        wins, losses, net_rounds, draws = (int(x) for x in val[:4])
        records[name] = Record(wins, losses, net_rounds, draws)
    missing = [t for t in teams if t not in records]
    if missing:
        raise ValueError(f"now_score.json 缺少队伍：{', '.join(missing)}")
    return records


def load_remaining(path: Path, teams: tuple[str, ...]) -> tuple[tuple[str, str], ...]:
    lookup = {t.lower(): t for t in teams}
    seen: set[tuple[str, str]] = set()
    out: list[tuple[str, str]] = []
    for raw in _read_text(path).splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split()
        if len(parts) < 2:
            continue
        home = lookup.get(parts[0].lower())
        away = lookup.get(parts[1].lower())
        if home is None or away is None:
            raise ValueError(f"remaining_matches.txt 里的队伍对不上：{raw!r}")
        if home == away:
            continue
        # 与平台一致：按**有序对**去重（act gr 与 gr act 是两场不同的比赛）
        if (home, away) in seen:
            continue
        seen.add((home, away))
        out.append((home, away))
    return tuple(out)


def load_league(data_dir: str | Path | None = None) -> League:
    """从 data/ 读取一个完整快照。"""
    base = Path(data_dir) if data_dir is not None else DEFAULT_DATA_DIR
    teams, stats = load_stats(base / "stats.txt")
    records = load_scores(base / "now_score.json", teams)
    remaining = load_remaining(base / "remaining_matches.txt", teams)
    return League(teams, stats, records, remaining)
