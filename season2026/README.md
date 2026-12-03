# IVL 常规赛全程排名推演（多赛季）

自包含的动画网页：从常规赛首场播到最后一场，逐场结算真实积分榜并同步给出模型对前四席位的实时预测；
常规赛结束后接着播放附加赛 / 总决赛，最后高亮总冠军。

已生成的赛季（同一套 UI、同一套交互，顶部导航可互相跳转）：

| 赛季 | 常规赛区间 | 文件 | 总冠军 |
| --- | --- | --- | --- |
| 2026 夏季赛 | 2026-06-05 → 2026-08-02 | `../cpp/out/ivl_2026_summer_replay.html` | ACT（3:1 FPX.ZQ） |
| 2025 秋季赛 | 2025-10-02 → 2025-11-30 | `../cpp/out/ivl_2025_autumn_replay.html` | MRC（2:1 Gr） |
| 2025 夏季赛 | 2025-06-06 → 2025-08-09 | `../cpp/out/ivl_2025_summer_replay.html` | Wolves（2:1 WBG） |
| 2024 秋季赛 | 2024-10-04 → 2024-12-08 | `../cpp/out/ivl_2024_autumn_replay.html` | MRC（2:0 Wolves） |

## 打开

`cpp/out/ivl_*_replay.html` 是与 `cpp/out` 下既有报告同一套 UI（紫色渐变背景 + 白色圆角卡片 + 渐变条）的版本，**推荐**；
`index.html` 是 2026 夏季赛的深色霓虹版，内容与交互完全一致，只是外观不同。

直接双击打开即可（无需服务器，无外部依赖；同目录的 `dsh-badge.png` 只是页脚署名徽章）。

- 空格：播放 / 暂停
- ← / →：单步前进后退
- 播放条拖动：任意跳转；`直达结局` 直接到常规赛收官 + 冠军
- 深链：`#s=45` 直接定位到第 45 场
- 鼠标悬停积分榜任一行：高亮该队的排名轨迹曲线

## 页面内容

- **常规赛积分榜**：实时名次（名次变化用 translateY 动画）、胜-负、地图净胜、平局记录、模型给出的前四概率。
  排序规则与官方一致：胜场 › 地图净胜 › 平局记录。
  每场结算时，当前这场比赛的**胜者加蓝框、负者加红框**（播放、拖动进度条、单步跳转都会同步标记）。
- **当前对局**：正在结算的那一场，总比分、总积分、逐局比分（平局 / 加赛局都标注）。
- **官网最终排名（含季后赛）**：官方积分榜把附加赛 / 总决赛成绩一并计入，因此名次可能与「常规赛收官榜」不同；
  该卡片并列给出官网名次、胜-负、净胜、平局，以及该队在常规赛榜上的名次和季后赛带来的升降（▲ / ▼）。
- **附加赛 · 总决赛**：常规赛结束后自动推进，最后高亮总冠军。
  每行两支队伍按晋级状态着色——**胜者组绿 / 败者组黄 / 本场被淘汰红并加删除线**，队伍圆点用官方队徽代表色。
- **排名轨迹**：队伍的曲线（横轴为比赛场次，带日期刻度），标出前四 / 附加赛区色带。
- 顶部 KPI：已进行场次、比赛日、预测平均误差（模型期望名次与最终名次的平均绝对偏差）。

## 数据与模型

数据来自 IVL 官方赛程/积分接口（`../tools/fetch_ivl_results.mjs`），每个赛季常规赛 90 场（双循环，30 个比赛日，每日 3 场）。
官方缩写：2024 夏季赛 ~ 2026 夏季赛官网队名为 `GW`，2026 秋季赛起改名 `ASC`；页面按各赛季当时的口径显示 GW。
2024 夏季赛队伍为 11 支（含 YS）、且当年无 GW，因此本批未生成该赛季（需要时可照 `seasons.mjs` 追加）。

预测部分（仅作演示，非官方）：

- 先验：上一赛季常规赛的逐局 Bradley-Terry 强度（按队名映射到本赛季队伍）。
- 更新：本赛季每打完一场，用逐局胜负重新拟合 Bradley-Terry，再与先验按 W0=16 加权融合。
- 温度 LAM=0.5 收缩强度差，使概率不过度自信；各赛季 90 场回测：
  2026 夏季 logloss 0.719 / Brier 0.262 / 准确率 0.50，
  2025 秋季 0.600 / 0.205 / 0.756，2025 夏季 0.626 / 0.217 / 0.700，2024 秋季 0.618 / 0.214 / 0.678（基准 0.693）。
- 剩余赛程用蒙特卡洛模拟（每步 2500 次），非加赛局平局率与加赛局平局率按各赛季实测拟合。

## 文件

| 文件 | 说明 |
| --- | --- |
| `index.html` / `page.template.html` / `build_page.mjs` | 2026 夏季赛深色霓虹版成品页 / 模板 / 构建脚本 |
| `page.light.template.html` + `build_page_light.mjs` | 与 `cpp/out` 报告同一套 UI 的 2026 夏季赛浅色版（输出 `../cpp/out/ivl_2026_summer_replay.html`） |
| `page.season.template.html` + `build_page_season.mjs` | **多赛季通用模板**（`__TITLE__` / `__SUBTITLE__` / `__NAV__` / `__L__` / `__DAYS__` / `__TICKS__` / `__SIGN__` / `__DATA_JSON__` 占位符），一次构建全部赛季 |
| `seasons.mjs` | 赛季清单：数据文件、上一赛季（先验来源）、展示名、副标题、输出文件名 |
| `build_season_replay.mjs` | 通用数据构建：`node build_season_replay.mjs <赛季 key>` → `seasons/<key>.json` |
| `build_replay.mjs` / `replay-data.json` | 2026 夏季赛旧版数据构建（深色页使用） |
| `seasons/*.json` | 各赛季的 90 场比分、91 个快照、91 步预测、附加赛/总决赛、官网榜、模型参数 |
| `domtest_light.mjs` / `domtest_season.mjs` / `domtest.mjs` | 自制 DOM 桩跑完整播放流程做回归（不依赖浏览器） |
| `calib.mjs` / `halfdist.mjs` / `predscan.mjs` / `otcheck.mjs` | 标定与数据探查脚本（保留供复查） |

重新生成（在 `season2026/` 下执行）：

```bash
node ../tools/fetch_ivl_results.mjs --season 2025-秋季赛        # 拉官方数据（每赛季一次）
node build_season_replay.mjs 2025-autumn                       # 生成 seasons/2025-autumn.json
node build_page_season.mjs                                     # 一次生成全部赛季页面到 ../cpp/out/
node build_page_light.mjs && node build_page.mjs               # 2026 夏季赛单独页（浅色 / 深色）
node domtest_season.mjs ../cpp/out/ivl_2025_autumn_replay.html # 回归检查
```

[![](dsh-badge.png)](https://github.com/deepseek-ai/deepseek-harness)
