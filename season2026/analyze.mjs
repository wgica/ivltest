import { readFileSync } from 'node:fs'
const d = JSON.parse(readFileSync('data/ivl_2026-summer_matches.json', 'utf8'))
const rs = d.matches.filter(m => m.stage === '常规赛').sort((a,b)=>a.datetime.localeCompare(b.datetime))
console.log('regular count', rs.length, 'first', rs[0].datetime, 'last', rs.at(-1).datetime)
const ledger = new Map(d.teams.map(t => [t, { team:t, win:0, lose:0, nw:0, dc:0, played:0, maps:0 }]))
let mapW=0, mapD=0, mapL=0, otMaps=0, matchTie=0, drawsPerMatch={}
const mapWL={a:0,b:0,draw:0}, pts=[]
for (const m of rs) {
  const A = ledger.get(m.teamA), B = ledger.get(m.teamB)
  A.played++; B.played++
  const aWon = m.winner === m.teamA
  if (aWon) { A.win++; B.lose++ } else { B.win++; A.lose++ }
  let a=0,b=0,dr=0
  for (const mp of m.maps) {
    if (mp.overtime) { otMaps++; continue }
    if (mp.winner==='A') a++; else if (mp.winner==='B') b++; else dr++
  }
  A.nw += a-b; B.nw -= a-b
  const dcForA = aWon ? -dr : dr
  A.dc += dcForA; B.dc -= dcForA
  if (a===b) matchTie++
  drawsPerMatch[dr]=(drawsPerMatch[dr]||0)+1
  pts.push(m.points.a, m.points.b)
  for (const mp of m.maps) { if (mp.winner==='A') mapWL.a++; else if (mp.winner==='B') mapWL.b++; else mapWL.draw++ }
}
const rows=[...ledger.values()].sort((x,y)=> (y.win-x.win) || (y.nw-x.nw) || (y.dc-x.dc))
console.log('FINAL regular-season standings:')
for (const [i,r] of rows.entries()) console.log(String(i+1).padStart(2), r.team.padEnd(8), 'P'+r.played, 'W'+r.win, 'L'+r.lose, 'nw', r.nw, 'dc', r.dc)
console.log('map outcomes', mapWL, 'otMaps', otMaps)
console.log('drawsPerMatch', drawsPerMatch, 'matchTie(map diff 0)', matchTie)
pts.sort((x,y)=>x-y)
console.log('points min/median/max', pts[0], pts[Math.floor(pts.length/2)], pts.at(-1))
const days=[...new Set(rs.map(m=>m.date))]
console.log('match days', days.length, days[0], days.at(-1))
console.log('per-day counts', days.slice(0,12).map(dd=>dd+':'+rs.filter(m=>m.date===dd).length).join(' '))
console.log('points by match sample', rs.slice(0,5).map(m=>m.teamA+' '+m.points.a+':'+m.points.b+' '+m.teamB).join(' | '))
