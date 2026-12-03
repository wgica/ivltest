import { readFileSync } from 'node:fs'
const d = JSON.parse(readFileSync('data/ivl_2026-summer_matches.json', 'utf8'))
const ms = d.matches.filter(m => m.finished)
const t = new Map(d.teams.map(n => [n, { n, p: 0, w: 0, l: 0, mw: 0, ml: 0, md: 0, nw: 0, dc: 0 }]))
for (const m of ms) {
  const A = t.get(m.teamA), B = t.get(m.teamB)
  A.p++; B.p++
  const aWon = m.winner === m.teamA
  if (aWon) { A.w++; B.l++ } else { B.w++; A.l++ }
  A.mw += m.mapWins.a; A.ml += m.mapWins.b; B.mw += m.mapWins.b; B.ml += m.mapWins.a
  A.md += m.draws; B.md += m.draws
  let a = 0, b = 0, dr = 0
  for (const mp of m.maps) { if (mp.overtime) continue; if (mp.winner === 'A') a++; else if (mp.winner === 'B') b++; else dr++ }
  A.nw += a - b; B.nw -= a - b
  A.dc += aWon ? -dr : dr
  B.dc -= aWon ? -dr : dr
}
let bad = 0
for (const o of d.standings) {
  const x = t.get(o.team), od = o.official
  const pairs = [['played', x.p, od.played], ['win', x.w, od.win], ['lose', x.l, od.lose], ['mapWin', x.mw, od.mapWin], ['mapLose', x.ml, od.mapLose], ['mapDraw', x.md, od.mapDraw], ['nw', x.nw, od.mapWinDiff], ['dc', x.dc, od.eqRecord]]
  const bads = pairs.filter(([, v, e]) => v !== e)
  if (bads.length) { bad++; console.log(o.team, bads.map(([k, v, e]) => k + ' ' + v + '/' + e).join(' ')) }
  else console.log(o.team, 'OK rank', o.rank)
}
console.log('mismatchTeams', bad)
