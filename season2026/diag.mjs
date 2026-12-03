import { readFileSync } from 'node:fs'
const cur = JSON.parse(readFileSync('data/ivl_2026-summer_matches.json', 'utf8'))
const teams = cur.teams.slice(), N = teams.length
const idx = new Map(teams.map((t, i) => [t, i]))
const reg = cur.matches.filter(m => m.stage === '常规赛' && m.finished)
function btFit(matches, iters = 300) {
  const W = new Float64Array(N * N), G = new Float64Array(N * N), n = new Float64Array(N)
  for (const m of matches) {
    const a = idx.get(m.teamA), b = idx.get(m.teamB)
    for (const mp of m.maps) {
      if (mp.winner === 'draw') continue
      const w = mp.winner === 'A' ? a : b, l = mp.winner === 'A' ? b : a
      W[w * N + l]++; G[w * N + l]++; G[l * N + w]++; n[w]++; n[l]++
    }
  }
  const r = new Float64Array(N).fill(1)
  for (let it = 0; it < iters; it++) {
    const nr = new Float64Array(N)
    for (let i = 0; i < N; i++) {
      let wsum = 0, dsum = 0
      for (let j = 0; j < N; j++) { if (i === j) continue; wsum += W[i * N + j]; dsum += G[i * N + j] / (r[i] + r[j]) }
      nr[i] = dsum > 0 ? wsum / dsum : r[i]
    }
    let ls = 0; for (let i = 0; i < N; i++) ls += Math.log(nr[i])
    const g = Math.exp(ls / N); for (let i = 0; i < N; i++) r[i] = nr[i] / g
  }
  return { theta: Array.from(r, v => Math.log(v)), n }
}
const f = btFit(reg)
console.log('team     theta  n   mapW  mapL  rate')
for (let i = 0; i < N; i++) {
  let w = 0, l = 0
  for (const m of reg) { const a = idx.get(m.teamA), b = idx.get(m.teamB); if (a !== i && b !== i) continue
    for (const mp of m.maps) { if (mp.winner === 'draw') continue; if ((mp.winner === 'A') === (a === i)) w++; else l++ } }
  console.log(teams[i].padEnd(8), f.theta[i].toFixed(3).padStart(6), String(f.n[i]).padStart(4), String(w).padStart(4), String(l).padStart(5), (w / (w + l)).toFixed(3))
}
