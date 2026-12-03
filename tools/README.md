# IVL 赛程 / 赛果自动抓取

结论先说：**第五人格职业联赛官网 ivl.163.com 自带一个公开的 JSON 数据接口**，赛程、比分、积分榜都在里面，
且和官网页面同源、实时更新。本目录的 `tools/fetch_ivl_results.mjs` 就是基于它的抓取脚本，
Liquipedia 作为备用/增强源（补地图名、BP、录像）。

抓到的结果写进 `data/`：
- `data/ivl_<赛季>_matches.json` —— 机器可读（含每场逐局、逐半场比分）
- `data/ivl_<赛季>_schedule.md` —— 人可读报告（时间顺序赛程 + 已结束比赛详细比分 + 积分榜）

---

## 一、数据源：官网数据接口（首选）

官网页面本身是前端渲染的，数据来自网易的赛事同步服务 `comp-sync.webapp.163.com`。

### 1. 赛季列表（拿 competition uuid）

```
GET https://ivl.163.com/saichenlist.html
```

页面里每个赛季是一个 `<li data-uuid="...">2026IVL秋季赛</li>`，第一条（uuid 与「近期赛程」相同）就是当前赛季。
2026IVL秋季赛的 uuid 是 `DoxM4ZyMUhcu`（每个赛季/uuid 都会变，脚本自动解析，不写死）。

### 2. 赛程 + 赛果（核心接口）

```
GET https://comp-sync.webapp.163.com/h55_schedule_result/free_convey?competition_uuid=<uuid>
```

返回 `{status, msg, data:{code, message, data:[...]}}`，`data.data` 是比赛数组（2026 秋季赛目前 45 场常规赛）。
关键字段：

| 字段 | 含义 |
| :--- | :--- |
| `scheduleStartDatetime` | 比赛时间，北京时间 `YYYY-MM-DD HH:mm` |
| `competitionStageName` | 阶段：常规赛 / 附加赛 / 总决赛 |
| `competitionStageStartDate` / `competitionStageEndDate` | 阶段起止（本赛季常规赛 2026-10-02 ~ 2026-12-06） |
| `scheduleStatus` | `0` 未开始 / `1` 进行中 / `2` 已结束 |
| `teamAID` / `teamBID` | 队伍 ID（**全联盟稳定，用它来认队最靠谱**） |
| `teamAAbbr` / `teamBAbbr` | 队名缩写，注意有的队是中文（`成都GG`、`北京WBG`、`成都Wolves`） |
| `teamANameEng` / `teamBNameEng` | 中/英混排的队名，可能是 `GR` `FPX.ZQ`，也可能是 `成都GG` |
| `winTeamID` / `loseTeamID` / `scheduleWinnerID` | 胜者 / 负者 ID（已结束时才有） |
| `teamAWinAmount` / `teamBWinAmount` / `teamEqAmount` | A 胜局数 / B 胜局数 / 平局数 |
| `scheduleMatchList` | **逐局明细**（见下） |
| `scheduleUUID` / `scheduleID` | 单场标识 |

`scheduleMatchList` 每一项是「某一局的上/下半场」：

```
{ matchRound: 1,     // 第几局（1、2、3、4）
  matchAmount: "1",  // 第几半场（"1" 上半场 / "2" 下半场）
  camp1Abbr, camp2Abbr, camp1Point, camp2Point,  // 该半场双方得分
  startTime, endTime, matchUUID, matchID }
```

注意：同一局的两个半场里 `camp1Abbr` / `camp2Abbr` 是**互换**的（因为换边），
所以要先按队伍 ID 把 `camp1Point` / `camp2Point` 归到 A/B 两侧，再按局累加。脚本已经处理。

**还有一个更关键的点：camp1 / camp2 就是营地（角色），不是主客队。**

```
camp1Abbr / camp1Point = 监管者（屠夫）一方及其得分
camp2Abbr / camp2Point = 求生者（人类）一方及其得分
```

接口里没有写着「谁是人谁是屠」的字段名，但**列序本身就是角色**，不是主客队。
三类独立证据互相印证：

