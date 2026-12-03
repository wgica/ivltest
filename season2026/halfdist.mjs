import { readFileSync } from 'node:fs'
const cur = JSON.parse(readFileSync('data/ivl_2026-summer_matches.json', 'utf8'))
const reg = cur.matches.filter(m => m.stage === '常规赛' && m.finished)
const half = new Map(); let maps = 0, draws = 0
const mapPts = new Map()
for (const m of reg) for (const mp of m.maps) {
  maps++
  const tot = [mp.a, mp.b]
  mapPts.set(tot[0] + ':' + tot[1], (mapPts.get(tot[0] + ':' + tot[1]) || 0) + 1)
  if (mp.winner === 'draw') draws++
  for (const h of mp.halves) { const k = h.a + ':' + h.b; half.set(k, (half.get(k) || 0) + 1) }
}
console.log('maps', maps, 'drawRate', (draws / maps).toFixed(3), 'halves', [...half.values()].reduce((a, b) => a + b, 0))
console.log('half dist', [...half.entries()].sort((a, b) => b[1] - a[1]).map(([k, v]) => k + '=' + (v / maps / 2).toFixed(3)).join(' '))
console.log('map point pairs', [...mapPts.entries()].sort((a, b) => b[1] - a[1]).slice(0, 14).map(([k, v]) => k + '=' + v).join(' '))
const ot = reg.flatMap(m => m.maps.filter(x => x.overtime))
console.log('OT maps', ot.length, 'sample', ot.slice(0, 6).map(x => x.no + ':' + x.a + '-' + x.b + (x.winner === 'draw' ? 'D' : x.winner)).join(' '))
// per-match mapCount for non-OT-only matches
const mc = new Map(); for (const m of reg) { const c = m.mapCount; mc.set(c, (mc.get(c) || 0) + 1) }
console.log('mapCount', [...mc.entries()].map(([k, v]) => k + ':' + v).join(' '))
