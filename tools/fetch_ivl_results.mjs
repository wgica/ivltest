#!/usr/bin/env node
/**
 * fetch_ivl_results.mjs — IVL（第五人格职业联赛）赛程 / 赛果 自动抓取工具
 * ---------------------------------------------------------------------------
 * 数据源（官方，权威且实时）：
 *   1) 赛季列表   https://ivl.163.com/saichenlist.html          (HTML, 提取 competition uuid)
 *   2) 赛程+赛果  https://comp-sync.webapp.163.com/h55_schedule_result/free_convey?competition_uuid=<uuid>
 *   3) 战队积分榜 https://comp-sync.webapp.163.com/h55_team_ranking/free_convey?competition_uuid=<uuid>
 * 备用/增强数据源（Liquipedia，含地图名 / BP / VOD，更新略慢）：
 *      https://liquipedia.net/identityv/api.php  ->  IVL/<year>/<Autumn|Summer>/Regular Season
 *
 * 用法：
 *   node tools/fetch_ivl_results.mjs                       # 自动识别当前赛季，写 data/ivl_<season>_*.{json,md}
 *   node tools/fetch_ivl_results.mjs --stdout              # 同时把报告打印到终端
 *   node tools/fetch_ivl_results.mjs --season 2026-秋季赛   # 指定赛季（也支持直接给 competition uuid）
 *   node tools/fetch_ivl_results.mjs --liquipedia          # 用 Liquipedia 补充每局地图名与 VOD
 *   node tools/fetch_ivl_results.mjs --stage 常规赛         # 只看某一阶段
 *   node tools/fetch_ivl_results.mjs --update-project-data  # 顺便刷新 data/now_score.json 与 data/remaining_matches.txt
 *                                                          #（喂给 ivlsim；旧文件自动备份成 .bak）
 *
 * 无第三方依赖，Node >= 18（内置 fetch）。
 */

import { readFileSync, writeFileSync, existsSync, mkdirSync } from 'node:fs';
import { resolve, join, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';

const __dirname = dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = resolve(__dirname, '..');

const SITE_BASE = 'https://ivl.163.com';
const OFFICIAL_BASE = 'https://comp-sync.webapp.163.com';
const LIQUIPEDIA_API = 'https://liquipedia.net/identityv/api.php';
const UA_OFFICIAL = 'Mozilla/5.0 (compatible; ivltest-fetch/1.0)';
const UA_LIQUIPEDIA = 'ivltest-fetch/1.0 (personal research; contact: local user)';

/* ------------------------------------------------------------------ *
 * 战队名归一化：官网 teamID -> 本项目（data/stats.txt）使用的队名
 * ------------------------------------------------------------------ */
const TEAM_ID_TO_SHORT = {
  1002: 'MRC',
  1003: 'FPX.ZQ',
  1004: 'DOU5',
  1005: 'GG',
  1007: 'WBG',
  1009: 'Wolves',
  1010: 'Gr',
  247058: 'ACT',
  522067: 'TE',
  554156: 'ASC',
};

/** 别名 -> 规范队名（官网写法 + Liquipedia 写法 + 历史队名） */
const TEAM_ALIASES = {
  Gr: ['GR', 'Gr', 'gr', 'GR Esports', 'GR电子竞技俱乐部'],
  ACT: ['ACT', 'ACT电子竞技俱乐部', 'Action Culture Technology', 'CPG'],
  'FPX.ZQ': ['FPX.ZQ', 'ZQ', '朱雀电子竞技俱乐部', 'Funplus Phoenix Zhuque', 'JHS'],
  WBG: ['WBG', '北京WBG', 'Weibo', 'Weibo Gaming', '微博电子竞技俱乐部第五人格分部', '北京微博'],
  GG: ['GG', '成都GG', 'Good Game', '成都积极电子竞技俱乐部', 'GoodGame'],
  MRC: ['MRC', 'Miracle', 'Miracle Crown', '奇迹电子竞技俱乐部'],
  Wolves: ['Wolves', 'Wolves Esports', '成都Wolves', '狼队电子竞技俱乐部', '成都狼队'],
  DOU5: ['DOU5', 'DOU5电子竞技俱乐部'],
  ASC: ['ASC', 'Ascent Esports', 'Action Culture Tech', 'GW', 'gw'],
  TE: ['TE', 'Trace Esports', 'TE电子竞技俱乐部'],
};
const DEFAULT_TEAMS = ['Gr', 'ACT', 'FPX.ZQ', 'WBG', 'GG', 'MRC', 'Wolves', 'DOU5', 'ASC', 'TE'];

/** 反查表：把任何已知写法映射到规范队名 */
const ALIAS_LOOKUP = new Map();
for (const [canon, list] of Object.entries(TEAM_ALIASES)) {
  ALIAS_LOOKUP.set(canon.toLowerCase(), canon);
  for (const a of list) ALIAS_LOOKUP.set(a.toLowerCase(), canon);
}

/* ------------------------------------------------------------------ *
 * 工具函数
 * ------------------------------------------------------------------ */
function parseArgs(argv) {
  const out = { _: [] };
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    if (a.startsWith('--')) {
      const key = a.slice(2);
      const next = argv[i + 1];
      if (next !== undefined && !next.startsWith('--')) { out[key] = next; i++; }
      else out[key] = true;
    } else out._.push(a);
  }
  return out;
}

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

async function httpText(url, { headers = {}, retries = 3, label = url } = {}) {
  let lastErr;
  for (let attempt = 1; attempt <= retries; attempt++) {
    try {
      const res = await fetch(url, { headers: { 'User-Agent': UA_OFFICIAL, Accept: '*/*', ...headers } });
      const text = await res.text();
      if (!res.ok) throw new Error('HTTP ' + res.status);
      return text;
    } catch (e) {
      lastErr = e;
      if (attempt < retries) await sleep(1200 * attempt);
    }
  }
  throw new Error('请求失败 ' + label + ' : ' + (lastErr && lastErr.message));
}

