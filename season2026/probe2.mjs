import { readFileSync } from 'node:fs'
const d = JSON.parse(readFileSync('data/ivl_2026-summer_matches.json', 'utf8'))
const ms = d.matches.filter(m => m.finished)
const two = ms.filter(m => m.mapCount === 2)
console.log('2-map count', two.length)
for (const m of two.slice(0, 6)) console.log(m.stage, m.teamA, m.points.a + ':' + m.points.b, m.teamB, 'w=' + m.winner, m.maps.map(x => x.a + '-' + x.b + (x.overtime ? 'OT' : '')).join(','), 'mapWins', JSON.stringify(m.mapWins))
// ranking keys
function rank(keyFn) {
  const t = new Map(d.teams.map(n => [n, { n, p: 0, w: 0, l: 0, nw123: 0, dc123: 0, nwAll: 0, dcAll: 0, mw: 0, ml: 0 }]))
  for (const m of ms) {
    const A = t.get(m.teamA), B = t.get(m.teamB)
    A.p++; B.p++
    const aWon = m.winner === m.teamA
    if (aWon) { A.w++; B.l++ } else { B.w++; A.l++ }
    let a123 = 0, b123 = 0, aAll = 0, bAll = 0, dr = 0, drAll = 0
    for (const mp of m.maps) {
      const isA = mp.winner === 'A', isB = mp.winner === 'B'
      if (isA) aAll++; else if (isB) bAll++
      if (mp.winner === 'draw') drAll++
      if (!mp.overtime) { if (isA) a123++; else if (isB) b123++; else dr++ }
    }
    A.nw123 += a123 - b123; B.nw123 -= a123 - b123
    A.nwAll += aAll - bAll; B.nwAll -= aAll - bAll
    A.dc123 += aWon ? -dr : dr; B.dc123 -= aWon ? -dr : dr
    A.dcAll += aWon ? -drAll : drAll; B.dcAll -= aWon ? -drAll : drAll
    A.mw += m.mapWins.a; A.ml += m.mapWins.b; B.mw += m.mapWins.b; B.ml += m.mapWins.a
  }
  return [...t.values()].sort(keyFn)
}
const officialOrder = [...d.standings].sort((a, b) => a.rank - b.rank).map(s => s.team)
const keys = {
  'win,nw123,dc123': (x, y) => (y.w - x.w) || (y.nw123 - x.nw123) || (x.dc123 - y.dc123),
  'win,nwAll,dcAll': (x, y) => (y.w - x.w) || (y.nwAll - x.nwAll) || (x.dcAll - y.dcAll),
  'win,nwAll,dc123': (x, y) => (y.w - x.w) || (y.nwAll - x.nwAll) || (x.dc123 - y.dc123),
  'win,nw123,dcAll': (x, y) => (y.w - x.w) || (y.nw123 - x.nw123) || (x.dcAll - y.dcAll),
}
console.log('official order:', officialOrder.join(' '))
for (const [name, fn] of Object.entries(keys)) {
  const order = rank(fn).map(r => r.n)
  console.log(name.padEnd(18), order.join(' '), order.join() === officialOrder.join() ? 'MATCH' : 'DIFF')
}
