import { readFileSync } from 'node:fs'
const cur = JSON.parse(readFileSync('data/ivl_2026-summer_matches.json', 'utf8'))
const reg = cur.matches.filter(m => m.stage === '常规赛' && m.finished)
const pat = new Map()
for (const m of reg) {
  let wa = 0, wb = 0, dr = 0
  for (const mp of m.maps) { if (mp.winner === 'draw') dr++; else if (mp.winner === 'A') wa++; else wb++ }
  const k = m.mapCount + '|' + wa + '-' + wb + '-' + dr
  pat.set(k, (pat.get(k) || 0) + 1)
}
console.log('pattern mapCount|wa-wb-draw count')
for (const [k, v] of [...pat.entries()].sort()) console.log('  ' + k + '  x' + v)
console.log('--- OT matches detail')
for (const m of reg) if (m.mapCount >= 4) {
  console.log(m.date, m.time, m.teamA, m.mapWins.a + '-' + m.mapWins.b, 'draws', m.draws, 'win', m.winner, 'maps', m.maps.map(x => (x.overtime ? 'OT' : '') + x.a + ':' + x.b + '=' + x.winner).join(' '))
}
