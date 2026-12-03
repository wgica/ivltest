import { readFileSync, writeFileSync } from 'node:fs'
import { SEASONS } from './seasons.mjs'

const tpl = readFileSync('season2026/page.season.template.html', 'utf8')
if (!tpl.includes('__DATA_JSON__')) throw new Error('placeholder __DATA_JSON__ missing')

// 导航：2026 夏季赛（已交付）+ 本批三个赛季
const NAV = [
  { short: '2026夏', file: 'ivl_2026_summer_replay.html' },
  { short: '2025秋', file: 'ivl_2025_autumn_replay.html' },
  { short: '2025夏', file: 'ivl_2025_summer_replay.html' },
  { short: '2024秋', file: 'ivl_2024_autumn_replay.html' },
]
const SIGN = '数据：IVL 官方赛程与积分接口 · 队色取自官方队徽代表色（2024–2026 夏季赛官网队名缩写为 GW，2026 秋季赛起改名 ASC，本页按当时名称显示 GW） · 预测为演示用启发式模型，非官方预测 · 空格播放/暂停，← → 单场步进'

function fill(key) {
  const S = SEASONS[key]
  const D = JSON.parse(readFileSync('season2026/seasons/' + key + '.json', 'utf8'))
  const L = D.L, days = D.days
  const first = D.matches[0].d, last = D.matches[D.matches.length - 1].d
  const perDay = Math.round(L / days)
  const md1 = Math.max(1, Math.round(days / 3)), md2 = Math.max(2, Math.round((days * 2) / 3))
  const ticks = '<span>' + first + ' 揭幕</span><span>第 ' + md1 + ' 比赛日</span><span>第 ' + md2 + ' 比赛日</span><span>' + last + ' 收官</span>'
  const nav = NAV.map(n => '<a href="' + n.file + '"' + (n.file === S.file ? ' class="on"' : '') + '>' + n.short + '</a>').join('')
  const out = tpl
    .replace(/__TITLE__/g, S.title)
    .replace(/__SUBTITLE__/g, S.subtitle)
    .replace(/__NAV__/g, nav)
    .replace(/__L__/g, String(L))
    .replace(/__DAYS__/g, String(days))
    .replace(/__PERDAY__/g, String(perDay))
    .replace(/__TICKS__/g, ticks)
    .replace(/__SIGN__/g, SIGN)
    .replace('__DATA_JSON__', JSON.stringify(D))
  writeFileSync('cpp/out/' + S.file, out)
  console.log('wrote cpp/out/' + S.file, (out.length / 1024).toFixed(1) + 'KB', 'L', L, 'days', days, 'ticks', first + '→' + last, 'perDay', perDay)
  return S.file
}

const keys = process.argv.slice(2)
const list = keys.length ? keys : Object.keys(SEASONS)
for (const k of list) {
  if (!SEASONS[k]) { console.error('unknown season', k, Object.keys(SEASONS)); process.exit(1) }
  fill(k)
}
