import { readFileSync, writeFileSync } from 'node:fs'
import { SEASONS } from './seasons.mjs'

const key = process.argv[2]
const S = SEASONS[key]
if (!S) { console.error('unknown season', key, Object.keys(SEASONS)); process.exit(1) }

const cur = JSON.parse(readFileSync(S.data, 'utf8'))
const priorDoc = S.prev ? JSON.parse(readFileSync(S.prev, 'utf8')) : null
const teams = cur.teams.slice()
const N = teams.length
const idx = new Map(teams.map((t, i) => [t, i]))

const COLOR = { Gr: '#f878a0', ACT: '#ffffff', 'FPX.ZQ': '#d86808', WBG: '#d02028', GG: '#cd121b', MRC: '#d8a848', Wolves: '#f8b800', DOU5: '#70c0c0', GW: '#402080', ASC: '#402080', TE: '#384060' }
// 队名口径：2024/2025 赛季官网原始缩写均为 GW（2026 秋季赛起改名 ASC），故一律按 GW 展示
const DISPLAY = { ASC: 'GW' }
const dn = n => DISPLAY[n] || n

const byTime = (a, b) => a.datetime === b.datetime ? (a.no || 0) - (b.no || 0) : (a.datetime < b.datetime ? -1 : 1)
const reg = cur.matches.filter(m => m.stage === '常规赛' && m.finished).sort(byTime)
const post = cur.matches.filter(m => m.stage !== '常规赛' && m.finished).sort(byTime)
const all = cur.matches.filter(m => m.finished).sort(byTime)
const L = reg.length

// ---------- Bradley-Terry on decided maps ----------
function btFit(matches, iters = 40) {
  const W = new Float64Array(N * N), G = new Float64Array(N * N), n = new Float64Array(N)
  for (const m of matches) {
    const a = idx.get(m.teamA), b = idx.get(m.teamB)
    if (a === undefined || b === undefined) continue
    for (const mp of m.maps) {
      if (mp.winner === 'draw') continue
      const w = mp.winner === 'A' ? a : b, l = mp.winner === 'A' ? b : a
      W[w * N + l]++; G[w * N + l]++; G[l * N + w]++
      n[w]++; n[l]++
    }
  }
  const r = new Float64Array(N).fill(1)
  for (let it = 0; it < iters; it++) {
    for (let i = 0; i < N; i++) {
      let num = 1 + n[i] * 0.05, den = 1 + n[i] * 0.05
      for (let j = 0; j < N; j++) { if (i === j) continue; num += W[i * N + j]; den += G[i * N + j] * (r[i] / (r[i] + r[j])) }
      r[i] = r[i] * Math.pow(num / den, 0.7)
    }
    let ls = 0
    for (let i = 0; i < N; i++) ls += Math.log(r[i])
    const g = Math.exp(ls / N)
    for (let i = 0; i < N; i++) r[i] /= g
  }
  return { th: Array.from(r, v => Math.log(v)), n }
}

// ---------- prior: previous season's regular season, mapped onto this season's team list ----------
const priorFit = priorDoc ? btFit(priorDoc.matches.filter(m => m.stage === '常规赛' && m.finished), 40) : { th: new Array(N).fill(0), n: new Float64Array(N) }
const thetaPrior = new Array(N).fill(0)
if (priorDoc) {
  const pidx = new Map((priorDoc.teams || []).map((t, i) => [t, i]))
  const got = []
  for (let i = 0; i < N; i++) {
    const pi = pidx.get(teams[i])
    thetaPrior[i] = pi === undefined ? 0 : priorFit.th[pi]
    if (pi !== undefined) got.push(teams[i])
  }
  const m = thetaPrior.reduce((a, b) => a + b, 0) / N
  for (let i = 0; i < N; i++) thetaPrior[i] -= m
  console.log('prior from', S.prev, 'teams matched', got.length + '/' + N, 'unmatched', teams.filter(t => !pidx.has(t)).join(',') || '-')
}

const W0 = 16      // prior weight, in decided-map units
const LAM = 0.5    // temperature on the strength gap
const SIMS = 2500

