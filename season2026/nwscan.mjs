import { readFileSync } from 'node:fs'
const d = JSON.parse(readFileSync('data/ivl_2026-summer_matches.json', 'utf8'))
console.log('OFFICIAL ROW:', JSON.stringify(d.standings[0], null, 1).slice(0, 900))
const ms = d.matches.filter(m => m.finished)
const agg = new Map(d.teams.map(n => [n, { name: n, d123: 0, dAll: 0, otW: 0, otL: 0, otD: 0, pts: 0, w: 0, halfWins: 0, halfLoss: 0 }]))
for (const m of ms) {
  const A = agg.get(m.teamA), B = agg.get(m.teamB)
  for (const mp of m.maps) {
    const isOT = !!mp.overtime
    const aw = mp.winner === 'A' ? 1 : 0, bw = mp.winner === 'B' ? 1 : 0
    for (const [x, sgn] of [[A, 1], [B, -1]]) {
      if (isOT) { x.dAll += sgn * (aw - bw); x.otW += sgn * aw; x.otL += sgn * bw } else x.d123 += sgn * (aw - bw)
    }
    for (const h of mp.halves || []) for (const [x, sgn] of [[A, 1], [B, -1]]) {
      if (h.a > h.b) x.halfWins += sgn; else if (h.a < h.b) x.halfLoss += sgn
    }
  }
  A.pts += m.points.a - m.points.b; B.pts -= m.points.a - m.points.b
}
const f = {
  d123: x => x.d123, dAll: x => x.d123 + x.dAll, half: x => x.halfWins - x.halfLoss,
  ptsDiv5: x => Math.round(x.pts / 5), ptsDiv4: x => Math.round(x.pts / 4), ptsDiv10: x => Math.round(x.pts / 10),
}
for (const [k, fn] of Object.entries(f)) {
  const row = d.standings.map(o => { const x = agg.get(o.team); return o.team + ':' + fn(x) + '/' + o.official.mapWinDiff }).join(' ')
  const ok = d.standings.every(o => fn(agg.get(o.team)) === o.official.mapWinDiff)
  console.log((ok ? 'MATCH ' : 'diff  ') + k.padEnd(8), row)
}
