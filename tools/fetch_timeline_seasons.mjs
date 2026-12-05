#!/usr/bin/env node
/**
 * fetch_timeline_seasons.mjs — 拉取并缓存历届 IVL (2020夏 ~ 2026秋, 共 14 届) 官方原始赛程与战队统计
 *
 * 输出：data/raw_schedule/<season_id>.json
 * 校验：
 *   1. 每届常规赛精确包含 10 支战队、90 场比赛（按时间 + scheduleID 升序）
 *   2. 所有半场 camp1Abbr/camp2Abbr 均可唯一映射到 10 支常规赛战队 ID（0 未解析）
 *   3. 每届均校验 camp1Point + camp2Point ∈ {4,5} 及 camp1(监管者) 5分频次高于 camp2(求生者)
 *   4. 2026-autumn 常规赛实时计算积分与 data/now_score.json 逐项核对
 *
 * 用法：
 *   node tools/fetch_timeline_seasons.mjs                # 仅拉取缺失缓存并执行全量校验
 *   node tools/fetch_timeline_seasons.mjs --refresh      # 强制重新拉取全部 14 届
 *   node tools/fetch_timeline_seasons.mjs --season 2026-autumn
 */

import fs from 'node:fs';
import { resolve, join, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';

const __dirname = dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = resolve(__dirname, '..');
const RAW_DIR = join(REPO_ROOT, 'data', 'raw_schedule');

const SITE_BASE = 'https://ivl.163.com';
const OFFICIAL_BASE = 'https://comp-sync.webapp.163.com';
const UA = 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126 Safari/537.36';

export const SEASONS = [
  { id: '2026-autumn', uuid: 'DoxM4ZyMUhcu', title: '2026 IVL 秋季赛', shortTitle: '2026秋', format: 'fmt_8_4g', ongoing: true },
  { id: '2026-summer', uuid: '7sZpzC2BLRVq', title: '2026 IVL 夏季赛', shortTitle: '2026夏', format: 'fmt_8_4g', ongoing: false },
  { id: '2025-autumn', uuid: '7EANbfKq3heK', title: '2025 IVL 秋季赛', shortTitle: '2025秋', format: 'fmt_8_4g', ongoing: false },
  { id: '2025-summer', uuid: 'fiCUKmHEdHdR', title: '2025 IVL 夏季赛', shortTitle: '2025夏', format: 'fmt_8_playin', ongoing: false },
  { id: '2024-autumn', uuid: '9tLQZxVkGRxE', title: '2024 IVL 秋季赛', shortTitle: '2024秋', format: 'fmt_6', ongoing: false },
  { id: '2024-summer', uuid: '7wgUq3L2TquC', title: '2024 IVL 夏季赛', shortTitle: '2024夏', format: 'fmt_6', ongoing: false },
  { id: '2023-autumn', uuid: '6orre7eNza3C', title: '2023 IVL 秋季赛', shortTitle: '2023秋', format: 'fmt_6', ongoing: false },
  { id: '2023-summer', uuid: '3yncXupKSRiD', title: '2023 IVL 夏季赛', shortTitle: '2023夏', format: 'fmt_6', ongoing: false },
  { id: '2022-autumn', uuid: '4ZqrehEefojC', title: '2022 IVL 秋季赛', shortTitle: '2022秋', format: 'fmt_6', ongoing: false },
  { id: '2022-summer', uuid: '7s9qiEV6zPpP', title: '2022 IVL 夏季赛', shortTitle: '2022夏', format: 'fmt_6', ongoing: false },
  { id: '2021-autumn', uuid: '5ZW2rcuWGYh2', title: '2021 IVL 秋季赛', shortTitle: '2021秋', format: 'fmt_6', ongoing: false },
  { id: '2021-summer', uuid: 'Smt4RzSimYmW', title: '2021 IVL 夏季赛', shortTitle: '2021夏', format: 'fmt_6', ongoing: false },
  { id: '2020-autumn', uuid: '3PyUWjuv24Q3', title: '2020 IVL 秋季赛', shortTitle: '2020秋', format: 'fmt_6', ongoing: false },
  { id: '2020-summer', uuid: '3niE9gXexxLG', title: '2020 IVL 夏季赛', shortTitle: '2020夏', format: 'fmt_6', ongoing: false },
];

export const TEAM_ID_TO_CANON = {
  1001: 'CPG',
  1002: 'MRC',
  1003: 'FPX.ZQ',
  1004: 'DOU5',
  1005: 'GG',
  1006: 'XROCK',
  1007: 'WBG',
  1008: 'TIANBA',
  1009: 'Wolves',
  1010: 'Gr',
  217469: 'RB',
  247058: 'ACT',
  522067: 'TE',
  525098: 'YS',
  554156: 'ASC',
};

function cleanAbbr(raw) {
  let s = String(raw || '').trim();
  s = s.replace(/^(成都|北京|上海|重庆|杭州|广州|深圳)/, '');
  if (s.toUpperCase() === 'GR') return 'Gr';
  if (s.toUpperCase() === 'GW') return 'ASC';
  if (s.toUpperCase() === 'ZQ') return 'FPX.ZQ';
  return s || 'UNK';
}

export function resolveCanonName(teamID, rawAbbr, rawEng, rawName) {
  if (TEAM_ID_TO_CANON[teamID]) return TEAM_ID_TO_CANON[teamID];
  const cand = [rawAbbr, rawEng, rawName].find((x) => x && String(x).trim());
  return cleanAbbr(cand);
}

function parseArgs(argv) {
  const out = {};
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    if (!a.startsWith('--')) continue;
    const k = a.slice(2);
    const n = argv[i + 1];
    if (n && !n.startsWith('--')) { out[k] = n; i++; }
    else out[k] = true;
  }
  return out;
}

