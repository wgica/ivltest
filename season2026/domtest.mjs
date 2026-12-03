import { readFileSync } from 'node:fs'
import vm from 'node:vm'

function El(tag) {
  const el = {
    tagName: tag, children: [], _text: '', _html: '', className: '', value: 0, scrollTop: 0, scrollHeight: 100,
    attrs: {}, listeners: {},
    classList: { add(){}, remove(){}, contains(){ return false } },
    style: { setProperty(k, v) { this[k] = v } },
    setAttribute(k, v) { this.attrs[k] = v },
    getAttribute(k) { return this.attrs[k] },
    appendChild(c) { this.children.push(c); return c },
    addEventListener(t, f) { (this.listeners[t] = this.listeners[t] || []).push(f) },
    getBoundingClientRect() { return { width: 1180, height: 150, top: 0, left: 0 } },
    clientHeight: 520, clientWidth: 900,
    get textContent() { return this._text },
    set textContent(v) { this._text = String(v) },
    get innerHTML() { return this._html },
    set innerHTML(v) { this._html = v },
    querySelector(sel) {
      const key = sel.replace(/^\./, '')
      if (!this._q) this._q = {}
      return this._q[key] || (this._q[key] = El('span'))
    }
  }
  return el
}
const ids = {}
const timers = []
global.document = {
  getElementById(id) { return ids[id] || (ids[id] = El('div')) },
  createElement(t) { return El(t) },
  querySelectorAll(sel) {
    if (sel === '.spd button') {
      const a = [El('button'), El('button'), El('button'), El('button')]
      a.forEach((b, i) => b.setAttribute('data-s', ['0.5', '1', '2', '4'][i]))
      return a
    }
    return []
  },
  addEventListener() {}
}
global.window = { addEventListener() {} }
global.location = { hash: '' }
global.requestAnimationFrame = (f) => { f() }
global.setTimeout = (f, ms) => { timers.push(f); return timers.length }
global.clearTimeout = () => { timers.length = 0 }
global.performance = { now: () => 0 }

const html = readFileSync('season2026/index.html', 'utf8')
for (const m of html.matchAll(/id="([A-Za-z0-9_]+)"/g)) ids[m[1]] = El('div')
const code = html.match(/<script>([\s\S]*)<\/script>/)[1]
vm.runInContext(code, vm.createContext(global), { filename: 'page.js' })

const board = ids['board'], rows = board.children
function snapshot() {
  const out = []
  for (const r of rows) {
    out.push({
      rank: +r.querySelector('.rk').textContent,
      name: r.querySelector('.tname').textContent,
      rec: r.querySelector('.rec').querySelector('.w').textContent + '-' + r.querySelector('.l').textContent,
      delta: r.querySelector('.rec') && r.querySelector('.delta').textContent,
      hit: / hit/.test(r.className),
      nw: r.querySelector('.nw').textContent,
      dc: r.querySelector('.dc').textContent,
      p: r.querySelector('.ptxt').textContent,
      cls: r.className,
      ty: parseFloat((r.style.transform || 'translateY(0)').replace(/[^0-9.\-]/g, '')) || 0
    })
  }
  out.sort((a, b) => a.rank - b.rank)
  return out
}
function dump(label) {
  console.log('== ' + label + '  kpi=' + ids['kMatch'].innerHTML.replace(/<[^>]+>/g, '') + ' day=' + ids['kDay'].innerHTML.replace(/<[^>]+>/g, '') + ' err=' + ids['kErr'].textContent)
  console.log('   meta: ' + ids['meta'].innerHTML.replace(/<[^>]+>/g, ' ').replace(/\s+/g, ' ').trim())
  console.log('   title: ' + ids['mTitle'].textContent + ' @ ' + ids['mTime'].textContent + ' | poHint=' + ids['poHint'].textContent)
  for (const r of snapshot()) console.log('   ' + String(r.rank).padStart(2) + ' ' + r.rec.padStart(5) + ' 净' + r.nw.padStart(4) + ' 平' + r.dc.padStart(4) + ' ' + r.p.padStart(5) + ' ' + r.cls.replace('row', '').padEnd(8) + ' y=' + r.ty.toFixed(1) + (r.hit ? ' HIT' : ''))
}
// pre-season
dump('init (step 0)')

// step through via slider to inspect mid-season states
const slider = ids['slider']
function goto(k) { slider.value = k; slider.listeners['input'][0]() }
for (const k of [15, 45, 72]) { goto(k); dump('slider step ' + k) }

// click play, pump timers to the end
goto(85)
ids['btnPlay'].listeners['click'][0]()
let pumps = 0
while (timers.length && pumps < 4000) { const f = timers.shift(); f(); pumps++ }
console.log('pumped', pumps, 'timers; btnPlay text =', ids['btnPlay'].textContent)
dump('after playback finished')

// restart then check
ids['btnRestart'].listeners['click'][0]()
dump('after restart')
// jump to end
ids['btnEnd'].listeners['click'][0]()
dump('after jumpEnd')
const poHtml = ids['poCard'].innerHTML
console.log('po rows:', (poHtml.match(/class="prow"/g) || []).length, 'champ:', /champ/.test(poHtml), 'winner text:', (poHtml.match(/who[^>]*>([^<]+)</) || [])[1])
console.log('traj paths:', (ids['traj'].innerHTML.match(/<path /g) || []).length, 'viewBox', ids['traj'].attrs.viewBox, 'labels:', (ids['traj'].innerHTML.match(/font-size="10" font-weight="600">([^<]+)</g) || []).length)
console.log('matchCard:', ids['mCard'].innerHTML.replace(/<[^>]+>/g, ' ').replace(/\s+/g, ' ').trim().slice(0, 220))
console.log('po status classes:', (poHtml.match(/class="n s-(\w)">([^<]+)/g) || []).map(function(s){ var m = s.match(/s-(\w)">([^<]+)/); return m[2] + ':' + m[1]; }).join(' '))
