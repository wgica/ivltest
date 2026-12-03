#!/usr/bin/env node
/**
 * update_stats.mjs — 从官网小局数据重算 data/stats.txt（队伍实力统计）
 *
 * 为什么需要它：ivlsim / ivl_merged 的胜负概率完全由 stats.txt 的 6 个数字决定。
 * stats.txt 不跟着比赛更新，模拟出来的排名就是旧的。
 *
 * ---------------------------------------------------------------------------
 * 一、stats.txt 的 12 列（每行：队名 + 12 个 Tab 分隔的两位小数）
 *
 *   [0] 求生者 BO1 场均    [1] 求生者 BO2 场均    [2] 求生者 BO3 场均
 *   [3] 求生者总场均
 *   [4] 监管者 BO1 场均    [5] 监管者 BO2 场均    [6] 监管者 BO3 场均
 *   [7] 监管者总场均
 *   [8] BO1 双边场均 (=(求生BO1+监管BO1)/2)
 *   [9] BO2 双边场均
 *  [10] BO3 双边场均
 *  [11] 总场均 = 该队所有半场（人+屠）得分总和 / 半场数
 *
 * 每行实际是 **队名 + 24 个数字**：前 12 个是上面的场均，后 12 个是
 * 同口径的「得失比」（保留 4 位小数）。模拟器只读前 12 个里的 6 个
 * （[0][1][2][4][5][6]），后 12 列纯粹给报告的「队伍平均得分」表切换
 * 「平均分 / 得失比」视图用，老版本的 stats.txt（只有 12 个数）照样能读。
 *
 * 得失比怎么来的 —— 直接来自官方积分规则：
 *       求生者得分 = 逃脱人数（4 人 = 5 分，即 +1）
 *       监管者得分 = 淘汰人数（4 人 = 5 分，即 +1）
 * 所以某个半场里「己方得分 + 对方得分 = 4 或 5」。每支队每打一个半场，
 * 记一对 [己方阵营得分, 对方阵营得分]；某列的总得分 = 这批半场里己方分数
 * 的和，总失分 = 同一批半场里对方分数的和，比值就是这一列的得失比。
 *
 * 12 列各自的「同一批半场」：
 *   求生 BO1-3 / AVGS —— 该队打求生者的第 n 局半场（对手是对方屠夫）
 *   监管 BO1-3 / AVGH —— 该队打监管者的第 n 局半场（对手是对方求生者）
 *   G1-G3 / AVG      —— 第 n 局的两半场合起来（人屠各一半，即整局双方总分之比）
 * AVG 列也就是用户要的「总得分 / 总失分」，等于该队所有半场的得分和 ÷ 失分和。
 *
 * 模拟器只读 [0][1][2] 与 [4][5][6]（见 cpp/src/main.cpp:422 与
 * python/ivl_merged.py:92 的 [nums[0], nums[1], nums[2], nums[4], nums[5], nums[6]]），
 * 其余列是给人看的，但也一起算，保证表自洽。
 *
 * ---------------------------------------------------------------------------
 * 二、营地（求生者 / 监管者）怎么判定 —— 这是最容易搞错的地方
 *
 * 官网 scheduleMatchList 的每个元素是一个"半场"，字段只有
 * camp1Abbr/camp1Point、camp2Abbr/camp2Point，**没有明说谁是人谁是屠**。
 * 官方积分规则（2022 版规则 9.1 节 / 2025 版 7.1 节）：
 *
 *     逃脱人数  0   1   2   3   4
 *     求生者    0   1   2   3   5
 *     监管者    5   3   2   1   0
 *
 * 即「己方达成人数 + 达成 4 人时 +1」；逃脱 + 淘汰恒 = 4，
 * 所以任意半场两个比分之和只能是 4 或 5。5:0 = 四跑/四杀。
 *
 * 由这张表 + 接口实测（2026 秋 264 个半场，逐队核对官方 h55_ivl2020_team_result
 * 的 cvPointAvg / bcPointAvg / cvBattleAmount，10/10 队精确到两位小数完全相等）可确定：
 *
 *     camp1 = 监管者（屠夫）   camp1Point = 屠夫得分
 *     camp2 = 求生者（人类）   camp2Point = 人类得分
 *
 * 即同局上下半场 camp1/camp2 会互换（换边），换边后仍然是 camp1=屠夫、camp2=求生，
 * 不是 camp1=主队。别按队 ID 归位后再分角色，必须直接按 camp1/camp2 取角色分。
 *
 * 旁证：camp1 得 5 分出现 38 次、camp2 仅 3 次 —— 若 camp1 是求生者，分布应当镜像。
 *
 * ---------------------------------------------------------------------------
 * 三、口径
 *
 * - 场均 = 该队在某个角色、某个局号下的得分总和 / 该组合的半场数
 * - 加赛（matchRound 4）不计入 BO1-3 列，但计入"总场均"（与官方 cv/bcPointAvg 对齐）
 * - 某队某局号没有半场数据（2:0 结束、没打到第 3 局）时，该列回退为该队该角色的总场均，
 *   并在输出里提示
 * - 队名顺序沿用旧 stats.txt；新队追加在末尾
 *
 * ---------------------------------------------------------------------------
 * 四、用法
 *
 *   node tools/update_stats.mjs                      当前赛季，写回 data/stats.txt
 *   node tools/update_stats.mjs --season 2025-秋季赛  指定赛季
 *   node tools/update_stats.mjs --check              只比对，不写文件
 *   node tools/update_stats.mjs --dry-run            打印表格，不写文件
 *   node tools/update_stats.mjs --no-backup          不备份 *.bak
 *   node tools/update_stats.mjs --out data/stats.txt 指定输出
 */