function blend(fit) {
  const th = new Array(N)
  for (let i = 0; i < N; i++) th[i] = (W0 * thetaPrior[i] + fit.n[i] * fit.th[i]) / (W0 + fit.n[i])
  const m = th.reduce((a, b) => a + b, 0) / N
  return th.map(v => v - m)
}

// ---------- empirical rates ----------
let drawN = 0, totN = 0, otN = 0, otDraw = 0
for (const m of reg) for (const mp of m.maps) { if (mp.overtime) { otN++; if (mp.winner === 'draw') otDraw++ } else { totN++; if (mp.winner === 'draw') drawN++ } }
const pDraw = drawN / totN
const pDrawOt = otN ? otDraw / otN : 0.5

// ---------- state ----------
function emptyState() {
  return Array.from({ length: N }, () => ({ played: 0, wins: 0, losses: 0, mw: 0, ml: 0, md: 0, nw: 0, dc: 0 }))
}
function tally(m) {
  let wa = 0, wb = 0, drew = 0
  for (const mp of m.maps) { if (mp.winner === 'draw') drew++; else if (mp.winner === 'A') wa++; else wb++ }
  return { wa, wb, drew, winA: m.winner === m.teamA }
}
function apply(st, m, r) {
  const ia = idx.get(m.teamA), ib = idx.get(m.teamB)
  const A = st[ia], B = st[ib]
  A.played++; B.played++
  if (r.winA) { A.wins++; B.losses++ } else { B.wins++; A.losses++ }
  A.mw += r.wa; A.ml += r.wb; B.mw += r.wb; B.ml += r.wa
  A.md += r.drew; B.md += r.drew
  A.nw += r.wa - r.wb; B.nw -= r.wa - r.wb
  A.dc += r.winA ? -r.drew : r.drew
  B.dc -= r.winA ? -r.drew : r.drew
}
function rankOrder(st) {
  return [...Array(N).keys()].sort((i, j) => {
    const a = st[i], b = st[j]
    return (b.wins - a.wins) || (b.nw - a.nw) || (b.dc - a.dc) || (b.mw - a.mw) || (i - j)
  })
}

// ---------- backtest ----------
let ll = 0, hits = 0, briers = 0
const fits = []
for (let k = 0; k <= L; k++) fits.push(btFit(reg.slice(0, k)))
for (let k = 0; k < L; k++) {
  const th = blend(fits[k])
  const ia = idx.get(reg[k].teamA), ib = idx.get(reg[k].teamB)
  const p = 1 / (1 + Math.exp(-LAM * (th[ia] - th[ib])))
  const y = reg[k].winner === reg[k].teamA ? 1 : 0
  const q = Math.min(0.97, Math.max(0.03, p))
  ll -= y * Math.log(q) + (1 - y) * Math.log(1 - q)
  briers += (p - y) ** 2
  hits += ((p > 0.5) === (y === 1)) ? 1 : 0
}
const backtest = { logloss: +(ll / L).toFixed(4), brier: +(briers / L).toFixed(4), acc: +(hits / L).toFixed(3), n: L, baseline: 0.6931 }
console.log('pDraw', pDraw.toFixed(3), 'pDrawOt', pDrawOt.toFixed(3), 'backtest', JSON.stringify(backtest))

// ---------- deterministic snapshots ----------
const states = [emptyState()]
{
  const st = emptyState()
  for (let k = 0; k < L; k++) { apply(st, reg[k], tally(reg[k])); states.push(st.map(s => ({ ...s }))) }
}
const snapshots = []
for (let k = 0; k <= L; k++) {
  const st = states[k], order = rankOrder(st), rankOf = new Array(N)
  order.forEach((ti, pos) => { rankOf[ti] = pos + 1 })
  snapshots.push(st.map((s, i) => [s.wins, s.losses, s.nw, s.dc, s.mw, s.ml, rankOf[i], s.played]))
}
const finalOrder = rankOrder(states[L])
const finalRankOf = new Array(N)
finalOrder.forEach((ti, pos) => { finalRankOf[ti] = pos + 1 })

