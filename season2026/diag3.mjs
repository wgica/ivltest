import { readFileSync } from 'node:fs'
const cur = JSON.parse(readFileSync('data/ivl_2026-summer_matches.json', 'utf8'))
const teams = cur.teams.slice(), N = teams.length
const idx = new Map(teams.map((t, i) => [t, i]))
const reg = cur.matches.filter(m => m.stage === '常规赛' && m.finished)
function btFit(matches, iters = 400) {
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
      nr[i] = dsum > 0 ? (wsum + 0.5) / (dsum + 0.25) : r[i]
    }
    let ls = 0; for (let i = 0; i < N; i++) ls += Math.log(nr[i])
    const g = Math.exp(ls / N); for (let i = 0; i < N; i++) r[i] = nr[i] / g
  }
  return Array.from(r, v => Math.log(v))
}
for (const k of [10, 30, 60, 80]) {
  const th = btFit(reg.slice(0, k))
  const m = th.reduce((a, b) => a + b, 0) / N
  console.log('--- k=' + k, teams.map((t, i) => t + ':' + (th[i] - m).toFixed(2)).join(' '))
  for (const x of reg.slice(k, k + 5)) {
    const ia = idx.get(x.teamA), ib = idx.get(x.teamB)
    const p = 1 / (1 + Math.exp(-((th[ia] - m) - (th[ib] - m))))
    console.log('   ', x.teamA, 'vs', x.teamB, 'pA', p.toFixed(3), 'winner', x.winner, 'wonByA', x.winner === x.teamA)
  }
}
