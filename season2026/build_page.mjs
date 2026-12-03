import { readFileSync, writeFileSync } from 'node:fs'
const tpl = readFileSync('season2026/page.template.html', 'utf8')
const data = JSON.parse(readFileSync('season2026/replay-data.json', 'utf8'))
const json = JSON.stringify(data)
if (!tpl.includes('__DATA_JSON__')) throw new Error('placeholder missing')
const out = tpl.replace('__DATA_JSON__', json)
writeFileSync('season2026/index.html', out)
console.log('wrote season2026/index.html', (out.length / 1024).toFixed(1) + 'KB')