async function httpJson(url, opts) {
  const text = await httpText(url, opts);
  try { return JSON.parse(text); }
  catch {
    const m = text.match(/^[^({]*\(([\s\S]*)\)\s*;?\s*$/);
    if (m) return JSON.parse(m[1]);
    throw new Error('返回不是合法 JSON: ' + url);
  }
}

function pad(n) { return String(n).padStart(2, '0'); }

/** Liquipedia 队名兜底：去掉 Esports / Gaming 等后缀再查一次 */
function lookupAlias(raw) {
  if (!raw) return null;
  const s = String(raw).trim().toLowerCase();
  if (ALIAS_LOOKUP.has(s)) return ALIAS_LOOKUP.get(s);
  const stripped = s.replace(/\s*(esports|gaming|esport|team)$/i, '').trim();
  if (ALIAS_LOOKUP.has(stripped)) return ALIAS_LOOKUP.get(stripped);
  return null;
}

/** 规范队名：优先 teamID 映射，其次别名表，最后原名 */
function canonTeam({ id, abbr, nameEng, name }) {
  if (id != null && TEAM_ID_TO_SHORT[id]) return TEAM_ID_TO_SHORT[id];
  for (const cand of [abbr, nameEng, name]) {
    if (!cand) continue;
    const hit = ALIAS_LOOKUP.get(String(cand).trim().toLowerCase());
    if (hit) return hit;
  }
  return abbr || nameEng || name || 'UNKNOWN';
}

/* ------------------------------------------------------------------ *
 * 1. 赛季发现
 * ------------------------------------------------------------------ */
async function listSeasons() {
  const html = await httpText(SITE_BASE + '/saichenlist.html', { label: 'saichenlist.html' });
  const seasons = [];
  const re = /<li[^>]*data-uuid=["']([^"']+)["'][^>]*>([\s\S]*?)<\/li>/g;
  let m;
  while ((m = re.exec(html))) {
    const uuid = m[1];
    const title = m[2].replace(/<[^>]+>/g, '').trim();
    if (!title) continue;
    seasons.push({ uuid, title, isSeason: /^\d{4}IVL[秋夏]季赛$/.test(title) });
  }
  return seasons;
}

function seasonSlug(title) {
  const m = title.match(/^(\d{4})IVL(秋季|夏季)赛$/);
  if (!m) return title.replace(/[^\w\u4e00-\u9fa5-]+/g, '_');
  return m[1] + '-' + (m[2] === '秋季' ? 'autumn' : 'summer');
}

async function resolveSeason(args) {
  const seasons = await listSeasons();
  const wanted = typeof args.season === 'string' ? args.season.trim() : null;
  if (args.competition && typeof args.competition === 'string') {
    const hit = seasons.find((s) => s.uuid === args.competition);
    return { uuid: args.competition, title: hit ? hit.title : 'competition ' + args.competition, seasons };
  }
  if (!wanted || wanted === 'current' || wanted === '最新') {
    const first = seasons[0];
    const named = seasons.find((s) => s.isSeason && s.uuid === first.uuid) || seasons.find((s) => s.isSeason);
    if (!first) throw new Error('未能从官网赛程页解析出任何赛季');
    return { uuid: first.uuid, title: named ? named.title : first.title, seasons };
  }
  // 归一成 "<年份>-<autumn|summer>"，兼容 2026-秋季赛 / 2026autumn / 2026/秋季 等写法
  const seasonKey = (s) => {
    const y = (String(s).match(/\d{4}/) || [])[0];
    const season = /秋|autumn|fall/i.test(String(s)) ? 'autumn'
      : /夏|summer|spring/i.test(String(s)) ? 'summer' : null;
    return y && season ? y + '-' + season : null;
  };
  const key = seasonKey(wanted);
  const hit = seasons.find((s) => s.uuid === wanted)
    || (key && seasons.find((s) => seasonKey(s.title) === key))
    || seasons.find((s) => String(s.title).includes(wanted));
  if (!hit) throw new Error('未找到赛季：' + wanted + '；可用：' + seasons.map((s) => s.title).join('、'));
  return { uuid: hit.uuid, title: hit.title, seasons };
}

/* ------------------------------------------------------------------ *
 * 2. 官方数据抓取
 * ------------------------------------------------------------------ */
async function fetchSchedule(uuid) {
  const url = OFFICIAL_BASE + '/h55_schedule_result/free_convey?competition_uuid=' + encodeURIComponent(uuid);
  const j = await httpJson(url, { headers: { Referer: SITE_BASE + '/' }, label: 'h55_schedule_result' });
  const list = j && j.data && Array.isArray(j.data.data) ? j.data.data : null;
  if (!list) throw new Error('赛程接口返回结构异常: ' + JSON.stringify(j).slice(0, 200));
  return list;
}

async function fetchStandings(uuid) {
  const urls = [
    OFFICIAL_BASE + '/h55_team_ranking/free_convey?competition_uuid=' + encodeURIComponent(uuid),
    OFFICIAL_BASE + '/h55_ivl2020_team_result/free_convey?competitionUUID=' + encodeURIComponent(uuid),
  ];
  for (const url of urls) {
    try {
      const j = await httpJson(url, { headers: { Referer: SITE_BASE + '/' }, label: 'h55_team_ranking' });
      const list = j && j.data && Array.isArray(j.data.data) ? j.data.data : null;
      if (list && list.length) return list;
    } catch { /* 试下一个 */ }
  }
  return [];
}

/* ------------------------------------------------------------------ *
 * 3. 结构化
 * ------------------------------------------------------------------ */
const STATUS_TEXT = { 0: '未开始', 1: '进行中', 2: '已结束' };

function buildMatches(raw, { stageFilter } = {}) {
  const stringToId = new Map();
  const learn = (id, ...names) => { for (const n of names) if (n) stringToId.set(String(n).trim().toLowerCase(), id); };
  for (const m of raw) {
    learn(m.teamAID, m.teamAAbbr, m.teamANameEng, m.teamAName);
    learn(m.teamBID, m.teamBAbbr, m.teamBNameEng, m.teamBName);
  }

  const matches = [];
  for (const m of raw) {
    const stage = m.competitionStageName || '';
    if (stageFilter && stage !== stageFilter) continue;

    const teamA = canonTeam({ id: m.teamAID, abbr: m.teamAAbbr, nameEng: m.teamANameEng, name: m.teamAName });
    const teamB = canonTeam({ id: m.teamBID, abbr: m.teamBAbbr, nameEng: m.teamBNameEng, name: m.teamBName });
    const status = Number(m.scheduleStatus);

    const rounds = new Map();
    for (const e of m.scheduleMatchList || []) {
      const roundNo = Number(e.matchRound);
      if (!rounds.has(roundNo)) rounds.set(roundNo, []);
      const id1 = stringToId.get(String(e.camp1Abbr || '').trim().toLowerCase());
      const camp1IsA = id1 != null ? id1 === m.teamAID : e.camp1Abbr === m.teamAAbbr;
      rounds.get(roundNo).push({
        half: Number(e.matchAmount) || (rounds.get(roundNo).length + 1),
        startTime: e.startTime || null,
        // camp1 恒为监管者阵营、camp2 恒为求生者阵营（详见 tools/README.md）
        // hunter 记录本半场是哪一方在打监管者：'A' | 'B'
        hunter: camp1IsA ? 'A' : 'B',
        a: camp1IsA ? e.camp1Point : e.camp2Point,
        b: camp1IsA ? e.camp2Point : e.camp1Point,
      });
    }

    const maps = [...rounds.entries()]
      .sort((x, y) => x[0] - y[0])
      .map(([no, halves]) => {
        halves.sort((x, y) => x.half - y.half);
        const a = halves.reduce((s, h) => s + (h.a || 0), 0);
        const b = halves.reduce((s, h) => s + (h.b || 0), 0);
        return { no, a, b, halves, overtime: no >= 4, winner: a === b ? 'draw' : a > b ? 'A' : 'B' };
      });

    const aPoints = maps.reduce((s, mp) => s + mp.a, 0);
    const bPoints = maps.reduce((s, mp) => s + mp.b, 0);
    const aMapWins = maps.filter((mp) => mp.winner === 'A').length;
    const bMapWins = maps.filter((mp) => mp.winner === 'B').length;
    const draws = maps.filter((mp) => mp.winner === 'draw').length;

    let winner = null;
    if (status === 2) {
      if (m.winTeamID === m.teamAID) winner = teamA;
      else if (m.winTeamID === m.teamBID) winner = teamB;
    }
    let derived = null;
    if (status === 2) {
      if (aMapWins !== bMapWins) derived = aMapWins > bMapWins ? teamA : teamB;
      else if (aPoints !== bPoints) derived = aPoints > bPoints ? teamA : teamB;
    }
    // winnerNote: ok=比分与官方一致 / tiebreak=比分完全打平、由官方判定 / disagree=两者矛盾 / none=官方无胜者
    let winnerNote = null;
    if (status === 2) {
      if (!winner) winnerNote = 'none';
      else if (derived == null) winnerNote = 'tiebreak';
      else if (winner !== derived) winnerNote = 'disagree';
      else winnerNote = 'ok';
    }

    matches.push({
      id: m.scheduleID,
      uuid: m.scheduleUUID,
      stage,
      stageId: m.competitionStageID,
      datetime: m.scheduleStartDatetime,
      date: (m.scheduleStartDatetime || '').slice(0, 10),
      time: (m.scheduleStartDatetime || '').slice(11, 16),
      status,
      statusText: STATUS_TEXT[status] || String(status),
      teamA, teamB,
      teamAId: m.teamAID,
      teamBId: m.teamBID,
      finished: status === 2,
      maps,
      mapCount: maps.length,
      mapWins: { a: aMapWins, b: bMapWins },
      draws,
      points: { a: aPoints, b: bPoints },
      winner,
      winnerDerived: derived,
      winnerNote,
      winnerAgrees: winner == null || derived == null ? null : winner === derived,
      result: m.teamAWinAmount == null ? null : { a: m.teamAWinAmount, b: m.teamBWinAmount, draws: m.teamEqAmount },
    });
  }

  matches.sort((x, y) => String(x.datetime).localeCompare(String(y.datetime)) || x.id - y.id);
  matches.forEach((m, i) => { m.no = i + 1; });
  return matches;
}

function computeStandings(matches, teams) {
  const t = new Map(teams.map((name) => [name, { team: name, played: 0, win: 0, lose: 0, overtime: 0, mapWin: 0, mapLose: 0, mapDraw: 0, nw: 0, dc: 0, points: 0, pointsAgainst: 0 }]));
  for (const m of matches) {
    if (!m.finished) continue;
    const A = t.get(m.teamA), B = t.get(m.teamB);
    if (!A || !B) continue;
    A.played++; B.played++;
    if (m.winner === m.teamA) { A.win++; B.lose++; }
    else if (m.winner === m.teamB) { B.win++; A.lose++; }
    A.mapWin += m.mapWins.a; A.mapLose += m.mapWins.b; A.mapDraw += m.draws;
    B.mapWin += m.mapWins.b; B.mapLose += m.mapWins.a; B.mapDraw += m.draws;
    // 排名用净胜数 / 平局记录：只数第 1-3 局（加赛局不计），与官网积分榜一致
    let aW = 0, bW = 0, dr = 0, ot = 0;
    for (const mp of m.maps) {
      if (mp.overtime) { ot++; continue; }
      if (mp.winner === 'A') aW++;
      else if (mp.winner === 'B') bW++;
      else dr++;
    }
    const aWon = m.winner === m.teamA;
    A.overtime += ot; B.overtime += ot;
    A.nw += aW - bW; B.nw -= aW - bW;
    A.dc += aWon ? -dr : dr; B.dc -= aWon ? -dr : dr;
    A.points += m.points.a; A.pointsAgainst += m.points.b;
    B.points += m.points.b; B.pointsAgainst += m.points.a;
  }
  return [...t.values()];
}

async function mergeOfficialStandings(uuid, computed, teams) {
  let official = [];
  try { official = await fetchStandings(uuid); } catch { official = []; }
  const byTeam = new Map();
  for (const c of computed) byTeam.set(c.team, { ...c, rank: null, official: null });
  for (const o of official) {
    const name = canonTeam({ id: o.teamID, abbr: o.teamAbbr, nameEng: o.teamNameEng, name: o.teamName });
    const row = byTeam.get(name);
    if (!row) continue;
    row.rank = o.rank != null ? o.rank : null;
    row.official = {
      played: o.scheduleAmount, win: o.scheduleWinAmount, lose: o.scheduleLoseAmount,
      mapWin: o.matchRoundWinAmount, mapLose: o.matchRoundLoseAmount, mapDraw: o.matchRoundEqAmount,
      winRate: o.scheduleWinRate, rounds: o.matchRoundAmount, pointsSum: o.pointSum != null ? o.pointSum : null,
      mapWinDiff: o.matchRoundWinAmountDiff, eqRecord: o.matchRoundEqRecord, overtime: o.scheduleOvertimeAmount,
    };
  }
  const rows = [...byTeam.values()];
  rows.sort((a, b) => {
    if (a.rank && b.rank) return a.rank - b.rank;
    if (a.rank) return -1;
    if (b.rank) return 1;
    return b.win - a.win || (b.mapWin - b.mapLose) - (a.mapWin - a.mapLose) || b.points - a.points;
  });
  return rows;
}

/* ------------------------------------------------------------------ *
 * 4. Liquipedia 补充（地图名 / VOD）
 * ------------------------------------------------------------------ */
function liquipediaPageTitle(seasonTitle) {
  const m = seasonTitle.match(/^(\d{4})IVL(秋季|夏季)赛$/);
  if (!m) return null;
  return 'IVL/' + m[1] + '/' + (m[2] === '秋季' ? 'Autumn' : 'Summer') + '/Regular Season';
}

async function fetchLiquipediaMatches(pageTitle) {
  const url = LIQUIPEDIA_API + '?action=query&prop=revisions&rvprop=content&rvslots=main&format=json&titles=' + encodeURIComponent(pageTitle);
  const j = await httpJson(url, { headers: { 'User-Agent': UA_LIQUIPEDIA }, label: 'liquipedia api' });
  const pages = j && j.query && j.query.pages;
  if (!pages) return null;
  const page = Object.values(pages)[0];
  const wt = page && page.revisions && page.revisions[0] && page.revisions[0].slots
    && page.revisions[0].slots.main && page.revisions[0].slots.main['*'];
  if (!wt) return null;

  // 注意：外层是 {{Matchlist，不能把它的前缀当成 {{Match；
  // 用正则找出所有真正的 {{Match 起始位置，再做括号配对取出整块。
  const blocks = [];
  const startRe = /{{Match(?![A-Za-z])/g;
  let sm;
  while ((sm = startRe.exec(wt))) {
    const s = sm.index;
    let depth = 0, i = s;
    for (; i < wt.length; i++) {
      if (wt.startsWith('{{', i)) { depth++; i++; }
      else if (wt.startsWith('}}', i)) { depth--; i++; if (depth === 0) break; }
    }
    blocks.push(wt.slice(s, i + 1));
    startRe.lastIndex = i + 1;
  }

  const MONTHS = { January: '01', February: '02', March: '03', April: '04', May: '05', June: '06', July: '07', August: '08', September: '09', October: '10', November: '11', December: '12' };
  const out = new Map();
  for (const b of blocks) {
    const dm = b.match(/\|date=([A-Za-z]+) (\d+), (\d{4}) - (\d{1,2}):(\d{2})/);
    const o1 = b.match(/\|opponent1=\{\{TeamOpponent\|([^}|]+)/);
    const o2 = b.match(/\|opponent2=\{\{TeamOpponent\|([^}|]+)/);
    if (!dm || !o1 || !o2) continue;
    const key = dm[3] + '-' + MONTHS[dm[1]] + '-' + pad(dm[2]) + ' ' + pad(dm[4]) + ':' + dm[5];
    const A = lookupAlias(o1[1]), B = lookupAlias(o2[1]);
    const maps = [...b.matchAll(/\{\{Map\|map=([^|]+)\|vod=([^|\s}]+)/g)].map((mm) => ({ name: mm[1].trim(), vod: mm[2] }));
    out.set(key, { teamA: A || o1[1].trim(), teamB: B || o2[1].trim(), maps });
  }
  return out;
}

function enrichWithLiquipedia(matches, lp) {
  let hit = 0;
  for (const m of matches) {
    const e = lp.get(m.datetime);
    if (!e) continue;
    // Liquipedia 的主客顺序不一定和官网一致，只要两队是同一对即可（地图按局序对齐）
    if (e.teamA && e.teamB && !(new Set([e.teamA, e.teamB]).has(m.teamA) && new Set([e.teamA, e.teamB]).has(m.teamB))) continue;
    hit++;
    m.liquipedia = { maps: e.maps.map((x) => x.name), vod: e.maps[0] ? e.maps[0].vod : null };
    m.maps.forEach((mp, i) => { if (e.maps[i]) mp.mapName = e.maps[i].name; });
  }
  return hit;
}

/* ------------------------------------------------------------------ *
 * 5. 输出
 * ------------------------------------------------------------------ */
function scoreLine(m) {
  const base = m.mapWins.a + ':' + m.mapWins.b;
  return m.draws ? base + '（' + m.draws + '平）' : base;
}

function matchTitle(m) {
  const w = m.winner ? '，' + m.winner + ' 胜' : '';
  return m.datetime + '  ' + m.teamA + ' vs ' + m.teamB + (m.finished ? '（总分 ' + m.points.a + ':' + m.points.b + w + '）' : '');
}

function renderMarkdown(data) {
  const L = [];
  const { meta, standings, matches } = data;
  const played = matches.filter((m) => m.finished);
  const upcoming = matches.filter((m) => !m.finished);

  L.push('# ' + meta.seasonTitle + ' 赛程与赛果');
  L.push('');
  L.push('- 数据来源：第五人格赛事官网 ivl.163.com（数据接口 comp-sync.webapp.163.com）');
  L.push('- 抓取时间：' + meta.fetchedAt + '（北京时间）');
  L.push('- 赛季标识：' + meta.uuid);
  L.push('- 比赛阶段：' + meta.stages.join('、') + '；已排定区间：' + meta.stageRange);
  L.push('- 进度：已结束 **' + played.length + '** 场 / 已排定 **' + matches.length + '** 场' +
    (meta.pendingNote ? '（' + meta.pendingNote + '）' : ''));
  L.push('');
  if (meta.warnings && meta.warnings.length) {
    L.push('> 注意：' + meta.warnings.join('；'));
    L.push('');
  }

  L.push('## 一、当前积分榜');
  L.push('');
  L.push('| 排名 | 战队 | 场次 | 胜-负 | 净胜数 | 平局记录 | 局分（胜-平-负，含加赛） | 总得分 | 总失分 |');
  L.push('| ---: | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |');
  for (const s of standings) {
    L.push('| ' + (s.rank == null ? '-' : s.rank) + ' | ' + s.team + ' | ' + s.played + ' | ' + s.win + '-' + s.lose +
      ' | ' + s.nw + ' | ' + s.dc + ' | ' + s.mapWin + '-' + s.mapDraw + '-' + s.mapLose +
      ' | ' + s.points + ' | ' + s.pointsAgainst + ' |');
  }
  L.push('');
  L.push('排名键：胜场 → 净胜数 → 平局记录。净胜数与平局记录**只统计第 1-3 局**，加赛局（第 4 局）不计，与官网积分榜口径一致；局分列含加赛局，仅供参照。');
  L.push('');

  L.push('## 二、已结束比赛（按时间顺序，含详细比分）');
  L.push('');
  L.push('局分 = 每局（含上下半场）的胜负；总分 = 各局得分之和（求生者逃脱分 + 监管者淘汰分）。');
  L.push('');
  L.push('| # | 日期 | 时间 | 对阵 | 局分 | 总分 | 胜者 |');
  L.push('| ---: | :--- | :--- | :--- | ---: | ---: | :--- |');
  for (const m of played) {
    L.push('| ' + m.no + ' | ' + m.date + ' | ' + m.time + ' | ' + m.teamA + ' vs ' + m.teamB +
      ' | ' + scoreLine(m) + ' | ' + m.points.a + ':' + m.points.b + ' | ' + (m.winner || '-') +
      (m.winnerNote === 'tiebreak' ? '（比分打平，官方判定）' : m.winnerNote === 'disagree' ? '（官方判定）' : '') + ' |');
  }
  L.push('');

  L.push('## 三、已排定、尚未进行的赛程（按时间顺序）');
  L.push('');
  if (!upcoming.length) L.push('（无）');
  else {
    L.push('| # | 日期 | 时间 | 对阵 | 状态 |');
    L.push('| ---: | :--- | :--- | :--- | :--- |');
    for (const m of upcoming) L.push('| ' + m.no + ' | ' + m.date + ' | ' + m.time + ' | ' + m.teamA + ' vs ' + m.teamB + ' | ' + m.statusText + ' |');
  }
  L.push('');

  L.push('## 四、逐局详细比分');
  L.push('');
  L.push('每一局都分上、下半场：**同队先打监管者，另一个半场换边打求生者**（局内必然换边）。');
  L.push('哪个队先打监管者，由本局拥有选边权的一方决定（第 1、3 局乙队选，第 2 局甲队选，加赛局甲队选）——');
  L.push('所以下表按半场列出「监管方 / 求生方」，而不是只给 A/B 的分数。');
  L.push('');
  L.push('> 官方的半场得分口径（规则 9.1）：求生者逃脱 0/1/2/3/4 人 → 求生者方 0/1/2/3/5 分、监管者方 5/3/2/1/0 分；');
  L.push('> 逃生人数 + 淘汰人数恒为 4，所以**每半场双方得分之和只可能是 4 或 5**（5:0 = 四跑或四杀）。');
  L.push('');
  for (const m of played) {
    L.push('### ' + m.no + '. ' + matchTitle(m));
    L.push('');
    L.push('| 局 | 地图 | 半场 | 监管方 | 求生方 | 监管得分 | 求生得分 | ' + m.teamA + ' 得分 | ' + m.teamB + ' 得分 | 本局胜者 |');
    L.push('| ---: | :--- | :--- | :--- | :--- | ---: | ---: | ---: | ---: | :--- |');
    for (const mp of m.maps) {
      const w = mp.winner === 'draw' ? '平局' : (mp.winner === 'A' ? m.teamA : m.teamB);
      const halves = mp.halves && mp.halves.length ? mp.halves : [{ half: 1, a: 0, b: 0 }];
      halves.forEach((h, idx) => {
        // 兜底：老数据没有 hunter 字段时按 camp1 = 监管者 的规则推不出来，就标 '-'
        const hunterTeam = h.hunter === 'A' ? m.teamA : h.hunter === 'B' ? m.teamB : '-';
        const survTeam = h.hunter === 'A' ? m.teamB : h.hunter === 'B' ? m.teamA : '-';
        const huntScore = h.hunter === 'A' ? h.a : h.hunter === 'B' ? h.b : '-';
        const survScore = h.hunter === 'A' ? h.b : h.hunter === 'B' ? h.a : '-';
        L.push('| ' + (idx === 0 ? mp.no : '') + ' | ' + (idx === 0 ? (mp.mapName || '-') : '') +
          ' | 第' + (idx + 1) + '半场 | ' + hunterTeam + ' | ' + survTeam + ' | ' + huntScore + ' | ' + survScore +
          ' | ' + h.a + ' | ' + h.b + ' | |');
      });
      L.push('| ' + mp.no + ' | ' + (mp.mapName || '-') + ' | **本局合计** | | | | | **' + mp.a + '** | **' + mp.b + '** | ' + w + ' |');
    }
    L.push('');
    L.push('总分 **' + m.teamA + ' ' + m.points.a + ' : ' + m.points.b + ' ' + m.teamB + '**，' +
      (m.winner ? '胜者 **' + m.winner + '**' : '官方未记录胜者') +
      (m.liquipedia && m.liquipedia.vod ? '，[比赛录像](' + m.liquipedia.vod + ')' : ''));
    L.push('');
  }

  L.push('---');
  L.push('');
  L.push('由 tools/fetch_ivl_results.mjs 自动生成；重跑该脚本即可刷新。');
  L.push('');
  return L.join('\n');
}

/* ------------------------------------------------------------------ *
 * 6. 由抓取结果生成项目数据文件
 *    - data/now_score.json      每队 [胜场, 败场, 净胜局, 平局记录]
 *    - data/remaining_matches.txt 每行 "队伍1 队伍2"（其余比赛，喂给 ivlsim）
 *
 *    累加口径与模拟器完全一致（见 python/ivl_merged.py 的 one_test_numba、
 *    cpp/src/main.cpp 的 oneTest/simBo3）：
 *      胜方 +1 胜场、负方 +1 败场；
 *      净胜局 nw = 该队赢下的局数 - 输掉的局数（平局不计），**只数第 1-3 局**；
 *      平局记录：胜方 += -平局局数，负方 += +平局局数（模拟器就是这么记的，
 *                排名键为 -胜场*10000 - 净胜局*100 - 平局记录），同样只数第 1-3 局。
 *
 *    加赛局（matchRound >= 4）**不计入**净胜局与平局记录 —— 这是官网积分榜的实际口径：
 *    官方字段 matchRoundWinAmount/LoseAmount 含加赛局、matchRoundEqAmount 不含加赛平局，
 *    三个字段因此不自洽（mw+ml+md ≠ matchRoundAmount）。用于排名的
 *    matchRoundWinAmountDiff 与 matchRoundEqRecord 恰好等于「仅第 1-3 局」的
 *    胜-负 与 平局记录，10 队全部逐位吻合（2026 秋 63 场时点验证）。
 * ------------------------------------------------------------------ */
function pairKey(a, b) { return a.toLowerCase() + ' ' + b.toLowerCase(); }

function computeLedger(matches, teams) {
  const ledger = new Map();
  for (const t of teams) ledger.set(t.toLowerCase(), { team: t, key: t.toLowerCase(), win: 0, lose: 0, nw: 0, dc: 0, played: 0 });
  const used = [];
  for (const m of matches) {
    if (!m.finished) continue;
    const A = ledger.get(m.teamA.toLowerCase());
    const B = ledger.get(m.teamB.toLowerCase());
    if (!A || !B) continue;
    if (!m.winner) { used.push({ m, skipped: true }); continue; }
    used.push({ m, skipped: false });
    const aWon = m.winner === m.teamA;
    A.played++; B.played++;
    if (aWon) { A.win++; B.lose++; } else { B.win++; A.lose++; }
    // 净胜局与平局记录只数第 1-3 局（加赛局不计），与官网 diff / eqRecord 口径一致
    let aWonBo3 = 0, bWonBo3 = 0, drawsBo3 = 0;
    for (const mp of m.maps) {
      if (mp.overtime) continue;
      if (mp.winner === 'A') aWonBo3++;
      else if (mp.winner === 'B') bWonBo3++;
      else drawsBo3++;
    }
    const nw = aWonBo3 - bWonBo3;
    A.nw += nw; B.nw -= nw;
    const dcForA = aWon ? -drawsBo3 : drawsBo3;   // 胜方 -d，负方 +d
    A.dc += dcForA; B.dc -= dcForA;
  }
  return { ledger, used };
}

/** 剩余对局：已排定未开打的 + （双循环）每个已排定对阵的反向回合；已结束的不列入 */
function computeRemaining(matches, { singleRound = false } = {}) {
  const played = new Set();
  for (const m of matches) if (m.finished) played.add(pairKey(m.teamA, m.teamB));
  const emitted = new Set();
  const scheduled = [];
  const secondLeg = [];
  for (const m of matches) {
    const k = pairKey(m.teamA, m.teamB);
    if (!m.finished && !emitted.has(k)) { emitted.add(k); scheduled.push({ a: m.teamA, b: m.teamB, date: m.datetime, inferred: false }); }
  }
  if (!singleRound) {
    for (const m of matches) {
      const rk = pairKey(m.teamB, m.teamA);
      if (played.has(rk) || emitted.has(rk)) continue;
      emitted.add(rk);
      secondLeg.push({ a: m.teamB, b: m.teamA, date: m.datetime, inferred: true });
    }
  }
  return { all: scheduled.concat(secondLeg), scheduled, secondLeg, playedCount: played.size };
}

function normalizeDefault(s) {
  return String(s).replace(/\r\n/g, '\n').trim();
}

function normalizeMatches(s) {
  return String(s)
    .replace(/\r\n/g, '\n')
    .split('\n')
    .map((l) => l.trim())
    .filter((l) => l && !l.startsWith('#'))
    .join('\n');
}

function writeWithBackup(path, content, { backup = true, normalize = normalizeDefault } = {}) {
  let backedUp = false;
  try {
    if (backup && existsSync(path)) {
      const prev = readFileSync(path, 'utf8');
      if (normalize(prev) !== normalize(content)) {
        writeFileSync(path + '.bak', prev, 'utf8');
        backedUp = true;
      }
    }
  } catch { /* 备份失败不影响主流程 */ }
  writeFileSync(path, content, 'utf8');
  return backedUp;
}

function updateProjectData(data, args, outDir) {
  const { teams, matches, meta } = data;
  const { ledger, used } = computeLedger(matches, teams);
  const skipped = used.filter((u) => u.skipped).length;
  const singleRound = !!args['single-round'] || !!args['no-second-leg'];
  const remaining = computeRemaining(matches, { singleRound });
  const backup = !args['no-backup'];

  // 1) now_score.json —— 键序按 stats.txt，2 空格缩进，LF
  const scorePath = resolve(REPO_ROOT, typeof args['now-score'] === 'string' ? args['now-score'] : join(outDir, 'now_score.json'));
  const scoreObj = {};
  for (const t of teams) {
    const row = ledger.get(t.toLowerCase());
    scoreObj[t.toLowerCase()] = row ? [row.win, row.lose, row.nw, row.dc] : [0, 0, 0, 0];
  }
  const scoreJson = JSON.stringify(scoreObj, null, 2) + '\n';
  const scoreBak = writeWithBackup(scorePath, scoreJson, { backup });

  // 2) remaining_matches.txt
  const fixPath = resolve(REPO_ROOT, typeof args['fixtures'] === 'string' ? args['fixtures'] : join(outDir, 'remaining_matches.txt'));
  const head = [
    '# IVL ' + meta.seasonTitle + ' 剩余比赛（由 tools/fetch_ivl_results.mjs 自动生成，数据源 ivl.163.com）',
    '# 抓取时间：' + meta.fetchedAt + '（北京时间）；已结束的 ' + remaining.playedCount + ' 场不列入',
    '# 每行一场：队伍1 队伍2（前为主队）',
  ];
  if (!singleRound) {
    head.push('# 双循环赛制：未公布的次回合按"主客镜像"补全；官方公布后重跑本脚本会自动改成官方赛程');
  }
  head.push('');
  const body = remaining.all.map((x) => x.a.toLowerCase() + ' ' + x.b.toLowerCase());
  const fixText = head.concat(body).join('\n') + '\n';
  const fixBak = writeWithBackup(fixPath, fixText, { backup, normalize: normalizeMatches });

  // 3) 与官方积分榜交叉校验
  const checks = [];
  for (const s of data.standings) {
    const row = ledger.get(s.team.toLowerCase());
    if (!row || !s.official) continue;
    if (s.official.win != null && s.official.win !== row.win) checks.push(s.team + ' 胜场: 我方 ' + row.win + ' vs 官方 ' + s.official.win);
    if (s.official.lose != null && s.official.lose !== row.lose) checks.push(s.team + ' 败场: 我方 ' + row.lose + ' vs 官方 ' + s.official.lose);
    if (s.official.mapWinDiff != null && s.official.mapWinDiff !== row.nw) checks.push(s.team + ' 净胜局: 我方 ' + row.nw + ' vs 官方 ' + s.official.mapWinDiff);
    if (s.official.eqRecord != null && s.official.eqRecord !== row.dc) checks.push(s.team + ' 平局记录: 我方 ' + row.dc + ' vs 官方 ' + s.official.eqRecord);
  }

  const lines = [];
  lines.push('已生成项目数据文件：');
  lines.push('  ' + scorePath + (scoreBak ? '（旧文件已备份为 .bak）' : ''));
  for (const t of teams) {
    const r = ledger.get(t.toLowerCase());
    lines.push('    ' + t.padEnd(8) + ' 胜 ' + r.win + '  负 ' + r.lose + '  净胜局 ' + String(r.nw).padStart(3) + '  平局记录 ' + String(r.dc).padStart(3));
  }
  lines.push('  ' + fixPath + (fixBak ? '（旧文件已备份为 .bak）' : ''));
  lines.push('    剩余 ' + remaining.all.length + ' 场 = 已排定未开打 ' + remaining.scheduled.length +
    ' + 镜像次回合 ' + remaining.secondLeg.length + '（已结束 ' + remaining.playedCount + ' 场）');
  const tid = [...ledger.values()].reduce((s, r) => {
    s.w += r.win; s.l += r.lose; s.nw += r.nw; s.d += r.dc; return s;
  }, { w: 0, l: 0, nw: 0, d: 0 });

  const projWarnings = [];
  if (tid.w !== tid.l) projWarnings.push('总胜 ' + tid.w + ' ≠ 总败 ' + tid.l);
  if (tid.nw !== 0) projWarnings.push('净胜局合计 ' + tid.nw + '，理论应为 0');
  if (tid.d !== 0) projWarnings.push('平局记录合计 ' + tid.d + '，理论应为 0');
  if (skipped) projWarnings.push(skipped + ' 场已结束但没有胜者记录，未计入积分');
  if (checks.length) projWarnings.push('与官方积分榜不一致 —— ' + checks.join('；'));
  for (const w of projWarnings) lines.push('  警告：' + w);
  return { lines, scorePath, fixPath, remaining, ledger, warnings: projWarnings };
}

/* ------------------------------------------------------------------ *
 * main
 * ------------------------------------------------------------------ */
async function main() {
  const args = parseArgs(process.argv.slice(2));
  const outDir = resolve(REPO_ROOT, typeof args['out-dir'] === 'string' ? args['out-dir'] : 'data');
  const stageFilter = typeof args.stage === 'string' ? args.stage : null;

  const season = await resolveSeason(args);
  const raw = await fetchSchedule(season.uuid);
  const matches = buildMatches(raw, { stageFilter });

  let teams = DEFAULT_TEAMS;
  const statsPath = join(REPO_ROOT, 'data', 'stats.txt');
  if (existsSync(statsPath)) {
    const fromStats = readFileSync(statsPath, 'utf8').split(/\r?\n/)
      .map((l) => l.trim().split(/\s+/)[0]).filter(Boolean);
    if (fromStats.length >= 8) teams = fromStats;
  }
  const seen = new Set(matches.flatMap((m) => [m.teamA, m.teamB]));
  for (const t of seen) if (!teams.includes(t)) teams.push(t);

  const computed = computeStandings(matches, teams);
  const standings = await mergeOfficialStandings(season.uuid, computed, teams);

  const warnings = [];
  const dis = matches.filter((m) => m.winnerNote === 'disagree');
  if (dis.length) warnings.push(dis.length + ' 场比赛的「官方胜者」与「按局分+总分推导的胜者」不一致，请人工核对');
  const tie = matches.filter((m) => m.winnerNote === 'tiebreak');
  if (tie.length) warnings.push(tie.length + ' 场比赛（' + tie.map((m) => m.teamA + ' vs ' + m.teamB).join('、') +
    '）局分与总分完全打平，胜者取自官方的最终判定');

  const stages = [...new Set(matches.map((m) => m.stage))];
  const datetimes = matches.map((m) => m.datetime).filter(Boolean).sort();
  const stageRange = datetimes.length ? datetimes[0] + ' ~ ' + datetimes[datetimes.length - 1] : '-';

  let pendingNote = '';
  const stageEnd = raw[0] && raw[0].competitionStageEndDate;
  if (stageEnd) {
    const last = datetimes[datetimes.length - 1] || '';
    if (last && last.slice(0, 10) < stageEnd.slice(0, 10)) {
      pendingNote = '官方阶段截止 ' + stageEnd + '，其后赛程尚未公布，脚本再次运行会自动补全';
    }
  }

  const meta = {
    seasonTitle: season.title,
    uuid: season.uuid,
    fetchedAt: new Date().toLocaleString('zh-CN', { timeZone: 'Asia/Shanghai', hour12: false }),
    stages,
    stageRange,
    stageEndDate: stageEnd || null,
    played: matches.filter((m) => m.finished).length,
    scheduled: matches.length,
    pendingNote,
    warnings,
    sourceOfficial: OFFICIAL_BASE + '/h55_schedule_result/free_convey?competition_uuid=' + season.uuid,
    sourceTeams: OFFICIAL_BASE + '/h55_team_ranking/free_convey?competition_uuid=' + season.uuid,
  };

  const data = { meta, teams, standings, matches };

  // 由抓取结果直接生成项目数据文件（数据/赛程之外的副作用，需显式开启）
  let projectInfo = null;
  if (args['update-project-data'] || args.project) {
    projectInfo = updateProjectData(data, args, outDir);
    for (const w of projectInfo.warnings || []) if (!warnings.includes(w)) warnings.push(w);
  }

  if (args.liquipedia) {
    const page = liquipediaPageTitle(season.title);
    if (page) {
      try {
        const lp = await fetchLiquipediaMatches(page);
        if (lp) {
          const n = enrichWithLiquipedia(matches, lp);
          meta.liquipedia = { page, matched: n, total: matches.length };
        }
      } catch (e) { warnings.push('Liquipedia 补充失败：' + e.message); }
    } else warnings.push('无法由赛季名推出 Liquipedia 页面名，跳过补充');
  }

  const slug = seasonSlug(season.title);
  mkdirSync(outDir, { recursive: true });
  const jsonPath = join(outDir, 'ivl_' + slug + '_matches.json');
  const mdPath = join(outDir, 'ivl_' + slug + '_schedule.md');
  const md = renderMarkdown(data);
  writeFileSync(mdPath, md, 'utf8');
  writeFileSync(jsonPath, JSON.stringify(data, null, 2) + '\n', 'utf8');

  if (args['emit-remaining'] && typeof args['emit-remaining'] === 'string') {
    const lines = ['# IVL ' + season.title + ' 剩余比赛（自动生成）', '# 每行一场：队伍1 队伍2（前为主队）', ''];
    for (const m of matches.filter((x) => !x.finished)) lines.push(m.teamA.toLowerCase() + ' ' + m.teamB.toLowerCase());
    writeFileSync(resolve(REPO_ROOT, args['emit-remaining']), lines.join('\n') + '\n', 'utf8');
  }

  const summary = [
    '赛季: ' + season.title + '  (' + season.uuid + ')',
    '阶段: ' + stages.join('/') + '  区间: ' + stageRange,
    '已结束: ' + meta.played + ' 场   已排定: ' + meta.scheduled + ' 场',
    '输出: ' + jsonPath,
    '      ' + mdPath,
  ].join('\n');
  process.stdout.write(summary + '\n');
  if (projectInfo) process.stdout.write(projectInfo.lines.join('\n') + '\n');
  if (warnings.length) process.stdout.write('警告: ' + warnings.join('；') + '\n');
  if (args.stdout) process.stdout.write('\n' + md + '\n');
}

main().catch((e) => {
  console.error('[fetch_ivl_results] ' + (e && e.stack ? e.stack : e));
  process.exitCode = 1;
});
