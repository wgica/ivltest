import { readFileSync } from 'node:fs'
const cur = JSON.parse(readFileSync('data/ivl_2026-summer_matches.json', 'utf8'))
const teams = cur.teams.slice(), N = teams.length
const idx = new Map(teams.map((t, i) => [t, i]))
const reg = cur.matches.filter(m => m.stage === '常规赛' && m.finished)
  .sort((a, b) => a.datetime === b.datetime ? (a.no || 0) - (b.no || 0) : (a.datetime < b.datetime ? -1 : 1))
const wins = new Array(N).fill(0), played = new Array(N).fill(0)
let a = 0, b = 0, c = 0, n = 0
for (const m of reg) {
  const ia = idx.get(m.teamA), ib = idx.get(m.teamB)
  const y = m.winner === m.teamA ? 1 : 0
  if (played[ia] > 0 && played[ib] > 0 && wins[ia] !== wins[ib]) {
    if ((wins[ia] > wins[ib]) === (y === 1)) a++
    n++
  }
  wins[m.winner === m.teamA ? ia : ib]++; played[ia]++; played[ib]++
  // home/away baseline: team listed first wins?
  if (y === 1) b++
  if (m.mapWins.a !== m.mapWins.b) { if ((m.mapWins.a > m.mapWins.b) === (y === 1)) c++ }
}
console.log('record-baseline acc', (a / n).toFixed(3), 'n=' + n)
console.log('first-listed wins rate', (b / reg.length).toFixed(3))
console.log('mapWins predicts winner', (c / reg.length).toFixed(3))
const rd = JSON.parse(readFileSync('season2026/replay-data.json', 'utf8'))
console.log('teams', rd.teams.map(t => t.name + '(' + t.prior + ')').join(' '))
for (const k of [0, 10, 30, 60, 90]) {
  const row = rd.forecast[k].map((f, i) => teams[i] + ' 前四' + (f[0] / 10).toFixed(0) + '% 均名次' + (f[4] / 10).toFixed(1) + ' 均胜' + (f[5] / 10).toFixed(1))
  console.log('--- step', k, '\n  ' + row.join('\n  '))
}
