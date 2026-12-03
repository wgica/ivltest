import { readFileSync, writeFileSync } from 'node:fs'

const tpl = readFileSync('season2026/page.light.template.html', 'utf8')
const data = JSON.parse(readFileSync('season2026/replay-data.json', 'utf8'))
if (!tpl.includes('__DATA_JSON__')) throw new Error('placeholder missing')

const NAV = [
  { short: '2026夏', file: 'ivl_2026_summer_replay.html' },
  { short: '2025秋', file: 'ivl_2025_autumn_replay.html' },
  { short: '2025夏', file: 'ivl_2025_summer_replay.html' },
  { short: '2024秋', file: 'ivl_2024_autumn_replay.html' },
]
const nav = NAV.map(n => '<a href="' + n.file + '"' + (n.file === 'ivl_2026_summer_replay.html' ? ' class="on"' : '') + '>' + n.short + '</a>').join('')

const out = tpl.replace('__NAV__', nav).replace('__DATA_JSON__', JSON.stringify(data))
writeFileSync('cpp/out/ivl_2026_summer_replay.html', out)
console.log('wrote cpp/out/ivl_2026_summer_replay.html', (out.length / 1024).toFixed(1) + 'KB')
