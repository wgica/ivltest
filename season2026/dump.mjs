import { readFileSync } from 'node:fs'
const d = JSON.parse(readFileSync('data/ivl_2026-summer_matches.json', 'utf8'))
const ms = d.matches.filter(m => m.finished)
const t = new Map(d.teams.map(n => [n, { n, p: 0, w: 0, l: 0, mw: 0, ml: 0, md: 0, nw: 0, dc: 0, ot: 0, otw: 0, otl: 0, pts: 0 }]))
for (const m of ms) {
  const A = t.get(m.teamA), B = t.get(m.teamB)
  A.p++; B.p++
  const aWon = m.winner === m.teamA
  if (aWon) { A.w++; B.l++ } else { B.w++; A.l++ }
  A.mw += m.mapWins.a; A.ml += m.mapWins.b; B.mw += m.mapWins.b; B.ml += m.mapWins.a
  A.md += m.draws; B.md += m.draws
  let a = 0, b = 0, dr = 0
  for (const mp of m.maps) {
    if (mp.overtime) { A.ot++; B.ot++; if (mp.winner === 'A') { A.otw++; B.otl++ } else if (mp.winner === 'B') { B.otw++; A.otl++ } ; continue }
    if (mp.winner === 'A') a++; else if (mp.winner === 'B') b++; else dr++
  }
  A.nw += a - b; B.nw -= a - b
  A.dc += aWon ? -dr : dr; B.dc -= aWon ? -dr : dr
}
console.log('team  played win lose | mw ml md nw dc ot | OFFICIAL mw ml md diff eq ot')
for (const o of d.standings) {
  const x = t.get(o.team), od = o.official
  console.log(o.team.padEnd(7), x.p, x.w, x.l, '|', x.mw, x.ml, x.md, x.nw, x.dc, x.ot, x.otw + '/' + x.otl, '|', od.mapWin, od.mapLose, od.mapDraw, od.mapWinDiff, od.eqRecord, od.overtime)
}
