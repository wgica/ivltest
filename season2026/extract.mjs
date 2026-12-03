import { readFileSync, writeFileSync } from 'node:fs'
const html = readFileSync('season2026/index.html', 'utf8')
const m = html.match(/<script>([\s\S]*)<\/script>/)
writeFileSync('season2026/page.script.js', m[1])
console.log('script bytes', m[1].length)