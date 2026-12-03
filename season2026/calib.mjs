import { readFileSync } from 'node:fs'
const cur = JSON.parse(readFileSync('data/ivl_2026-summer_matches.json', 'utf8'))
const prev = JSON.parse(readFileSync('data/ivl_2025-autumn_matches.json', 'utf8'))
const teams = cur.teams.slice(), N = teams.length
const idx = new Map(teams.map((t, i) => [t, i]))
const reg = cur.matches.filter(m => m.stage === '常规赛' && m.finished)
  .sort((a, b) => a.datetime === b.datetime ? (a.no || 0) - (b.no || 0) : (a.datetime < b.datetime ? -1 : 1))
const prevReg = prev.matches.filter(m => m.stage === '常规赛' && m.finished)
function btFit(matches, iters = 30) {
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
    for (let i = 0; i < N; i++) {
      let num = 1 + n[i] * 0.05, den = 0
      for (let j = 0; j < N; j++) { if (i === j) continue; num += W[i * N + j]; den += G[i * N + j] * (r[i] / (r[i] + r[j])) }
      den += 1 + n[i] * 0.05
      r[i] = r[i] * Math.pow(num / den, 0.7)
    }
    let ls = 0; for (let i = 0; i < N; i++) ls += Math.log(r[i])
    const g = Math.exp(ls / N); for (let i = 0; i < N; i++) r[i] /= g
  }
  return { th: Array.from(r, v => Math.log(v)), n }
}
const pf = btFit(prevReg)
{ const m = pf.th.reduce((a, b) => a + b, 0) / N; for (let i = 0; i < N; i++) pf.th[i] -= m }
const fits = []
for (let k = 0; k <= reg.length; k++) fits.push(btFit(reg.slice(0, k)))
let best = null
for (const W0 of [4, 8, 14, 24, 40, 80]) for (const lam of [0.3, 0.4, 0.5, 0.6, 0.7, 0.85, 1.0]) {
  let ll = 0, br = 0, hit = 0
  for (let k = 0; k < reg.length; k++) {
    const th = new Array(N)
    for (let i = 0; i < N; i++) th[i] = (W0 * pf.th[i] + fits[k].n[i] * fits[k].th[i]) / (W0 + fits[k].n[i])
    const ia = idx.get(reg[k].teamA), ib = idx.get(reg[k].teamB)
    const p = 1 / (1 + Math.exp(-lam * (th[ia] - th[ib])))
    const y = reg[k].winner === reg[k].teamA ? 1 : 0
    const q = Math.min(0.97, Math.max(0.03, p))
    ll -= y * Math.log(q) + (1 - y) * Math.log(1 - q)
    br += (p - y) ** 2
    hit += ((p > 0.5) === (y === 1)) ? 1 : 0
  }
  const row = { W0, lam, ll: ll / reg.length, br: br / reg.length, hit: hit / reg.length }
  if (!best || row.ll < best.ll) best = row
  console.log('W0', String(W0).padStart(3), 'lam', lam.toFixed(2), 'logloss', row.ll.toFixed(4), 'Brier', row.br.toFixed(4), 'acc', row.hit.toFixed(3))
}
console.log('BEST', JSON.stringify(best))
