import { readFileSync } from 'node:fs'
const cur = JSON.parse(readFileSync('data/ivl_2026-summer_matches.json', 'utf8'))
const teams = cur.teams.slice(), N = teams.length
const idx = new Map(teams.map((t, i) => [t, i]))
const reg = cur.matches.filter(m => m.stage === '常规赛' && m.finished)
function btFit(matches, iters = 200) {
  const W = new Float64Array(N * N), G = new Float64Array(N * N)
  for (const m of matches) {
    const a = idx.get(m.teamA), b = idx.get(m.teamB)
    for (const mp of m.maps) {
      if (mp.winner === 'draw') continue
      const w = mp.winner === 'A' ? a : b, l = mp.winner === 'A' ? b : a
      W[w * N + l]++; G[w * N + l]++; G[l * N + w]++
    }
  }
  const r = new Float64Array(N).fill(1)
  for (let it = 0; it < iters; it++) {
    const nr = new Float64Array(N)
    for (let i = 0; i < N; i++) {
      let wsum = 0, dsum = 0
      for (let j = 0; j < N; j++) { if (i === j) continue; wsum += W[i * N + j]; dsum += G[i * N + j] / (r[i] + r[j]) }
      nr[i] = dsum > 0 ? wsum / dsum : 1
    }
    let ls = 0; for (let i = 0; i < N; i++) ls += Math.log(nr[i])
    const g = Math.exp(ls / N); for (let i = 0; i < N; i++) r[i] = nr[i] / g
  }
  return Array.from(r, v => Math.log(v))
}
let hit = 0, n = 0
for (let k = 0; k < reg.length; k++) {
  const th = btFit(reg.slice(0, k))
  const m = reg[k]
  const ia = idx.get(m.teamA), ib = idx.get(m.teamB)
  const p = 1 / (1 + Math.exp(-(th[ia] - th[ib])))
  const yA = m.winner === m.teamA ? 1 : 0
  const ok = (p > 0.5) === (yA === 1)
  hit += ok ? 1 : 0; n++
  if (k < 12) console.log(k + 1, m.teamA, 'vs', m.teamB, 'pA=' + p.toFixed(3), 'winner=' + m.winner, 'mapWins', m.mapWins.a + '-' + m.mapWins.b, ok ? 'OK' : 'X', 'th', th[ia].toFixed(2), th[ib].toFixed(2))
}
console.log('hit', hit, '/', n)