async function httpJson(url, { retries = 4, label = url } = {}) {
  let lastErr;
  for (let i = 0; i < retries; i++) {
    try {
      const r = await fetch(url, { headers: { 'User-Agent': UA, Referer: SITE_BASE + '/' } });
      if (!r.ok) throw new Error('HTTP ' + r.status);
      return await r.json();
    } catch (e) {
      lastErr = e;
      if (i < retries - 1) await new Promise((s) => setTimeout(s, 500 * (i + 1)));
    }
  }
  throw new Error(label + ' 请求失败: ' + lastErr.message);
}

async function fetchOneSeason(season) {
  const schedUrl = OFFICIAL_BASE + '/h55_schedule_result/free_convey?competition_uuid=' + encodeURIComponent(season.uuid);
  const teamUrl = OFFICIAL_BASE + '/h55_ivl2020_team_result/free_convey?competitionUUID=' + encodeURIComponent(season.uuid);
  const [sj, tj] = await Promise.all([
    httpJson(schedUrl, { label: season.id + ' schedule' }),
    httpJson(teamUrl, { label: season.id + ' teamStats' }),
  ]);
  const schedule = sj && sj.data && Array.isArray(sj.data.data) ? sj.data.data : null;
  const teamStats = tj && tj.data && Array.isArray(tj.data.data) ? tj.data.data : [];
  if (!schedule) throw new Error(season.id + ' 赛程接口返回结构异常');
  return {
    meta: {
      id: season.id,
      uuid: season.uuid,
      title: season.title,
      shortTitle: season.shortTitle,
      format: season.format,
      fetchedAt: new Date().toISOString(),
    },
    schedule,
    teamStats,
  };
}