// ---------- 官方口径（含季后赛）最终名次：用于页面注明与官方积分榜的差异 ----------
const officialState = emptyState()
for (const m of all) { const a = idx.get(m.teamA), b = idx.get(m.teamB); if (a === undefined || b === undefined) continue; apply(officialState, m, tally(m)) }
const officialOrder = rankOrder(officialState)
const officialRows = officialOrder.map((ti, pos) => ({
  rank: pos + 1, name: dn(teams[ti]), wins: officialState[ti].wins, losses: officialState[ti].losses,
  nw: officialState[ti].nw, dc: officialState[ti].dc, regRank: finalRankOf[ti]
}))
const regFinal = finalOrder.map((ti, pos) => ({
  rank: pos + 1, name: dn(teams[ti]), wins: states[L][ti].wins, losses: states[L][ti].losses,
  nw: states[L][ti].nw, dc: states[L][ti].dc
}))

// ---------- rng ----------
function mulberry32(a) {
  return function () {
    a |= 0; a = (a + 0x6D2B79F5) | 0
    let t = Math.imul(a ^ (a >>> 15), 1 | a)
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296
  }
}
let gaussSpare = null
function gauss(rnd) {
  if (gaussSpare !== null) { const v = gaussSpare; gaussSpare = null; return v }
  let u = 0, v = 0, s = 0
  do { u = rnd() * 2 - 1; v = rnd() * 2 - 1; s = u * u + v * v } while (s === 0 || s >= 1)
  const mul = Math.sqrt(-2 * Math.log(s) / s)
  gaussSpare = v * mul
  return u * mul
}

// ---------- monte carlo ----------
const forecast = [], convergence = []
const t0 = Date.now()
for (let k = 0; k <= L; k++) {
  const rnd = mulberry32(987654 + k * 7919)
  gaussSpare = null
  const th = blend(fits[k])
  const nMat = fits[k].n
  const sigma = new Array(N)
  for (let i = 0; i < N; i++) sigma[i] = 0.30 / Math.sqrt(1 + nMat[i] / 9)
  const remaining = reg.slice(k)
  const top4 = new Int32Array(N), playIn = new Int32Array(N), out = new Int32Array(N), first = new Int32Array(N)
  const rankSum = new Float64Array(N), winSum = new Float64Array(N)
  const curSt = states[k]
  const mIdx = remaining.map(m => [idx.get(m.teamA), idx.get(m.teamB)])
  for (let s = 0; s < SIMS; s++) {
    const thS = new Float64Array(N)
    for (let i = 0; i < N; i++) thS[i] = th[i] + sigma[i] * gauss(rnd)
    const st = curSt.map(x => ({ ...x }))
    for (let mi = 0; mi < remaining.length; mi++) {
      const ia = mIdx[mi][0], ib = mIdx[mi][1]
      const p = 1 / (1 + Math.exp(-LAM * (thS[ia] - thS[ib])))
      let wa = 0, wb = 0, drew = 0, winA
      const np = 1 - pDraw
      for (let q = 0; q < 3; q++) {
        const x = rnd()
        if (x < pDraw) drew++
        else if (x < pDraw + np * p) wa++
        else wb++
        if (wa === 2 || wb === 2) break
      }
      if (wa === 2) winA = true
      else if (wb === 2) winA = false
      else {
        if (rnd() < pDrawOt) { drew++; winA = rnd() < 0.5 }
        else if (rnd() < p) { wa++; winA = true }
        else { wb++; winA = false }
      }
      const A = st[ia], B = st[ib]
      A.played++; B.played++
      if (winA) { A.wins++; B.losses++ } else { B.wins++; A.losses++ }
      A.mw += wa; A.ml += wb; B.mw += wb; B.ml += wa
      A.md += drew; B.md += drew
      A.nw += wa - wb; B.nw -= wa - wb
      A.dc += winA ? -drew : drew
      B.dc -= winA ? -drew : drew
    }
    const order = rankOrder(st)
    for (let pos = 0; pos < N; pos++) {
      const ti = order[pos]
      rankSum[ti] += pos + 1
      winSum[ti] += st[ti].wins
      if (pos === 0) first[ti]++
      if (pos < 4) top4[ti]++
      else if (pos < 8) playIn[ti]++
      else out[ti]++
    }
  }
  const step = []
  for (let i = 0; i < N; i++) step.push([
    Math.round(top4[i] / SIMS * 1000), Math.round(playIn[i] / SIMS * 1000), Math.round(out[i] / SIMS * 1000),
    Math.round(first[i] / SIMS * 1000), Math.round(rankSum[i] / SIMS * 10), Math.round(winSum[i] / SIMS * 10)
  ])
  forecast.push(step)
  let mae = 0
  for (let i = 0; i < N; i++) mae += Math.abs(rankSum[i] / SIMS - finalRankOf[i])
  convergence.push(+((mae / N) * 10).toFixed(1))
}