1. **官方积分规则**（[2022 版规则 9.1 节](http://id5.163.com/m/djs/news/20221005/31536_1045762.html)、
   [2025 版规则 7.1 节](https://id5.163.com/djs/news/20250609/31536_1239299.html) 同一张表）：

   | 逃脱人数 | 求生者得分 | 监管者得分 |
   | ---: | ---: | ---: |
   | 0 | 0 | 5 |
   | 1 | 1 | 3 |
   | 2 | 2 | 2 |
   | 3 | 3 | 1 |
   | 4 | 5 | 0 |

   即「己方达成人数 + 达成 4 人时 +1」。逃脱 + 淘汰恒 = 4，所以**两边得分之和只能是 4 或 5**
   （实测 264 个半场：`2-2`×144、`3-1`×50、`5-0`×38、`1-3`×29、`0-5`×3，无一例外）。
   `5-0` 就是四跑/四杀。破译进度不计分，只用于同分排名。
2. **官方队伍统计接口**：用 `camp1`=屠夫、`camp2`=求生 反推，与 `h55_ivl2020_team_result` 的
   `cvPointAvg`（求生者场均）/ `bcPointAvg`（监管者场均）/ `cvBattleAmount` 半场数逐队比对，
   **10 支队伍精确到两位小数全等**，2025 秋季赛同样 100% 对上。
3. **分布镜像法**：`camp1` 得 5 分出现 38 次、`camp2` 只有 3 次。若 `camp1` 是求生者，
   分布会镜像（`5-0` 应只剩约 3 次），与 Liquipedia 的 `t1hunter`/`t2hunter` 统计也对得上。

所以按角色统计时，直接取 `camp1Point` = 屠夫分、`camp2Point` = 人类分，别再按队 ID 归位后猜角色。

**通用校验**：任意一个半场，两个比分之和必须 ∈ {4, 5}。出现别的值就说明这行不是半场
（例如把「局总分」当成半场了）。`update_stats.mjs` 每次都会跑这个校验。

#### 顺便：每局的阵营是怎么定的

- 每局两个半场，两队各当一次监管者，**局内 camp1/camp2 必然互换**（132/132 成立）。
  也就是「A 监管打 B 求生」的上半场，下半场一定反过来由「B 监管打 A 求生」。
- 阵营选择权（2022/2023/2025 三版规则一致）：**局 1 乙队选、局 2 甲队选、局 3 乙队选**、加赛局甲选。
  选阵营 = 决定本局上半场自己打哪个阵营，下半场自动互换。
- 局与局之间谁先打监管者也经常变（每局重新按选边权决定），所以相邻两局常常是不同队伍先打监管者。
- 甲乙即本接口的 `teamA` / `teamB`。实测 2026 秋（45 场）：局 1 上半场由 **B** 打监管的 29 场、A 的 16 场；
  局 2 反过来（A 29 / B 16）；局 3 又是 B 占多（21/13）—— 与规则完全吻合，也说明「上半场主队打求生」是错的。
- 选方多数（约 6 成）会选「先打监管者」，所以 `camp1` 大多数时候是 teamB，但这只是统计倾向，不能拿来判角色。

### 3. 积分榜（可选，官方排名）

```
GET https://comp-sync.webapp.163.com/h55_team_ranking/free_convey?competition_uuid=<uuid>
GET https://comp-sync.webapp.163.com/h55_ivl2020_team_result/free_convey?competitionUUID=<uuid>   # 备用，字段更多（pointSum 等）
```

注意第二个接口的参数名是 `competitionUUID`，第一个是 `competition_uuid`，别写错。
返回 `rank / scheduleWinAmount / scheduleLoseAmount / matchRoundWinAmount / matchRoundLoseAmount` 等。
脚本用它来定排名顺序，并用逐局原始数据自己重算胜-负、局分、总得分（官方聚合字段偶有小出入，见「已知限制」）。

### 4. 战队 ID 对照表（2026 赛季）

| ID | 本项目队名 | 官网写法 |
| ---: | :--- | :--- |
| 1002 | MRC | MRC / 奇迹电子竞技俱乐部 |
| 1003 | FPX.ZQ | FPX.ZQ / 朱雀电子竞技俱乐部 |
| 1004 | DOU5 | DOU5 |
| 1005 | GG | 成都GG / 成都积极电子竞技俱乐部 |
| 1007 | WBG | 北京WBG / 微博电子竞技俱乐部第五人格分部 |
| 1009 | Wolves | 成都Wolves / 狼队电子竞技俱乐部 |
| 1010 | Gr | GR / GR电子竞技俱乐部 |
| 247058 | ACT | ACT |
| 522067 | TE | TE |
| 554156 | ASC | ASC |

---

## 二、备用数据源：Liquipedia（地图名 / BP / 录像）

- 页面：`https://liquipedia.net/identityv/wiki/IVL/<年份>/<Autumn|Summer>/Regular Season`
  （如 `IVL/2026/Autumn/Regular Season`，另有 `.../Group Stage` 等子页）
- 取 wikitext：`https://liquipedia.net/identityv/api.php?action=query&prop=revisions&rvprop=content&rvslots=main&format=json&titles=IVL/2026/Autumn/Regular Season`
- 每场比赛是一个 `{{Match ...}}` 模板（外层包在 `{{Matchlist}}` 里，注意别把 `{{Matchlist` 当成 `{{Match`），
  里面有 `|date=October 2, 2026 - 14:00 {{Abbr/CST}}|winner=2`、`|opponent1={{TeamOpponent|Funplus Phoenix Zhuque}}`、
  以及每局的 `{{Map|map=Eversleeping Town|vod=...|finished=true |t1survivor= |t1hunter= |t2survivor= |t2hunter=}}`。
- 必须带自定义 `User-Agent`（否则 403），并且**限速**（官方要求约 1 请求 / 2 秒），脚本只发 1 次请求。
- 用途：补「第几局打的是哪张地图」、B站录像链接；Liquipedia 更新比官网慢，最近几场往往还没填。

---

## 三、赛制与比分口径（2026 秋季赛常规赛）

- 10 支队伍，**双循环 BO3**（每两队打两场），常规赛共 90 场；阶段 2026-10-02 ~ 2026-12-06。
- 一场比赛按「局」计：每局含**上、下半场**（换边），每半场给出双方得分（求生者逃脱分 + 监管者淘汰分）。
  - 数据里怎么表达阵营：
    - `matches.json` 的每张地图 `halves[]` 都带 `hunter: 'A' | 'B'`（本半场谁打监管者），
      `a`/`b` 仍是「队 A / 队 B 的得分」；要还原「监管方得分 / 求生方得分」就用 `hunter` 去挑。
    - `_schedule.md` 的「四、逐局详细比分」按半场列出 **局 / 地图 / 半场 / 监管方 / 求生方 / 监管得分 / 求生得分 / A 得分 / B 得分**，
      每局末尾再加一行「本局合计」，避免把 A/B 的分数误读成人队/屠夫的分数。
- 一场比赛的胜负：先比**胜局数**；胜局数相同则比**总得分**；若连总得分都相同，
  则加赛第 4 局；第 4 局仍打平时，由官方最终判定（接口里的 `winTeamID` 就是官方判定的胜者）。
  例：2026-10-03 WBG vs ACT（4 局全平，16:16）官方判定 ACT 胜；2026-10-16 Gr vs DOU5（16:16）判定 DOU5 胜。
  脚本对这类比赛会标注「比分打平，官方判定」。
- 「局分」在报告里写成 `胜:负（N平）`，例如 `1:1（1平）` 表示各赢一局、另有一局平局。

---

## 四、用法

```bat
cd <仓库根目录>

node tools\fetch_ivl_results.mjs                       :: 当前赛季，写 data/ivl_<赛季>_matches.json 与 _schedule.md
node tools\fetch_ivl_results.mjs --stdout              :: 同时把报告打到终端
node tools\fetch_ivl_results.mjs --season 2026-秋季赛   :: 指定赛季（也接受 2026autumn / 2020秋 / uuid）
node tools\fetch_ivl_results.mjs --liquipedia          :: 追加地图名与录像链接（多 1 次请求）
node tools\fetch_ivl_results.mjs --stage 常规赛         :: 只看某阶段
node tools\fetch_ivl_results.mjs --emit-remaining data\remaining_matches.gen.txt   :: 额外导出"剩余比赛"清单（可直接喂给 C++ ivlsim）
node tools\fetch_ivl_results.mjs --update-project-data   :: 直接刷新 data\now_score.json + data\remaining_matches.txt（旧文件存 .bak）
```

无第三方依赖，Node >= 18。也可以用 `tools\fetch_ivl.bat` 直接双击。

### 自动化：DSH 会话内定时任务（不装、不改 Windows 任何设置）

自动化完全跑在 DSH 自己的定时任务里，不注册系统计划任务、不改注册表、不写系统目录。规则很简单：到点后 DSH 把下面这段话投给会话，我（AI）照做并汇报。

| 任务 | 触发 | 干什么 |
| :--- | :--- | :--- |
| `IVL 比赛日比分更新` | 每周 **五/六/日 22:30**（`30 22 * * 0,5-6`，Asia/Hong_Kong） | 跑抓取 → 列出当天新增赛果的逐局比分 → 报积分榜前 5 与剩余场次 → 校验与官方胜/败场是否一致 |
| `IVL 周一补漏校验` | 每周 **一 10:00**（`0 10 * * 1`） | 复查上周五/六/日有没有被官网回填或修正，列出差异；无差异只回一行 |

为什么是这个节奏：2026 秋季赛常规赛 **只排在周五、周六、周日**，每天 14:00 / 16:00 / 18:00 三场，一场约 1.5–2 小时 → 22:30 三场都打完了；周一是官网回填/修正的高发时段，所以单独补一次。

管理这些任务（在 DSH 里说一句就行）：

```text
「列一下现在的定时任务」        -> schedule_list
「把比赛日更新改到 23:15」      -> schedule_update
「把周一补漏那任务删了」        -> schedule_delete
「加一个赛季最后一天 12-06 的中午任务」-> schedule_create
```

**唯一的限制**：这是会话内定时任务，DSH 会话不在了就不会触发。要跨会话/长期无人值守，才需要 GitHub Actions、服务器 cron 之类的外部调度——把下面这行搬过去即可：

```bash
30 14 * * 0,5-6  cd /path/to/ivltest && node tools/fetch_ivl_results.mjs --update-project-data --liquipedia
```

#### 手动跑一次

```bat
tools\update_ivl.bat    :: 全流程：抓取 → 重算积分/剩余赛程 → 重跑 C++ 模拟 → 重生成预测报告
```

`update_ivl.bat` 干的三件事：

1. `node tools\fetch_ivl_results.mjs --update-project-data --liquipedia` —— 刷新 `data/ivl_*_matches.json`、`_schedule.md`、`now_score.json`、`remaining_matches.txt`
2. `node tools\update_stats.mjs` —— 从最新小局数据重算 `data/stats.txt`（队伍实力统计，见第六节）
3. `cpp\build\ivlsim.exe --no-input --sim 1000000 --data data\stats.txt --scores data\now_score.json --matches data\remaining_matches.txt --out cpp\out\ivl_prediction_report_1M.html` —— 重新生成**蒙特卡洛预测报告 HTML**

全程输出追加到 `logs\update_ivl.log`，任一步失败会写 `FAILED` 并以非 0 退出。只想跑其中一步就直接调对应命令。

> 预测报告（`cpp\out\ivl_prediction_report_1M.html`）是 C++ 模拟器生成的，**不是**抓取脚本生成的——抓取脚本只负责把数据喂给它。

---

## 五、把抓取结果喂给模拟器（--update-project-data）

```bat
node tools\fetch_ivl_results.mjs --update-project-data
```

一条命令同时刷新两个文件（旧文件自动备份为 `*.bak`，用 `--no-backup` 可关掉）：

| 文件 | 内容 |
| :--- | :--- |
| `data/now_score.json` | 每队 `[胜场, 败场, 净胜局, 平局记录]`，键序按 `stats.txt`、2 空格缩进 / LF |
| `data/remaining_matches.txt` | 剩余对局，每行 `队伍1 队伍2`（小写），已结束的不列入 |

四个数字怎么来的（与模拟器口径**逐位对齐**：`python/ivl_merged.py` 的 `one_test_numba`、`cpp/src/main.cpp` 的 `oneTest`/`simBo3`）：

- **胜场 / 败场**：按官方 `winTeamID` 记；
- **净胜局**：该队赢下的「局」数 − 输掉的「局」数（打平的局不计），**只数第 1–3 局**；
- **平局记录**：一场里若在第 1–3 局打平了 d 局，则**胜方记 −d、负方记 +d**（全联赛合计恒为 0）。
  这个方向是模拟器自己的约定（排名键 `-胜场*10000 - 净胜局*100 - 平局记录`），别按「平局越多越好」的直觉手改。

**为什么排除加赛局（`matchRound >= 4`）**：官网积分榜里 `matchRoundWinAmount` / `matchRoundLoseAmount`
**含**加赛局的胜负，`matchRoundEqAmount` 却**不含**加赛局的平局，两个口径不一致，所以
`mw − ml` 并不等于官网用于排名的 `matchRoundWinAmountDiff`（63 场时点：TE 7−15 = −8 vs 官方 −7、
ASC 9−17 = −8 vs −7、FPX.ZQ 12−12 = 0 vs −1、MRC 11−12 = −1 vs 1、GG 11−10 = 1 vs −1，共 5 队有差）。
而 `matchRoundWinAmountDiff` 与 `matchRoundEqRecord` 恰好等于「**只数第 1–3 局**」的胜-负差与平局记录
（2026 秋 63 场时点，10 支队逐位吻合）。所以本脚本按同一口径算，`now_score.json` 与官网榜单可以直接对数字。

剩余对局 = **已排定未开打**的场次 + 每个对阵的**镜像次回合**。IVL 常规赛是主客双循环，
2026 夏季赛实测：90 场 = 45 组对阵 × 2，且每组两个方向各一场。官方公布后半程后重跑会自动改用官方赛程；
若某赛季是单循环，加 `--single-round` 关掉镜像补全。

脚本每次都会做自检并在不一致时告警：总胜 == 总败、净胜局合计 == 0、平局记录合计 == 0，
以及每队的**胜/败场、净胜数、平局记录**三项与官方积分榜（`scheduleWinAmount` / `scheduleLoseAmount` /
`matchRoundWinAmountDiff` / `matchRoundEqRecord`）是否逐位一致。三项全对时无警告输出。

---

## 六、重算队伍实力 stats.txt（update_stats.mjs）

```bat
node tools\update_stats.mjs            :: 当前赛季，写回 data/stats.txt（旧文件备份为 .bak）
node tools\update_stats.mjs --check    :: 只比对官方统计，不写文件（不一致则退出码 1）
node tools\update_stats.mjs --dry-run  :: 打印场均+得失比两张表，不写文件
node tools\update_stats.mjs --season 2025IVL秋季赛 --check
```

`ivlsim` 的胜负概率**完全**由 `data/stats.txt` 的 6 个数字决定（`cpp/src/main.cpp:422`、
`python/ivl_merged.py:92` 取的索引是 `[0][1][2][4][5][6]`）。stats.txt 不跟着比赛更新，
预测就是拿旧数据算的，所以这一步必须放进自动流程。

### 24 列的含义（每行：队名 + 24 个 Tab 分隔的数字）

**前 12 列 = 场均**（两位小数，老格式，模拟器与所有历史脚本都只读这 12 列），**后 12 列 = 得失比**（四位小数，同口径的「己方得分 ÷ 对方得分」）。老文件只有 12 个数字也能读，后 12 列当作 0（报告里显示 --）。

#### 场均（索引 0–11）

| 索引 | 列 | 算法 |
| ---: | :--- | :--- |
| 0–2 | 求生者 BO1 / BO2 / BO3 场均 | 该队作为**求生者**在第 1/2/3 局拿到的 `camp2Point` 平均值 |
| 3 | 求生者总场均 | 所有求生半场得分之和 / 求生半场数 |
| 4–6 | 监管者 BO1 / BO2 / BO3 场均 | 该队作为**监管者**在第 1/2/3 局拿到的 `camp1Point` 平均值 |
| 7 | 监管者总场均 | 所有监管半场得分之和 / 监管半场数 |
| 8–10 | BO1–3 双边场均 | `(求生 BO_n + 监管 BO_n) / 2` |
| 11 | 总场均 | 该队所有半场（人+屠）得分总和 / 总半场数 |

#### 得失比（索引 12–23，四位小数）

| 索引 | 列 | 分子 / 分母 |
| ---: | :--- | :--- |
| 12–14 | 求生者 BO1 / BO2 / BO3 得失比 | 该队打求生者时第 n 局的己方求生得分和 ÷ 对方监管者得分和 |
| 15 | 求生者总得失比 | 求生者总得分 ÷ 求生者总失分 |
| 16–18 | 监管者 BO1 / BO2 / BO3 得失比 | 该队打监管者时第 n 局的己方监管得分和 ÷ 对方求生者得分和 |
| 19 | 监管者总得失比 | 监管者总得分 ÷ 监管者总失分 |
| 20–22 | BO1–3 双边得失比 | 第 n 局两半场合起来（= 求生 + 监管两列之和） |
| 23 | 总得失比 | 全赛季总得分 ÷ 总失分（用户口径：0 抓 0 跑 = 0/5、1 抓 1 跑 = 1/3） |

得失比的「得」和「失」来自同一批半场，人屠对称——半场得分规则是「己方达成人数 + 达成 4 人时 +1」（逃脱+淘汰恒等于 4），所以单半场得分 ∈ {0,1,2,3,5}，**分母恒 > 0，比值落在 (0, 5]**。分母为 0 时（理论上只会在没有半场时出现）写 `0.0000`。

口径细节：

- 只统计 `scheduleStatus == 2`（已结束）的比赛；未打完的不计入。
- **加赛（`matchRound == 4`）不计入 BO1–3 列**，但计入「总场均」，这样才能和官方 `cvPointAvg` / `bcPointAvg` 对齐。
- 某队某局没有数据（比如 2:0 提前结束、没打第 3 局）时，该列回退成该队该角色的总场均，并在输出里提示。
- 队名顺序沿用旧 `stats.txt`，新队伍追加在末尾（`now_score.json` 的键序跟着 stats.txt 走，别随意改顺序）。

### 自检

脚本每次都会：

1. 逐队比对官方 `h55_ivl2020_team_result` 的 `cvPointAvg`（求生场均）、`bcPointAvg`（监管场均）、
   `cvBattleAmount` / `bcBattleAmount`（半场数），**全部相等才算过**；
2. 检查每个半场的双方得分之和是否为 4 或 5，异常会告警；
3. 检查有没有对不上 `teamID` 的队伍缩写；
4. 得失比自检：12 列比值是否都在 (0,5]、双边列是否等于人/屠两列之和；`--check` 时同样纳入退出码。

---

## 七、已知限制

1. **官方按阶段分批公布赛程**：截至 2026-10-17，2026 秋季赛只公布了前半程 45 场（10-02 ~ 11-01），
   后半程（到 12-06）公布后重跑脚本会自动补全；脚本会在报告里标出阶段截止日期。
2. 官网接口是内部接口，没有正式文档承诺；字段若变动需同步改脚本（解析失败会直接报错，不会静默出错）。
3. 官方积分榜的聚合字段口径不一：`matchRoundWinAmount` / `matchRoundLoseAmount` **含**加赛局，
   `matchRoundEqAmount` **不含**加赛平局，因此 `mw − ml` 不等于官方 `matchRoundWinAmountDiff`
   （63 场时点有 5 支队差 1~2，见上一节的对照）。脚本因此一律**从逐局原始数据重算**，
   只把官方用作排名顺序与对账；真正用于排名的 `matchRoundWinAmountDiff` / `matchRoundEqRecord`
   与「仅第 1–3 局」口径逐位一致，可直接比对。
4. Liquipedia 更新滞后：最近几场常常只有对阵、没有逐局地图/比分。
5. `stats.txt` 的 BO1–3 是**样本均值**：某队某局只打了 5、6 个半场，波动很大，越到赛季末越稳。得失比是小样本比值，分母小的列（如只打过 5 个半场）会被单个 5:0 拉得很极端，看趋势而不是绝对值。
   加赛（第 4 局）不进 BO 列，只在「总场均」里体现。
6. ~~模型的排名第三键「平局记录」方向与官方排名口径可能不同~~ —— **已解决（2026-11-15）**。
   此前对不上是因为加赛局被错误计入净胜局/平局记录；改成「仅第 1–3 局」后，
   模型的排名键 `-胜场*10000 - 净胜局*100 - 平局记录` 在 63 场时点**完全复现官网排名顺序**（10/10 逐位一致，
   含 Gr 3 vs WBG 3 靠平局记录 −7 / 5、MRC 1 vs DOU5 1 靠平局记录 5 / 3 这两处平局）。
