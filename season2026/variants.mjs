import { readFileSync } from 'node:fs'
const d = JSON.parse(readFileSync('data/ivl_2026-summer_matches.json', 'utf8'))
const ms = d.matches.filter(m => m.finished)
const off = new Map(d.standings.map(o => [o.team, o.official]))
function build({ scope, nwMode, dcMode }) {
  const t = new Map(d.teams.map(n => [n, { n, p: 0, w: 0, l: 0, mw: 0, ml: 0, md: 0, nw: 0, dc: 0 }]))
  for (const m of ms) {
    if (scope === 'reg' && m.stage !== '常规赛') continue
    const A = t.get(m.teamA), B = t.get(m.teamB)
    A.p++; B.p++
    const aWon = m.winner === m.teamA
    if (aWon) { A.w++; B.l++ } else { B.w++; A.l++ }
    A.mw += m.mapWins.a; A.ml += m.mapWins.b; B.mw += m.mapWins.b; B.ml += m.mapWins.a
    A.md += m.draws; B.md += m.draws
    let a123 = 0, b123 = 0, dr123 = 0, aAll = 0, bAll = 0, drAll = 0
    for (const mp of m.maps) {
      if (mp.winner === 'A') aAll++; else if (mp.winner === 'B') bAll++; else drAll++
      if (mp.overtime) continue
      if (mp.winner === 'A') a123++; else if (mp.winner === 'B') b123++; else dr123++
    }
    const a = nwMode === 'all' ? aAll : a123, b = nwMode === 'all' ? bAll : b123
    A.nw += a - b; B.nw -= a - b
    const dr = dcMode === 'all' ? drAll : dr123
    A.dc += aWon ? -dr : dr; B.dc -= aWon ? -dr : dr
  }
  return t
}
for (const scope of ['all', 'reg']) for (const nwMode of ['123', 'all']) for (const dcMode of ['123', 'all']) {
  const t = build({ scope, nwMode, dcMode })
  let bad = 0
  const detail = []
  for (const [name, od] of off) {
    const x = t.get(name)
    const bads = [['nw', x.nw, od.mapWinDiff], ['dc', x.dc, od.eqRecord], ['mw', x.mw, od.mapWin], ['md', x.md, od.mapDraw]].filter(([, v, e]) => v !== e)
    if (bads.length) { bad++; detail.push(name + ':' + bads.map(([k, v, e]) => k + ' ' + v + '/' + e).join(' ')) }
  }
  console.log(scope, nwMode, dcMode, 'bad', bad, detail.slice(0, 3).join(' | '))
}