// ---------- assemble ----------
const matchdays = []
const matches = reg.map((m, k) => {
  if (!matchdays.length || matchdays[matchdays.length - 1] !== m.date) matchdays.push(m.date)
  const t = tally(m)
  return {
    n: k + 1, d: m.date, t: m.time, md: matchdays.length,
    a: idx.get(m.teamA), b: idx.get(m.teamB),
    mw: [t.wa, t.wb], w: t.winA ? idx.get(m.teamA) : idx.get(m.teamB),
    dr: t.drew, pts: [m.points.a, m.points.b],
    maps: m.maps.map(mp => [mp.a, mp.b, mp.winner === 'draw' ? 0 : (mp.winner === 'A' ? 1 : 2), mp.overtime ? 1 : 0]),
    tie: !!m.winnerNote && m.winnerNote !== 'ok'
  }
})
const playoffs = post.map(m => {
  const t = tally(m)
  return {
    no: m.no, stage: m.stage, d: m.date, t: m.time,
    a: idx.get(m.teamA), b: idx.get(m.teamB),
    mw: [t.wa, t.wb], w: t.winA ? idx.get(m.teamA) : idx.get(m.teamB),
    dr: t.drew, pts: [m.points.a, m.points.b],
    maps: m.maps.map(mp => [mp.a, mp.b, mp.winner === 'draw' ? 0 : (mp.winner === 'A' ? 1 : 2), mp.overtime ? 1 : 0])
  }
})
const stageCount = {}
for (const m of post) stageCount[m.stage] = (stageCount[m.stage] || 0) + 1
const poNote = Object.keys(stageCount).map(s => s + ' ' + stageCount[s] + ' 场').join(' · ')

const outData = {
  key, season: (cur.meta && cur.meta.seasonTitle) || key, title: S.title, subtitle: S.subtitle,
  generatedAt: new Date().toISOString(),
  sims: SIMS,
  params: { W0, LAM, pDraw: +pDraw.toFixed(4), pDrawOt: +pDrawOt.toFixed(4) },
  backtest,
  teams: teams.map(t => ({ name: dn(t), color: COLOR[dn(t)] || '#94A3B8', prior: +thetaPrior[idx.get(t)].toFixed(3) })),
  matchdays, L, days: matchdays.length,
  poNote, officialRows, regFinal,
  matches, snapshots, forecast, convergence,
  finalOrder: finalOrder.map(i => dn(teams[i])),
  playoffs
}
const outPath = 'season2026/seasons/' + key + '.json'
writeFileSync(outPath, JSON.stringify(outData))
console.log('wrote', outPath, 'L', L, 'days', matchdays.length, 'bytes', JSON.stringify(outData).length, 'elapsed', ((Date.now() - t0) / 1000).toFixed(1) + 's')
console.log('reg order   ', finalOrder.map(i => dn(teams[i])).join(' '))
console.log('official    ', officialOrder.map(i => dn(teams[i])).join(' '))
console.log('poNote      ', poNote)
console.log('playoffs    ', playoffs.map(p => p.stage + ' ' + teams[p.a] + ' ' + p.mw.join(':') + ' ' + teams[p.b] + ' -> ' + teams[p.w]).join(' | '))
