import { readFileSync } from 'node:fs'
const cur = JSON.parse(readFileSync('data/ivl_2026-summer_matches.json', 'utf8'))
const prev = JSON.parse(readFileSync('data/ivl_2025-autumn_matches.json', 'utf8'))
const teams = cur.teams.slice(), N = teams.length
const idx = new Map(teams.map((t, i) => [t, i]))
const reg = cur.matches.filter(m => m.stage === '常规赛' && m.finished)
const prevReg = prev.matches.filter(m => m.stage === '常规赛' && m.finished)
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
      nr[i] = dsum > 0 ? (wsum + 0.5) / (dsum + 0.5 * 2 / (r[i] + 1)) : r[i]
    }
    let ls = 0; for (let i = 0; i < N; i++) ls += Math.log(nr[i])
    const g = Math.exp(ls / N); for (let i = 0; i < N; i++) r[i] = nr[i] / g
  }
  return Array.from(r, v => Math.log(v))
}
const priorRaw = btFit(prevReg)
const pm = priorRaw.reduce((a, b) => a + b, 0) / N
const priorTh = priorRaw.map(v => v - pm)
console.log('prior', teams.map((t, i) => t + ':' + priorTh[i].toFixed(2)).join(' '))
const fits = []
for (let k = 0; k <= reg.length; k++) { const th = btFit(reg.slice(0, k)); const m = th.reduce((a, b) => a + b, 0) / N; fits.push(th.map(v => v - m)) }
console.log('step1 ', fits[1].map(v => v.toFixed(2)).join(','))
console.log('step10', fits[10].map(v => v.toFixed(2)).join(','))
console.log('step45', fits[45].map(v => v.toFixed(2)).join(','))
console.log('step90', fits[90].map(v => v.toFixed(2)).join(','))
for (const W0 of [0.5, 2, 4, 6, 10, 16, 30, 60]) {
  let ll = 0, brier = 0, hit = 0
  for (let k = 0; k < reg.length; k++) {
    const th = new Array(N)
    for (let i = 0; i < N; i++) th[i] = (W0 * priorTh[i] + k * fits[k][i]) / (W0 + k)
    const ia = idx.get(reg[k].teamA), ib = idx.get(reg[k].teamB)
    const p = 1 / (1 + Math.exp(-(th[ia] - th[ib])))
    const y = reg[k].winner === reg[k].teamA ? 1 : 0
    const q = Math.min(0.97, Math.max(0.03, p))
    ll -= y * Math.log(q) + (1 - y) * Math.log(1 - q)
    brier += (p - y) ** 2
    hit += ((p > 0.5) === (y === 1)) ? 1 : 0
  }
  console.log('W0', String(W0).padStart(4), 'logloss', (ll / reg.length).toFixed(4), 'Brier', (brier / reg.length).toFixed(4), 'acc', (hit / reg.length).toFixed(3))
}
