import { readFileSync } from 'node:fs'
const d = JSON.parse(readFileSync('data/ivl_2026-summer_matches.json', 'utf8'))
const ms = d.matches.filter(m => m.finished)
console.log('matches', ms.length, 'mapCount dist', JSON.stringify(ms.reduce((a, m) => (a[m.mapCount] = (a[m.mapCount] || 0) + 1, a), {})))
// count overtime-flagged maps by index
const byNo = {}
for (const m of ms) for (const mp of m.maps) {
  const key = 'no' + mp.no
  byNo[key] = byNo[key] || { n: 0, ot: 0, w: { A: 0, B: 0, D: 0 } }
  byNo[key].n++
  if (mp.overtime) byNo[key].ot++
  byNo[key].w[mp.winner === 'draw' ? 'D' : mp.winner]++
}
console.log(JSON.stringify(byNo))
// per team breakdown: maps 1-3 vs 4+
const off = new Map(d.standings.map(o => [o.team, o.official]))
const t = new Map(d.teams.map(n => [n, { mw123: 0, ml123: 0, md123: 0, mw4: 0, ml4: 0, md4: 0, mwAll: 0, mlAll: 0, mdAll: 0 }]))
for (const m of ms) for (const mp of m.maps) {
  const A = t.get(m.teamA), B = t.get(m.teamB)
  const w = mp.winner
  const target = mp.overtime ? '4' : '123'
  const bump = (rec, side) => {
    if (side === 'A') { rec['mw' + target]++; rec.mwAll++ }
    else if (side === 'B') { rec['ml' + target]++; rec.mlAll++ }
    else { rec['md' + target]++; rec.mdAll++ }
  }
  // record from each team's perspective
  if (w === 'A') { A['mw' + target]++; A.mwAll++; B['ml' + target]++; B.mlAll++ }
  else if (w === 'B') { B['mw' + target]++; B.mwAll++; A['ml' + target]++; A.mlAll++ }
  else { A['md' + target]++; A.mdAll++; B['md' + target]++; B.mdAll++ }
}
console.log('team  mw123 ml123 md123 | mw4 ml4 md4 | OFF mw ml md nw dc | nw123 nwall')
for (const [name, r] of t) {
  const o = off.get(name)
  console.log(name.padEnd(7), r.mw123, r.ml123, r.md123, '|', r.mw4, r.ml4, r.md4, '|', o.mapWin, o.mapLose, o.mapDraw, o.mapWinDiff, o.eqRecord, '|', r.mw123 - r.ml123, r.mwAll - r.mlAll)
}
