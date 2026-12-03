"""目标名次：胜者组 / 附加组A / 附加组B / 任意第 n 名。

平台口径（python/ivl_merged.py:475-501）：
    名次 1-4 → 胜者组，5-6 → 附加组A，7-8 → 附加组B
所以「进入胜者组」= 最终名次 <= 4，「进入附加赛」= 最终名次 <= 8。
"""

from __future__ import annotations

from dataclasses import dataclass

import numpy as np

# 名次区间 → (名次上界, 标签)
PRESETS: dict[str, "Goal"] = {}


@dataclass(frozen=True)
class Goal:
    """目标：最终名次 <= rank（at_least），或最终名次 == rank（exact）。"""

    rank: int
    exact: bool = False
    label: str = ""

    def describe(self) -> str:
        if self.exact:
            return f"第 {self.rank} 名"
        if self.label:
            return f"{self.label}（最终排名 ≤ {self.rank}）"
        return f"最终排名 ≤ {self.rank}"

    def mask(self, ranks: np.ndarray) -> np.ndarray:
        """按名次数组（1 起）算命中掩码。"""
        if self.exact:
            return ranks == self.rank
        return ranks <= self.rank

    def hit(self, rank: int) -> bool:
        return rank == self.rank if self.exact else rank <= self.rank


def _preset(rank: int, label: str) -> Goal:
    return Goal(rank=rank, exact=False, label=label)


PRESETS.update({
    "final": _preset(2, "总决赛"),
    "winners": _preset(4, "胜者组"),
    "playoff_a": _preset(6, "附加组A"),
    "playoff_b": _preset(8, "附加组B"),
    "playoffs": _preset(8, "附加赛"),
})


def parse_goal(text: str) -> Goal:
    """支持 winners / playoff_a / top6 / rank<=4 / place==3 这些写法。"""
    raw = (text or "").strip().lower()
    if not raw:
        return PRESETS["winners"]
    if raw in PRESETS:
        return PRESETS[raw]
    if raw.startswith("top") and raw[3:].isdigit():
        return Goal(rank=int(raw[3:]))
    if raw.startswith("place"):
        num = "".join(c for c in raw if c.isdigit())
        return Goal(rank=int(num), exact=True, label=f"第 {int(num)} 名")
    if raw.startswith("rank"):
        num = "".join(c for c in raw if c.isdigit())
        return Goal(rank=int(num))
    if raw.isdigit():
        return Goal(rank=int(raw))
    raise ValueError(f"看不懂的目标：{text!r}（可用：{', '.join(PRESETS)} / top8 / place==3）")
