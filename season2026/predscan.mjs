import { readFileSync } from 'node:fs'
const cur = JSON.parse(readFileSync('data/ivl_2026-summer_matches.json', 'utf8'))
const teams = cur.teams.slice(), N = teams.length
const idx = new Map(teams.map((t, i) => [t, i]))
const reg = cur.matches.filter(m => m.stage === '常规赛' && m.finished)
  .sort((a, b) => a.datetime === b.datetime ? (a.no || 0) - (b.no || 0) : (a.datetime < b.datetime ? -1 : 1))

console.log('=== 3-map 1-1-1 matches (points totals) ===')
let shown = 0
for (const m of reg) {
  let wa = 0, wb = 0, dr = 0
  for (const mp of m.maps) { if (mp.winner === 'draw') dr++; else if (mp.winner === 'A') wa++; else wb++ }
  if (m.mapCount === 3 && wa === 1 && wb === 1 && dr === 1 && shown < 6) {
    shown++
    console.log(m.date, m.teamA, 'vs', m.teamB, 'pts', m.points.a + ':' + m.points.b, 'maps', m.maps.map(x => x.a + ':' + x.b + '=' + x.winner).join(' '), 'win', m.winner)
  }
}

// predictor scan
function strength(kind, k) {
  const W = new Array(N).fill(0), L = new Array(N).fill(0), MW = new Array(N).fill(0), ML = new Array(N).fill(0), P = new Array(N).fill(0)
  for (let i = 0; i < k; i++) {
    const m = reg[i], ia = idx.get(m.teamA), ib = idx.get(m.teamB)
    P[ia]++; P[ib]++
    if (m.winner === m.teamA) { W[ia]++; L[ib]++ } else { W[ib]++; L[ia]++ }
    MW[ia] += m.mapWins.a; ML[ia] += m.mapWins.b; MW[ib] += m.mapWins.b; ML[ib] += m.mapWins.a
  }
  const s = new Array(N).fill(0)
  for (let i = 0; i < N; i++) {
    if (kind === 'wins') s[i] = P[i] ? (W[i] - L[i]) / P[i] : 0
    else if (kind === 'nw') s[i] = P[i] ? (MW[i] - ML[i]) / P[i] : 0
    else if (kind === 'wpct') s[i] = (MW[i] + ML[i]) ? (MW[i] - ML[i]) / (MW[i] + ML[i]) : 0
  }
  return s
}
for (const kind of ['wins', 'nw', 'wpct']) {
  let bestRow = null
  for (const beta of [0.2, 0.4, 0.6, 0.8, 1.0, 1.4, 2.0, 3.0]) {
    let ll = 0
    for (let k = 1; k < reg.length; k++) {
      const s = strength(kind, k)
      const ia = idx.get(reg[k].teamA), ib = idx.get(reg[k].teamB)
      const p = 1 / (1 + Math.exp(-beta * (s[ia] - s[ib])))
      const y = reg[k].winner === reg[k].teamA ? 1 : 0
      const q = Math.min(0.97, Math.max(0.03, p))
      ll -= y * Math.log(q) + (1 - y) * Math.log(1 - q)
    }
    const row = { kind, beta, ll: ll / (reg.length - 1) }
    if (!bestRow || row.ll < bestRow.ll) bestRow = row
  }
  console.log('best for', kind, JSON.stringify(bestRow))
}