import fs from 'node:fs';
import { resolve, join, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';

const REPO_ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const SITE_BASE = 'https://ivl.163.com';
const OFFICIAL_BASE = 'https://comp-sync.webapp.163.com';

const UA = 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126 Safari/537.36';

function parseArgs(argv) {
  const a = {};
  for (let i = 0; i < argv.length; i++) {
    const k = argv[i];
    if (!k.startsWith('--')) continue;
    const key = k.slice(2);
    const next = argv[i + 1];
    if (next && !next.startsWith('--')) { a[key] = next; i++; }
    else a[key] = true;
  }
  return a;
}

async function httpJson(url, { retries = 3, label = url } = {}) {
  let lastErr;
  for (let i = 0; i < retries; i++) {
    try {
      const r = await fetch(url, { headers: { 'User-Agent': UA, Referer: SITE_BASE + '/' } });
      if (!r.ok) throw new Error('HTTP ' + r.status);
      return await r.json();
    } catch (e) {
      lastErr = e;
      if (i < retries - 1) await new Promise((s) => setTimeout(s, 400 * (i + 1)));
    }
  }
  throw new Error(label + ' 请求失败: ' + lastErr.message);
}

/* ---------- 赛季解析（复用 ivl.163.com 的赛季列表） ---------- */
async function listSeasons() {
  const r = await fetch(SITE_BASE + '/saichenlist.html', { headers: { 'User-Agent': UA } });
  const html = await r.text();
  const out = [];
  // 赛季页里的 li 形如：<li data-uuid="xxx"><span>2026IVL秋季赛</span></li>，
  // 注意页面顶部还有一个"近期赛程"之类的 li（uuid 相同），标题不是赛季名，要过滤掉
  const re = /<li[^>]*data-uuid=["']([^"']+)["'][^>]*>([\s\S]*?)<\/li>/g;
  let m;
  while ((m = re.exec(html))) {
    const uuid = m[1];
    const title = m[2].replace(/<[^>]+>/g, '').trim();
    if (!uuid || !title) continue;
    out.push({ uuid, title, isSeason: /^\d{4}IVL[秋夏]季赛$/.test(title) });
  }
  return out;
}

async function resolveSeason(args) {
  let list = [];
  try { list = await listSeasons(); } catch { /* 离线时退回 --season/--competition */ }
  if (args.competition) {
    const hit = list.find((s) => s.uuid === args.competition);
    return { uuid: args.competition, title: hit ? hit.title : 'competition ' + args.competition };
  }
  if (args.season) {
    const want = String(args.season).trim();
    const hit = list.find((s) => s.title === want || s.uuid === want)
      || list.find((s) => String(s.title).includes(want));
    if (hit) return hit;
    throw new Error('赛季列表里没有 "' + want + '"，可选：' + list.filter((s) => s.isSeason).map((s) => s.title).join(' / '));
  }
  if (!list.length) throw new Error('无法获取赛季列表，请用 --season 或 --competition 指定');
  // 与 fetch_ivl_results.mjs 同规则：第一条的 uuid 就是当前赛季，
  // 但标题可能来自别的 li，所以标题优先取同名赛季项
  const first = list[0];
  const named = list.find((s) => s.isSeason && s.uuid === first.uuid) || list.find((s) => s.isSeason);
  return { uuid: first.uuid, title: named ? named.title : first.title };
}

/* ---------- 官方对接 ---------- */
async function fetchSchedule(uuid) {
  const url = OFFICIAL_BASE + '/h55_schedule_result/free_convey?competition_uuid=' + encodeURIComponent(uuid);
  const j = await httpJson(url, { label: 'h55_schedule_result' });
  const list = j && j.data && Array.isArray(j.data.data) ? j.data.data : null;
  if (!list) throw new Error('赛程接口返回结构异常');
  return list;
}

async function fetchTeamStats(uuid) {
  const url = OFFICIAL_BASE + '/h55_ivl2020_team_result/free_convey?competitionUUID=' + encodeURIComponent(uuid);
  const j = await httpJson(url, { label: 'h55_ivl2020_team_result' });
  const list = j && j.data && Array.isArray(j.data.data) ? j.data.data : [];
  return new Map(list.map((t) => [t.teamID, t]));
}

/* ---------- 队名：与 data/ivl_*_matches.json 保持同一套简称 ---------- */
function loadTeamNames() {
  const dir = join(REPO_ROOT, 'data');
  const files = fs.existsSync(dir)
    ? fs.readdirSync(dir).filter((f) => /^ivl_.*_matches\.json$/.test(f))
      .map((f) => ({ f, t: fs.statSync(join(dir, f)).mtimeMs }))
      .sort((x, y) => y.t - x.t)
    : [];
  const map = new Map();
  if (!files.length) return map;
  try {
    const j = JSON.parse(fs.readFileSync(join(dir, files[0].f), 'utf8'));
    for (const m of j.matches || []) {
      if (m.teamAId != null) map.set(m.teamAId, m.teamA);
      if (m.teamBId != null) map.set(m.teamBId, m.teamB);
    }
  } catch { /* 忽略：退回官方缩写 */ }
  return map;
}

/* ---------- 核心：从半场拆出每个人的求生/监管得分 ---------- */
function collect(raw, official) {
  const perTeam = new Map(); // teamId -> { name, surv: Map(round -> [pts]), hunt: Map(round -> [pts]), otherRounds: [...] }
  const unknown = new Set();
  const sums = new Map();

  const ensure = (id, abbr) => {
    if (!perTeam.has(id)) {
      perTeam.set(id, {
        id, abbr, name: abbr, surv: new Map(), hunt: new Map(), extraSurv: [], extraHunt: [], halves: 0,
        // 得失分（报告「得失比」视图用）：己方阵营得分 / 对方阵营得分
        ptsFor: 0, ptsAgainst: 0,
      });
    }
    return perTeam.get(id);
  };

  // 全局缩写 -> teamID 映射（不要在单场里判断：赛季中途改名、同缩写会漏）
  // 先灌官方队伍统计里的 teamAbbr/teamNameEng，再灌赛程里的两队缩写；
  // 有些赛季小局里会出现赛程里没有的缩写（例如 2025 秋的 ASC），靠官方那层兜底
  const abbrToId = new Map();
  for (const [id, o] of official || []) {
    for (const key of [o.teamAbbr, o.teamNameEng, o.teamName]) {
      if (key) abbrToId.set(String(key).trim().toLowerCase(), id);
    }
  }
  for (const m of raw) {
    for (const [abbr, id] of [[m.teamAAbbr, m.teamAID], [m.teamBAbbr, m.teamBID], [m.teamANameEng, m.teamAID], [m.teamBNameEng, m.teamBID]]) {
      if (abbr) abbrToId.set(String(abbr).trim().toLowerCase(), id);
    }
  }

  for (const m of raw) {
    if (Number(m.scheduleStatus) !== 2) continue; // 只统计已结束的比赛
    const idOf = (abbr) => {
      const hit = abbrToId.get(String(abbr || '').trim().toLowerCase());
      if (hit != null) return hit;
      unknown.add(abbr);
      return null;
    };
    for (const e of m.scheduleMatchList || []) {
      const round = Number(e.matchRound);
      const c1 = Number(e.camp1Point) || 0; // 监管者得分
      const c2 = Number(e.camp2Point) || 0; // 求生者得分
      sums.set(c1 + c2, (sums.get(c1 + c2) || 0) + 1);

      const huntId = idOf(e.camp1Abbr);
      const survId = idOf(e.camp2Abbr);
      // 每个半场记一对 [己方阵营得分, 对方阵营得分]：
      // 打监管者时己方 c1、对方求生者 c2；打求生者时己方 c2、对方监管者 c1。
      // 场均取 pair[0] 的均值，得失比取两列之和的比 —— 同一批半场，口径天然对齐。
      if (huntId != null) {
        const t = ensure(huntId, e.camp1Abbr);
        t.halves++;
        if (round >= 1 && round <= 3) {
          if (!t.hunt.has(round)) t.hunt.set(round, []);
          t.hunt.get(round).push([c1, c2]);
        } else t.extraHunt.push([c1, c2]);
        t.ptsFor += c1;
        t.ptsAgainst += c2;
      }
      if (survId != null) {
        const t = ensure(survId, e.camp2Abbr);
        t.halves++;
        if (round >= 1 && round <= 3) {
          if (!t.surv.has(round)) t.surv.set(round, []);
          t.surv.get(round).push([c2, c1]);
        } else t.extraSurv.push([c2, c1]);
        t.ptsFor += c2;
        t.ptsAgainst += c1;
      }
    }
  }
  return { perTeam, unknown, sums };
}

// 半场记的是 [己方, 对方] 一对，场均只取己方那一列
const mean = (a) => (a.length ? a.reduce((x, y) => x + y[0], 0) / a.length : null);
const r2 = (v) => (v == null ? null : Math.round(v * 100) / 100);

// 比值：分母为 0 时返回 null（写成 '--'，不写 Infinity）
const ratio = (a, b) => (b > 0 ? a / b : null);
// 一列的得失和：同一批半场里己方阵营的得分和 / 对方阵营的得分和
const forAgainst = (halves) => {
  let mine = 0;
  let theirs = 0;
  for (const [p, q] of halves) { mine += p; theirs += q; }
  return [mine, theirs];
};

function buildRows(raw, teamNames, official) {
  const { perTeam, unknown, sums } = collect(raw, official);
  const rows = [];
  const notes = [];

  for (const t of perTeam.values()) {
    const name = teamNames.get(t.id) || t.abbr;
    const survAll = [...(t.surv.get(1) || []), ...(t.surv.get(2) || []), ...(t.surv.get(3) || []), ...t.extraSurv];
    const huntAll = [...(t.hunt.get(1) || []), ...(t.hunt.get(2) || []), ...(t.hunt.get(3) || []), ...t.extraHunt];
    const survAvg = mean(survAll);
    const huntAvg = mean(huntAll);

    const pick = (map, round, overall, role) => {
      const arr = map.get(round) || [];
      if (!arr.length) {
        notes.push(name + ' 没有第 ' + round + ' 局的' + role + '数据，该列回退为总场均 ' + r2(overall));
        return overall;
      }
      return mean(arr);
    };

    const s = [1, 2, 3].map((r) => pick(t.surv, r, survAvg, '求生者'));
    const h = [1, 2, 3].map((r) => pick(t.hunt, r, huntAvg, '监管者'));
    const d = [0, 1, 2].map((i) => (s[i] + h[i]) / 2);

    const allPts = [...survAll, ...huntAll];
    const total = mean(allPts);

    // 每一列的「得失」：分子是己方在这批半场里的总得分，分母是对手在同一批半场里的总得分。
    // 12 列全部有独立口径，比值才有意义：
    //   求生 BO1-3 / 求生总 —— 该队打求生者的半场里，自己人拿了多少 vs 对面屠夫拿了多少
    //   监管 BO1-3 / 监管总 —— 该队打监管者的半场里，自己屠夫拿了多少 vs 对面人拿了多少
    //   双边 G1-G3 / 总平均 —— 该局/全季双方总得分之比（一局两半场相加，人屠各一半）
    const S = (r) => t.surv.get(r) || [];
    const H = (r) => t.hunt.get(r) || [];
    const both = (r) => [...S(r), ...H(r)];   // 同一局的两半场（同一批对局）
    const batches = [
      S(1), S(2), S(3), survAll,
      H(1), H(2), H(3), huntAll,
      both(1), both(2), both(3), allPts,
    ];
    const pairs = batches.map(forAgainst);
    // 场均净胜分 Δ̄ = (S - L) / N ∈ [-5, +5]，与单图胜负线性等价
    const nets = batches.map((halves, idx) => {
      if (!halves.length) return null;
      const [mine, theirs] = pairs[idx];
      return (mine - theirs) / halves.length;
    });
    // 极端局占比 e = (c0 + c4) / N（即 0:5 或 5:0 占比），用于验证恒等式 S̄ + L̄ = 4 + e
    const extremeRates = batches.map((halves) => {
      if (!halves.length) return null;
      let ext = 0;
      for (const [p, q] of halves) if (p + q === 5) ext++;
      return ext / halves.length;
    });
    const batchCounts = batches.map((halves) => halves.length);

    rows.push({
      name,
      id: t.id,
      cells: [s[0], s[1], s[2], survAvg, h[0], h[1], h[2], huntAvg, d[0], d[1], d[2], total],
      pairs,
      nets,
      extremeRates,
      batchCounts,
      survN: survAll.length,
      huntN: huntAll.length,
      survAvg,
      huntAvg,
    });
  }

  // 队名顺序：沿用旧 stats.txt
  const oldOrder = readOldOrder();
  const idx = (n) => {
    const i = oldOrder.findIndex((x) => x.toLowerCase() === n.toLowerCase());
    return i < 0 ? 9999 : i;
  };
  rows.sort((a, b) => idx(a.name) - idx(b.name) || String(a.name).localeCompare(String(b.name)));

  return { rows, notes, unknown, sums };
}

function readOldOrder() {
  const p = join(REPO_ROOT, 'data', 'stats.txt');
  if (!fs.existsSync(p)) return [];
  return fs.readFileSync(p, 'utf8').split(/\r?\n/).filter((l) => l.trim())
    .map((l) => l.split(/\t|\s+/)[0]).filter(Boolean);
}

/* ---------- 与官方统计核对（cv=求生者, bc=监管者） ---------- */
function crossCheck(rows, official) {
  const problems = [];
  for (const row of rows) {
    const o = official.get(row.id);
    if (!o) { problems.push(row.name + ' 在官方队伍统计里找不到（teamID=' + row.id + '）'); continue; }
    const cv = typeof o.cvPointAvg === 'number' ? o.cvPointAvg : null;
    const bc = typeof o.bcPointAvg === 'number' ? o.bcPointAvg : null;
    if (cv != null && Math.abs(cv - row.survAvg) > 0.011)
      problems.push(row.name + ' 求生者场均: 我方 ' + r2(row.survAvg) + ' vs 官方 ' + cv);
    if (bc != null && Math.abs(bc - row.huntAvg) > 0.011)
      problems.push(row.name + ' 监管者场均: 我方 ' + r2(row.huntAvg) + ' vs 官方 ' + bc);
    if (typeof o.cvBattleAmount === 'number' && o.cvBattleAmount !== row.survN)
      problems.push(row.name + ' 求生者半场数: 我方 ' + row.survN + ' vs 官方 ' + o.cvBattleAmount);
    if (typeof o.bcBattleAmount === 'number' && o.bcBattleAmount !== row.huntN)
      problems.push(row.name + ' 监管者半场数: 我方 ' + row.huntN + ' vs 官方 ' + o.bcBattleAmount);
  }
  return problems;
}

/* ---------- 输出 ---------- */
// 「得失比」行的格式：分子分母各两位小数，写成 12.00/9.00，保持文件仍是纯数字
// （第 2 行以 [R] 开头，ivlsim / ivl_merged / ivlscore / ivltable 只认不含 [ 的行，
//  见 cpp/src/main.cpp:414 的 stripBom+trim 与 parts.size()<8 过滤）
function renderStats(rows) {
  const fmt = (v) => (v == null ? '0.00' : Number(v).toFixed(2));
  const fmtRatio = (pair) => {
    const v = ratioOf(pair);
    return v == null ? '0.0000' : v.toFixed(4);
  };
  const fmtNet = (v) => (v == null ? '0.0000' : Number(v).toFixed(4));
  return rows
    .map((r) => r.name + '\t' + r.cells.map(fmt).join('\t') + '\t' + r.pairs.map(fmtRatio).join('\t') + '\t' + r.nets.map(fmtNet).join('\t'))
    .join('\n') + '\n';
}

// 得失比：分母为 0 时返回 null（打印成 --），不写 Infinity
const ratioOf = (pair) => {
  if (!pair) return null;
  const [mine, theirs] = pair;
  return theirs > 0 ? mine / theirs : null;
};

function renderTable(rows) {
  const head = ['队伍', '求生BO1', 'BO2', 'BO3', '场均', '监管BO1', 'BO2', 'BO3', '场均', '双边BO1', 'BO2', 'BO3', '总场均'];
  const lines = [head.map((h, i) => (i === 0 ? h.padEnd(10) : h.padStart(8))).join(' ')];
  for (const r of rows) {
    lines.push([r.name.padEnd(10), ...r.cells.map((v) => Number(v).toFixed(2).padStart(8))].join(' '));
  }
  lines.push('');
  lines.push(['得失比'.padEnd(10), ...head.slice(1).map((h) => h.padStart(8))].join(' '));
  for (const r of rows) {
    const vals = r.pairs.map((pair) => {
      const v = ratioOf(pair);
      return (v == null ? '--' : v.toFixed(2)).padStart(8);
    });
    lines.push([r.name.padEnd(10), ...vals].join(' '));
  }
  lines.push('');
  lines.push(['场均净胜分'.padEnd(8), ...head.slice(1).map((h) => h.padStart(8))].join(' '));
  for (const r of rows) {
    const vals = r.nets.map((v) => {
      if (v == null) return '--'.padStart(8);
      const s = Math.abs(v) < 0.005 ? '0.00' : (v > 0 ? '+' : '') + v.toFixed(2);
      return s.padStart(8);
    });
    lines.push([r.name.padEnd(10), ...vals].join(' '));
  }
  return lines.join('\n');
}

function writeWithBackup(path, content, backup) {
  let bak = null;
  if (backup && fs.existsSync(path)) {
    const prev = fs.readFileSync(path, 'utf8');
    if (prev.replace(/\r\n/g, '\n').trim() !== content.replace(/\r\n/g, '\n').trim()) {
      bak = path + '.bak';
      fs.copyFileSync(path, bak);
    }
  }
  fs.writeFileSync(path, content, 'utf8');
  return bak;
}

/* ---------- main ---------- */
async function main() {
  const args = parseArgs(process.argv.slice(2));
  const season = await resolveSeason(args);
  const outPath = resolve(REPO_ROOT, typeof args.out === 'string' ? args.out : join('data', 'stats.txt'));

  console.error('赛季: ' + season.title + '  (' + season.uuid + ')');
  const [raw, official] = await Promise.all([fetchSchedule(season.uuid), fetchTeamStats(season.uuid)]);
  const finished = raw.filter((m) => Number(m.scheduleStatus) === 2).length;
  console.error('已结束比赛: ' + finished + ' 场');

  const teamNames = loadTeamNames();
  const { rows, notes, unknown, sums } = buildRows(raw, teamNames, official);

  console.error('');
  console.error(renderTable(rows));
  console.error('');

  const problems = crossCheck(rows, official);

  // 半场总分自检：每个半场双方得分之和应为 4 或 5
  const oddSums = [...sums.entries()].filter(([k]) => k !== 4 && k !== 5);
  if (oddSums.length) {
    console.error('警告: 出现异常的半场总分 ' + JSON.stringify(oddSums) + '（正常应为 4 或 5）');
  }
  if (unknown.size) {
    console.error('警告: 有队伍缩写无法对上 teamID: ' + [...unknown].join(', '));
  }
  if (problems.length) {
    console.error('警告: 与官方队伍统计不一致 ——');
    for (const p of problems) console.error('  · ' + p);
  } else if (rows.length) {
    console.error('✓ 与官方队伍统计完全一致（求生者/监管者场均、半场数）');
  }
  // 得失比自检：双边列的分子应该两倍于对应的人屠单边列（整局 = 人 + 屠），
  // 且每列「得 + 失」= 4 或 5 倍半场数（官方积分规则），比值必须落在 (0, 5] 内
  const ratioProblems = [];
  for (const r of rows) {
    for (let c = 0; c < 12; ++c) {
      const [mine, theirs] = r.pairs[c];
      if (mine < 0 || theirs < 0) ratioProblems.push(r.name + ' 第 ' + (c + 1) + ' 列得失分为负');
      if (theirs > 0) {
        const v = mine / theirs;
        if (!(v > 0 && v <= 5)) ratioProblems.push(r.name + ' 第 ' + (c + 1) + ' 列得失比异常: ' + v.toFixed(4));
      }
    }
    for (const c of [8, 9, 10, 11]) {
      const pair = r.pairs[c];
      const halfPair = c === 8 ? [r.pairs[0], r.pairs[4]]
        : c === 9 ? [r.pairs[1], r.pairs[5]]
        : c === 10 ? [r.pairs[2], r.pairs[6]]
        : [r.pairs[3], r.pairs[7]];
      const sumMine = halfPair[0][0] + halfPair[1][0];
      const sumTheirs = halfPair[0][1] + halfPair[1][1];
      if (pair[0] !== sumMine || pair[1] !== sumTheirs) {
        ratioProblems.push(r.name + ' 第 ' + (c + 1) + ' 列得失和 ≠ 对应人屠两列之和');
      }
    }
  }
  if (ratioProblems.length) {
    console.error('警告: 得失比自检不通过 ——');
    for (const p of ratioProblems.slice(0, 12)) console.error('  · ' + p);
  } else if (rows.length) {
    console.error('✓ 得失比自检通过（12 列比值全在 (0,5]，双边列 = 人屠两列之和）');
  }

  // 场均净胜分自检：Δ̄ ∈ [-5, +5]，且任意非空样本满足恒等式 S̄ + L̄ = 4 + e
  const netProblems = [];
  for (const r of rows) {
    for (let c = 0; c < 12; ++c) {
      const n = r.batchCounts[c];
      if (!n) continue;
      const net = r.nets[c];
      if (!(net >= -5 - 1e-9 && net <= 5 + 1e-9)) {
        netProblems.push(r.name + ' 第 ' + (c + 1) + ' 列场均净胜分越界: ' + net.toFixed(4));
      }
      const [mine, theirs] = r.pairs[c];
      const lhs = (mine + theirs) / n;
      const rhs = 4 + r.extremeRates[c];
      if (Math.abs(lhs - rhs) > 1e-9) {
        netProblems.push(r.name + ' 第 ' + (c + 1) + ' 列不满足 S̄+L̄=4+e: ' + lhs.toFixed(4) + ' vs ' + rhs.toFixed(4));
      }
    }
  }
  if (netProblems.length) {
    console.error('警告: 场均净胜分自检不通过 ——');
    for (const p of netProblems.slice(0, 12)) console.error('  · ' + p);
  } else if (rows.length) {
    console.error('✓ 场均净胜分自检通过（12 列全在 [-5,+5]，且全部满足 S̄ + L̄ = 4 + e）');
  }

  for (const n of notes) console.error('提示: ' + n);

  if (args.check || args['dry-run']) {
    console.error(args.check ? '\n(--check: 未写文件)' : '\n(--dry-run: 未写文件)');
    if (args.check && (problems.length || oddSums.length || ratioProblems.length || netProblems.length)) process.exitCode = 1;
    return;
  }

  const text = renderStats(rows);
  const bak = writeWithBackup(outPath, text, !args['no-backup']);
  console.log('已更新 ' + outPath + (bak ? '（旧文件已备份为 ' + bak + '）' : ''));
  console.log('  ' + rows.length + ' 支队伍 × 12 列场均 + 12 列得失比 + 12 列场均净胜分；基于 ' + finished + ' 场已结束比赛（' + sums.size + ' 种半场总分）');
}

main().catch((e) => {
  console.error('错误: ' + e.message);
  process.exit(1);
});
