#!/usr/bin/env node
/**
 * build_timeline.mjs — 为 14 届 IVL 赛事生成时间轴预测数据包与前端页面
 *
 * 流程：
 *   1. 读取 data/raw_schedule/<season>.json
 *   2. 构造确定性 10 队序列、逐场赛果、逐半场 compact 数组
 *   3. 计算：
 *      - fullStats: 全季常规赛人/屠 BO1-3 统计（与 tools/update_stats.mjs 同口径）
 *      - rollStats[k]: 严格只使用 0..k-1 场的无后见之明两级贝叶斯收缩统计
 *   4. 写入临时 *.tl.in，调用 cpp/build/ivlsim.exe --timeline 计算 2*(finished+1) 帧 + 冲刺期条件挖掘
 *   5. 合并写出 cpp/out/timeline/data/<season>.js (JSONP 回调，支持 file:// 无服务器加载)
 *   6. 生成总入口页 cpp/out/timeline/index.html
 *
 * 用法：
 *   node tools/build_timeline.mjs
 *   node tools/build_timeline.mjs --season 2026-autumn --sim 100000 --cond-sprint 15 --cond-samples 64000
 */

import fs from 'node:fs';
import { spawnSync } from 'node:child_process';
import { resolve, join, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';
import { SEASONS, resolveCanonName } from './fetch_timeline_seasons.mjs';

const __dirname = dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = resolve(__dirname, '..');
const RAW_DIR = join(REPO_ROOT, 'data', 'raw_schedule');
const OUT_DIR = join(REPO_ROOT, 'cpp', 'out', 'timeline');
const OUT_DATA_DIR = join(OUT_DIR, 'data');
const TMP_DIR = join(REPO_ROOT, 'cpp', 'build', 'tl_tmp');
const IVLSIM_EXE = join(REPO_ROOT, 'cpp', 'build', 'ivlsim.exe');
const TEMPLATE_PATH = join(__dirname, 'timeline_template.html');

const PREFERRED_TEAM_ORDER = [
  'Gr', 'ACT', 'FPX.ZQ', 'WBG', 'GG', 'MRC', 'Wolves', 'DOU5', 'ASC', 'TE',
  'YS', 'RB', 'XROCK', 'JHS', 'TIANBA', 'CPG',
];

const TEAM_COLORS = {
  Gr: '#f878a0',
  ACT: '#ffffff',
  'FPX.ZQ': '#d86808',
  WBG: '#d02028',
  GG: '#cd121b',
  MRC: '#d8a848',
  Wolves: '#f8b800',
  DOU5: '#70c0c0',
  ASC: '#402080',
  TE: '#384060',
  YS: '#2c82c9',
  RB: '#8e44ad',
  XROCK: '#16a085',
  JHS: '#e84393',
  TIANBA: '#0097a7',
  CPG: '#5d6d7e',
};

const FORMAT_GROUPS = {
  fmt_8_4g: [
    { key: 'winner', name: '胜者组', range: '1–4 名', lo: 0, hi: 3, barCls: 'group-winner', headBg: 'linear-gradient(135deg, #4CAF50, #66BB6A)' },
    { key: 'pa', name: '附加组A', range: '5–6 名', lo: 4, hi: 5, barCls: 'group-a', headBg: 'linear-gradient(135deg, #FF9800, #FFA726)' },
    { key: 'pb', name: '附加组B', range: '7–8 名', lo: 6, hi: 7, barCls: 'group-b', headBg: 'linear-gradient(135deg, #2196F3, #42A5F5)' },
    { key: 'elim', name: '淘汰', range: '9–10 名', lo: 8, hi: 9, barCls: 'group-eliminate', headBg: 'linear-gradient(135deg, #F44336, #EF5350)' },
  ],
  fmt_8_playin: [
    { key: 'winner', name: '胜者组', range: '1–4 名', lo: 0, hi: 3, barCls: 'group-winner', headBg: 'linear-gradient(135deg, #4CAF50, #66BB6A)' },
    { key: 'playin', name: '附加赛', range: '5–8 名', lo: 4, hi: 7, barCls: 'group-a', headBg: 'linear-gradient(135deg, #FF9800, #FFA726)' },
    { key: 'elim', name: '淘汰', range: '9–10 名', lo: 8, hi: 9, barCls: 'group-eliminate', headBg: 'linear-gradient(135deg, #F44336, #EF5350)' },
  ],
  fmt_6: [
    { key: 'winner', name: '胜者组', range: '1–4 名', lo: 0, hi: 3, barCls: 'group-winner', headBg: 'linear-gradient(135deg, #4CAF50, #66BB6A)' },
    { key: 'loser', name: '败者组', range: '5–6 名', lo: 4, hi: 5, barCls: 'group-b', headBg: 'linear-gradient(135deg, #2196F3, #42A5F5)' },
    { key: 'elim', name: '淘汰', range: '7–10 名', lo: 6, hi: 9, barCls: 'group-eliminate', headBg: 'linear-gradient(135deg, #F44336, #EF5350)' },
  ],
};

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

function buildTeamList(regMatches, teamStats) {
  const byId = new Map();
  for (const m of regMatches) {
    if (!byId.has(m.teamAID)) {
      byId.set(m.teamAID, resolveCanonName(m.teamAID, m.teamAAbbr, m.teamANameEng, m.teamAName));
    }
    if (!byId.has(m.teamBID)) {
      byId.set(m.teamBID, resolveCanonName(m.teamBID, m.teamBAbbr, m.teamBNameEng, m.teamBName));
    }
  }
  const list = [...byId.entries()].map(([id, name]) => ({ id, name }));
  list.sort((x, y) => {
    const ix = PREFERRED_TEAM_ORDER.indexOf(x.name);
    const iy = PREFERRED_TEAM_ORDER.indexOf(y.name);
    if (ix >= 0 && iy >= 0) return ix - iy;
    if (ix >= 0) return -1;
    if (iy >= 0) return 1;
    return x.name.localeCompare(y.name);
  });

  const idToIdx = new Map();
  const teams = list.map((t, idx) => {
    idToIdx.set(t.id, idx);
    return { name: t.name, color: TEAM_COLORS[t.name] || '#64748b' };
  });

  const abbrToIdx = new Map();
  const learn = (id, ...names) => {
    const idx = idToIdx.get(id);
    if (idx == null) return;
    for (const nm of names) {
      if (nm && String(nm).trim()) abbrToIdx.set(String(nm).trim().toLowerCase(), idx);
    }
  };
  for (const ts of teamStats || []) learn(ts.teamID, ts.teamAbbr, ts.teamNameEng, ts.teamName);
  for (const m of regMatches) {
    learn(m.teamAID, m.teamAAbbr, m.teamANameEng, m.teamAName);
    learn(m.teamBID, m.teamBAbbr, m.teamBNameEng, m.teamBName);
  }
  return { teams, idToIdx, abbrToIdx };
}

function parseRegMatches(payload, idToIdx, abbrToIdx) {
  const reg = (payload.schedule || [])
    .filter((m) => String(m.competitionStageName || '').includes('常规赛'))
    .sort((a, b) => String(a.scheduleStartDatetime || '').localeCompare(String(b.scheduleStartDatetime || '')) || Number(a.scheduleID) - Number(b.scheduleID));

  const matchdays = [];
  const parsed = [];
  let finishedCount = 0;

  for (let i = 0; i < reg.length; i++) {
    const m = reg[i];
    const dt = String(m.scheduleStartDatetime || '');
    const date = dt.slice(0, 10);
    const time = dt.slice(11, 16);
    if (!matchdays.length || matchdays[matchdays.length - 1] !== date) matchdays.push(date);
    const md = matchdays.length;

    const aIdx = idToIdx.get(m.teamAID);
    const bIdx = idToIdx.get(m.teamBID);
    const finished = Number(m.scheduleStatus) === 2 ? 1 : 0;
    if (finished) finishedCount++;

    const resolveHalf = (abbr) => {
      const k = String(abbr || '').trim().toLowerCase();
      const hit = abbrToIdx.get(k);
      if (hit === aIdx || hit === bIdx) return hit;
      if (k && String(m.teamAAbbr || '').trim().toLowerCase() === k) return aIdx;
      if (k && String(m.teamBAbbr || '').trim().toLowerCase() === k) return bIdx;
      throw new Error(`无法解析第 ${i + 1} 场半场缩写: "${abbr}"`);
    };

    const halves = [];
    const rounds = new Map();
    let winner = -1;
    let aW = 0, bW = 0, dr = 0;
    let nwDeltaA = 0, dcDeltaA = 0;
    const maps = [];

    if (finished) {
      const rawHalves = [...(m.scheduleMatchList || [])].sort(
        (x, y) => Number(x.matchRound) - Number(y.matchRound) || Number(x.matchAmount) - Number(y.matchAmount)
      );
      for (const e of rawHalves) {
        const roundNo = Number(e.matchRound);
        const hIdx = resolveHalf(e.camp1Abbr);
        const sIdx = resolveHalf(e.camp2Abbr);
        const c1 = Number(e.camp1Point) || 0;
        const c2 = Number(e.camp2Point) || 0;
        halves.push([roundNo, hIdx, sIdx, c1, c2]);

        if (!rounds.has(roundNo)) rounds.set(roundNo, []);
        const camp1IsA = hIdx === aIdx;
        rounds.get(roundNo).push({ a: camp1IsA ? c1 : c2, b: camp1IsA ? c2 : c1 });
      }

      for (const [rno, hs] of [...rounds.entries()].sort((x, y) => x[0] - y[0])) {
        let pa = 0, pb = 0;
        for (const h of hs) { pa += h.a; pb += h.b; }
        const ot = rno >= 4 ? 1 : 0;
        maps.push([rno, pa, pb, ot]);
        if (!ot) {
          if (pa > pb) aW++;
          else if (pb > pa) bW++;
          else dr++;
        }
      }

      if (Number(m.winTeamID) === Number(m.teamAID)) winner = 0;
      else if (Number(m.winTeamID) === Number(m.teamBID)) winner = 1;
      else throw new Error(`第 ${i + 1} 场已完赛但 winTeamID=${m.winTeamID} 不匹配两队`);

      nwDeltaA = aW - bW;
      dcDeltaA = winner === 0 ? -dr : dr;
    }

    parsed.push({
      no: i + 1,
      date,
      time,
      md,
      a: aIdx,
      b: bIdx,
      finished,
      winner,
      mw: [aW, bW],
      dr,
      nwDeltaA,
      dcDeltaA,
      maps,
      halves,
    });
  }

  for (let i = 0; i < finishedCount; i++) {
    if (!parsed[i].finished) {
      throw new Error(`赛程完赛状态未按时间连续排列（索引 ${i} 未完赛但后续已完赛）`);
    }
  }
  return { matches: parsed, matchdays, finishedCount };
}

function makeAccum() {
  return Array.from({ length: 10 }, () => ({
    survR: [[0, 0], [0, 0], [0, 0]], // [sum, cnt]
    huntR: [[0, 0], [0, 0], [0, 0]],
    survAll: [0, 0],
    huntAll: [0, 0],
  }));
}

function addMatchToAccum(acc, m) {
  for (const [rno, hIdx, sIdx, c1, c2] of m.halves) {
    acc[hIdx].huntAll[0] += c1;
    acc[hIdx].huntAll[1] += 1;
    acc[sIdx].survAll[0] += c2;
    acc[sIdx].survAll[1] += 1;
    if (rno >= 1 && rno <= 3) {
      acc[hIdx].huntR[rno - 1][0] += c1;
      acc[hIdx].huntR[rno - 1][1] += 1;
      acc[sIdx].survR[rno - 1][0] += c2;
      acc[sIdx].survR[rno - 1][1] += 1;
    }
  }
}

function extractFullStats(acc) {
  const out = [];
  for (let t = 0; t < 10; t++) {
    const a = acc[t];
    const sOverall = a.survAll[1] > 0 ? a.survAll[0] / a.survAll[1] : 2.05;
    const hOverall = a.huntAll[1] > 0 ? a.huntAll[0] / a.huntAll[1] : 2.25;
    const s = [0, 1, 2].map((r) => (a.survR[r][1] > 0 ? a.survR[r][0] / a.survR[r][1] : sOverall));
    const h = [0, 1, 2].map((r) => (a.huntR[r][1] > 0 ? a.huntR[r][0] / a.huntR[r][1] : hOverall));
    out.push([...s, ...h]);
  }
  return out;
}

function extractRollingStats(acc) {
  // 无后见之明两级贝叶斯收缩先验（冷启动）：防止开局小样本（或全 0 场）出现极端跳变
  const muS = 2.05, muH = 2.25, mRole = 4.0, mRound = 3.0;
  const out = [];
  for (let t = 0; t < 10; t++) {
    const a = acc[t];
    const sMean = (a.survAll[0] + mRole * muS) / (a.survAll[1] + mRole);
    const hMean = (a.huntAll[0] + mRole * muH) / (a.huntAll[1] + mRole);
    const s = [0, 1, 2].map((r) => (a.survR[r][0] + mRound * sMean) / (a.survR[r][1] + mRound));
    const h = [0, 1, 2].map((r) => (a.huntR[r][0] + mRound * hMean) / (a.huntR[r][1] + mRound));
    out.push([...s, ...h]);
  }
  return out;
}

function loadPrevSeasonTeamStats(seasonId) {
  const idx = SEASONS.findIndex((s) => s.id === seasonId);
  if (idx < 0 || idx + 1 >= SEASONS.length) return { prevSeason: null, byName: null };
  const prevSeason = SEASONS[idx + 1];
  const rawPath = join(RAW_DIR, prevSeason.id + '.json');
  if (!fs.existsSync(rawPath)) return { prevSeason: null, byName: null };

  const payload = JSON.parse(fs.readFileSync(rawPath, 'utf8'));
  const regRaw = (payload.schedule || []).filter((m) => String(m.competitionStageName || '').includes('常规赛'));
  const { teams, idToIdx, abbrToIdx } = buildTeamList(regRaw, payload.teamStats);
  const { matches, finishedCount } = parseRegMatches(payload, idToIdx, abbrToIdx);

  const acc = makeAccum();
  for (let k = 0; k < finishedCount; k++) addMatchToAccum(acc, matches[k]);

  const byName = new Map();
  for (let t = 0; t < 10; t++) {
    const a = acc[t];
    const sOverall = a.survAll[1] > 0 ? a.survAll[0] / a.survAll[1] : 2.05;
    const hOverall = a.huntAll[1] > 0 ? a.huntAll[0] / a.huntAll[1] : 2.25;
    const sR = [0, 1, 2].map((r) => (a.survR[r][1] > 0 ? a.survR[r][0] / a.survR[r][1] : sOverall));
    const hR = [0, 1, 2].map((r) => (a.huntR[r][1] > 0 ? a.huntR[r][0] / a.huntR[r][1] : hOverall));
    byName.set(teams[t].name, { sOverall, hOverall, sR, hR });
  }
  return { prevSeason, byName };
}

function buildTeamPriors(teams, prevByName) {
  const muS = 2.05, muH = 2.25, keep = 0.5; // 上届实力 50% 向联盟均值回归
  let matched = 0;
  const priors = teams.map((tm) => {
    const prev = prevByName && prevByName.get(tm.name);
    if (!prev) {
      return { pSAll: muS, pHAll: muH, pSR: [muS, muS, muS], pHR: [muH, muH, muH] };
    }
    matched++;
    return {
      pSAll: keep * prev.sOverall + (1 - keep) * muS,
      pHAll: keep * prev.hOverall + (1 - keep) * muH,
      pSR: prev.sR.map((v) => keep * v + (1 - keep) * muS),
      pHR: prev.hR.map((v) => keep * v + (1 - keep) * muH),
    };
  });
  return { priors, matched };
}

function extractPriorRollingStats(acc, priors) {
  // 无后见之明（上届均值回归先验）：第 0 场严格等于 50% 回归后的上届实力，随本季实战样本自然淡出
  const mRole = 6.0, mRound = 3.0;
  const out = [];
  for (let t = 0; t < 10; t++) {
    const a = acc[t];
    const pr = priors[t];
    const sMean = (a.survAll[0] + mRole * pr.pSAll) / (a.survAll[1] + mRole);
    const hMean = (a.huntAll[0] + mRole * pr.pHAll) / (a.huntAll[1] + mRole);
    const s = [0, 1, 2].map((r) => {
      const rPrior = (a.survAll[1] * sMean + mRole * pr.pSR[r]) / (a.survAll[1] + mRole);
      return (a.survR[r][0] + mRound * rPrior) / (a.survR[r][1] + mRound);
    });
    const h = [0, 1, 2].map((r) => {
      const rPrior = (a.huntAll[1] * hMean + mRole * pr.pHR[r]) / (a.huntAll[1] + mRole);
      return (a.huntR[r][0] + mRound * rPrior) / (a.huntR[r][1] + mRound);
    });
    out.push([...s, ...h]);
  }
  return out;
}

function formatLineStats(arr) {
  return arr.map((v) => v.toFixed(6)).join(' ');
}

function buildOneSeason(season, { simCount, condSprint, condSamples, threads }) {
  const rawPath = join(RAW_DIR, season.id + '.json');
  if (!fs.existsSync(rawPath)) {
    throw new Error(`找不到 ${rawPath}，请先运行 node tools/fetch_timeline_seasons.mjs`);
  }
  const payload = JSON.parse(fs.readFileSync(rawPath, 'utf8'));
  const regRaw = (payload.schedule || []).filter((m) => String(m.competitionStageName || '').includes('常规赛'));
  const { teams, idToIdx, abbrToIdx } = buildTeamList(regRaw, payload.teamStats);
  const { matches, matchdays, finishedCount } = parseRegMatches(payload, idToIdx, abbrToIdx);

  const accFull = makeAccum();
  for (let k = 0; k < finishedCount; k++) addMatchToAccum(accFull, matches[k]);
  const fullStats = extractFullStats(accFull);

  const { prevSeason, byName: prevByName } = loadPrevSeasonTeamStats(season.id);
  const { priors: teamPriors, matched: priorMatched } = buildTeamPriors(teams, prevByName);

  const rollStatsByStep = [];
  const priorStatsByStep = [];
  const accRoll = makeAccum();
  rollStatsByStep.push(extractRollingStats(accRoll));
  priorStatsByStep.push(extractPriorRollingStats(accRoll, teamPriors));
  for (let k = 0; k < finishedCount; k++) {
    addMatchToAccum(accRoll, matches[k]);
    rollStatsByStep.push(extractRollingStats(accRoll));
    priorStatsByStep.push(extractPriorRollingStats(accRoll, teamPriors));
  }

  // 写 cpp 批处理输入 *.tl.in
  fs.mkdirSync(TMP_DIR, { recursive: true });
  const tlInPath = join(TMP_DIR, `${season.id}.tl.in`);
  const tlOutPath = join(TMP_DIR, `${season.id}.tl.json`);

  const lines = [];
  lines.push(`META ${season.id} ${season.format} ${matches.length} ${finishedCount}`);
  lines.push(`TEAMS ${teams.map((t) => t.name).join(' ')}`);
  for (const m of matches) {
    lines.push(`MATCH ${m.a} ${m.b} ${m.finished} ${m.winner} ${m.nwDeltaA} ${m.dcDeltaA}`);
  }
  for (let t = 0; t < 10; t++) {
    lines.push(`FULLSTATS ${t} ${formatLineStats(fullStats[t])}`);
  }
  for (let k = 0; k <= finishedCount; k++) {
    for (let t = 0; t < 10; t++) {
      lines.push(`ROLLSTATS ${k} ${t} ${formatLineStats(rollStatsByStep[k][t])}`);
    }
  }
  for (let k = 0; k <= finishedCount; k++) {
    for (let t = 0; t < 10; t++) {
      lines.push(`PRIORSTATS ${k} ${t} ${formatLineStats(priorStatsByStep[k][t])}`);
    }
  }
  fs.writeFileSync(tlInPath, lines.join('\n') + '\n');

  const cliArgs = [
    '--timeline', tlInPath,
    '--out', tlOutPath,
    '--sim', String(simCount),
    '--cond-sprint', String(condSprint),
    '--cond-samples', String(condSamples),
    '--threads', String(threads),
  ];
  const res = spawnSync(IVLSIM_EXE, cliArgs, { encoding: 'utf8' });
  if (res.status !== 0) {
    throw new Error(`ivlsim --timeline 失败 (${season.id}):\n${res.stdout}\n${res.stderr}`);
  }
  if (res.stdout) process.stdout.write(res.stdout);

  const cppJson = JSON.parse(fs.readFileSync(tlOutPath, 'utf8'));

  // 精简 matches 字段以减体积（前端计算累计积分与滚动36列统计所需全部字段都保留）
  const compactMatches = matches.map((m) => ({
    no: m.no,
    d: m.date,
    t: m.time,
    md: m.md,
    a: m.a,
    b: m.b,
    fin: m.finished,
    w: m.winner,
    mw: m.mw,
    dr: m.dr,
    nw: m.nwDeltaA,
    dc: m.dcDeltaA,
    mp: m.maps,
    hf: m.halves,
  }));

  const bundle = {
    id: season.id,
    title: season.title,
    shortTitle: season.shortTitle,
    ongoing: Boolean(season.ongoing),
    format: season.format,
    groups: FORMAT_GROUPS[season.format],
    total: matches.length,
    finished: finishedCount,
    days: matchdays.length,
    matchdays,
    simCount: cppJson.simCount,
    condSamples: cppJson.condSamples,
    condSprint: cppJson.condSprint,
    prevSeasonTitle: prevSeason ? prevSeason.shortTitle : null,
    priorMatched,
    priors: teamPriors.map((p) => [
      +p.pSAll.toFixed(4),
      +p.pHAll.toFixed(4),
      ...p.pSR.map((v) => +v.toFixed(4)),
      ...p.pHR.map((v) => +v.toFixed(4)),
    ]),
    teams,
    matches: compactMatches,
    modes: cppJson.modes,
  };

  fs.mkdirSync(OUT_DATA_DIR, { recursive: true });
  const jsOutPath = join(OUT_DATA_DIR, `${season.id}.js`);
  const payloadStr = `window.__IVL_TIMELINE_LOAD__(${JSON.stringify(season.id)},${JSON.stringify(bundle)});\n`;
  fs.writeFileSync(jsOutPath, payloadStr);

  return {
    id: season.id,
    bytes: Buffer.byteLength(payloadStr),
    finished: finishedCount,
    total: matches.length,
    format: season.format,
  };
}

function buildManifest() {
  return SEASONS.map((s) => {
    const rawPath = join(RAW_DIR, s.id + '.json');
    let finished = 90;
    let total = 90;
    if (fs.existsSync(rawPath)) {
      const p = JSON.parse(fs.readFileSync(rawPath, 'utf8'));
      const reg = (p.schedule || []).filter((m) => String(m.competitionStageName || '').includes('常规赛'));
      total = reg.length;
      finished = reg.filter((m) => Number(m.scheduleStatus) === 2).length;
    }
    return {
      id: s.id,
      title: s.title,
      shortTitle: s.shortTitle,
      format: s.format,
      ongoing: Boolean(s.ongoing),
      finished,
      total,
    };
  });
}

function writeIndexHtml(manifest) {
  if (!fs.existsSync(TEMPLATE_PATH)) {
    throw new Error(`找不到前端模板 ${TEMPLATE_PATH}`);
  }
  const tpl = fs.readFileSync(TEMPLATE_PATH, 'utf8');
  const html = tpl.replace('__MANIFEST_JSON__', () => JSON.stringify(manifest));
  fs.mkdirSync(OUT_DIR, { recursive: true });
  const outHtmlPath = join(OUT_DIR, 'index.html');
  fs.writeFileSync(outHtmlPath, html);
  return outHtmlPath;
}

function main() {
  if (!fs.existsSync(IVLSIM_EXE)) {
    throw new Error(`找不到 ${IVLSIM_EXE}，请先运行 cpp/build.bat 编译`);
  }
  const args = parseArgs(process.argv.slice(2));
  const simCount = Number(args.sim || 100000);
  const condSprint = args['cond-sprint'] != null ? Number(args['cond-sprint']) : 15;
  const condSamples = Number(args['cond-samples'] || 64000);
  const threads = Number(args.threads || 0);

  const targets = args.season ? SEASONS.filter((s) => s.id === args.season) : SEASONS;
  if (!targets.length) throw new Error('未知 --season: ' + args.season);

  const t0 = Date.now();
  const stats = [];
  if (!args['html-only']) {
    for (const s of targets) {
      stats.push(buildOneSeason(s, { simCount, condSprint, condSamples, threads }));
    }
  }

  const manifest = buildManifest();
  const outHtmlPath = writeIndexHtml(manifest);
  const elapsedSec = ((Date.now() - t0) / 1000).toFixed(2);

  if (stats.length) {
    const totalKB = (stats.reduce((a, b) => a + b.bytes, 0) / 1024).toFixed(1);
    const maxItem = stats.reduce((a, b) => (b.bytes > a.bytes ? b : a), stats[0]);
    console.log(`\n数据包生成完成: ${stats.length} 届, 总计 ${totalKB} KB (最大 ${maxItem.id}.js = ${(maxItem.bytes / 1024).toFixed(1)} KB)`);
  }
  console.log(`页面已生成: ${outHtmlPath} (总耗时 ${elapsedSec}s)`);
}

main();