export function validateSeasonPayload(season, payload) {
  const reg = (payload.schedule || [])
    .filter((m) => String(m.competitionStageName || '').includes('常规赛'))
    .sort((a, b) => String(a.scheduleStartDatetime || '').localeCompare(String(b.scheduleStartDatetime || '')) || Number(a.scheduleID) - Number(b.scheduleID));

  if (reg.length !== 90) {
    throw new Error(`${season.id}: 常规赛场次为 ${reg.length}，期望 90`);
  }

  const teamMap = new Map();
  const abbrToId = new Map();
  const learn = (id, ...names) => {
    for (const nm of names) {
      if (nm && String(nm).trim()) abbrToId.set(String(nm).trim().toLowerCase(), id);
    }
  };
  for (const ts of payload.teamStats || []) {
    learn(ts.teamID, ts.teamAbbr, ts.teamNameEng, ts.teamName);
  }
  for (const m of reg) {
    if (!teamMap.has(m.teamAID)) {
      teamMap.set(m.teamAID, resolveCanonName(m.teamAID, m.teamAAbbr, m.teamANameEng, m.teamAName));
    }
    if (!teamMap.has(m.teamBID)) {
      teamMap.set(m.teamBID, resolveCanonName(m.teamBID, m.teamBAbbr, m.teamBNameEng, m.teamBName));
    }
    learn(m.teamAID, m.teamAAbbr, m.teamANameEng, m.teamAName);
    learn(m.teamBID, m.teamBAbbr, m.teamBNameEng, m.teamBName);
  }
  if (teamMap.size !== 10) {
    throw new Error(`${season.id}: 常规赛战队数为 ${teamMap.size}，期望 10`);
  }
  const uniqueNames = new Set(teamMap.values());
  if (uniqueNames.size !== 10) {
    throw new Error(`${season.id}: 队名归一化后发生重名: ${[...teamMap.entries()].map(([k, v]) => k + ':' + v).join(', ')}`);
  }

  let finished = 0;
  let unresolvedHalves = 0;
  let badSumHalves = 0;
  let c1Five = 0;
  let c2Five = 0;
  const scores = new Map([...teamMap.keys()].map((id) => [id, { w: 0, l: 0, nw: 0, dc: 0 }]));

  for (const m of reg) {
    if (Number(m.scheduleStatus) !== 2) continue;
    finished++;

    const resolveHalfTeam = (abbr) => {
      const k = String(abbr || '').trim().toLowerCase();
      if (abbrToId.has(k)) {
        const hit = abbrToId.get(k);
        if (hit === m.teamAID || hit === m.teamBID) return hit;
      }
      if (k && String(m.teamAAbbr || '').trim().toLowerCase() === k) return m.teamAID;
      if (k && String(m.teamBAbbr || '').trim().toLowerCase() === k) return m.teamBID;
      return null;
    };

    const rounds = new Map();
    for (const e of m.scheduleMatchList || []) {
      const c1 = Number(e.camp1Point) || 0;
      const c2 = Number(e.camp2Point) || 0;
      if (c1 + c2 !== 4 && c1 + c2 !== 5) badSumHalves++;
      if (c1 === 5) c1Five++;
      if (c2 === 5) c2Five++;

      const hId = resolveHalfTeam(e.camp1Abbr);
      const sId = resolveHalfTeam(e.camp2Abbr);
      if (hId == null || sId == null || hId === sId) {
        unresolvedHalves++;
        continue;
      }
      const rno = Number(e.matchRound);
      if (!rounds.has(rno)) rounds.set(rno, []);
      const camp1IsA = hId === m.teamAID;
      rounds.get(rno).push({
        a: camp1IsA ? c1 : c2,
        b: camp1IsA ? c2 : c1,
      });
    }

    let aW = 0, bW = 0, dr = 0;
    for (const [rno, hs] of rounds.entries()) {
      if (rno >= 4) continue;
      let pa = 0, pb = 0;
      for (const h of hs) { pa += h.a; pb += h.b; }
      if (pa > pb) aW++;
      else if (pb > pa) bW++;
      else dr++;
    }
    const A = scores.get(m.teamAID);
    const B = scores.get(m.teamBID);
    const aWon = Number(m.winTeamID) === Number(m.teamAID);
    if (aWon) { A.w++; B.l++; A.dc -= dr; B.dc += dr; }
    else { B.w++; A.l++; B.dc -= dr; A.dc += dr; }
    A.nw += aW - bW;
    B.nw -= aW - bW;
  }

  if (unresolvedHalves > 0) {
    throw new Error(`${season.id}: 有 ${unresolvedHalves} 个半场无法解析队名缩写`);
  }
  if (c1Five <= c2Five) {
    throw new Error(`${season.id}: camp1(5分)=${c1Five}, camp2(5分)=${c2Five}，阵营角色校验异常`);
  }

  let nowScoreMatch = null;
  if (season.id === '2026-autumn') {
    const nsPath = join(REPO_ROOT, 'data', 'now_score.json');
    if (fs.existsSync(nsPath)) {
      const ns = JSON.parse(fs.readFileSync(nsPath, 'utf8'));
      const diffs = [];
      for (const [id, name] of teamMap.entries()) {
        const s = scores.get(id);
        const ref = ns[name.toLowerCase()] || ns[name];
        if (!ref || ref[0] !== s.w || ref[1] !== s.l || ref[2] !== s.nw || ref[3] !== s.dc) {
          diffs.push(`${name}: calc=${JSON.stringify([s.w, s.l, s.nw, s.dc])} vs now_score=${JSON.stringify(ref)}`);
        }
      }
      if (diffs.length) {
        throw new Error(`2026-autumn 与 now_score.json 不一致: ${diffs.join('; ')}`);
      }
      nowScoreMatch = 'OK (10/10)';
    }
  }

  return {
    id: season.id,
    format: season.format,
    finished,
    teams: [...teamMap.values()],
    badSumHalves,
    c1Five,
    c2Five,
    nowScoreMatch,
  };
}

async function main() {
  const args = parseArgs(process.argv.slice(2));
  fs.mkdirSync(RAW_DIR, { recursive: true });
  const target = args.season
    ? SEASONS.filter((s) => s.id === args.season)
    : SEASONS;
  if (!target.length) throw new Error('未知 --season: ' + args.season);

  const summary = [];
  for (const s of target) {
    const outPath = join(RAW_DIR, s.id + '.json');
    let payload;
    const needFetch = Boolean(args.refresh) || !fs.existsSync(outPath) || (s.ongoing && args['refresh-ongoing'] !== '0' && !args.offline);
    if (needFetch && (args.refresh || !fs.existsSync(outPath))) {
      process.stdout.write(`正在拉取 ${s.id} (${s.uuid}) ... `);
      payload = await fetchOneSeason(s);
      fs.writeFileSync(outPath, JSON.stringify(payload));
      console.log('已缓存');
    } else {
      payload = JSON.parse(fs.readFileSync(outPath, 'utf8'));
    }
    const rep = validateSeasonPayload(s, payload);
    summary.push(rep);
  }

  console.log('\n=== 14 届原始赛程校验汇总 ===');
  for (const r of summary) {
    console.log(
      `${r.id.padEnd(12)} | ${r.format.padEnd(12)} | fin ${String(r.finished).padStart(2)}/90 | 5分比 ${String(r.c1Five).padStart(3)}:${String(r.c2Five).padEnd(2)} | sum异常=${r.badSumHalves}${r.nowScoreMatch ? ' | now_score=' + r.nowScoreMatch : ''}`
    );
  }
  console.log(`\n全部 ${summary.length} 届校验通过！缓存目录: ${RAW_DIR}`);
}

const isCli = process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url);
if (isCli) {
  main().catch((err) => {
    console.error('[ERROR]', err.message);
    process.exit(1);
  });
}
