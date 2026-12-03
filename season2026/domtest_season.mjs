import { readFileSync } from 'node:fs'
import vm from 'node:vm'

function El(tag) {
  const el = {
    tagName: tag, children: [], _text: '', _html: '', className: '', value: 0, scrollTop: 0, scrollHeight: 100,
    attrs: {}, listeners: {}, dataset: {},
    classList: { add(){}, remove(){}, contains(){ return false } },
    style: { setProperty(k, v) { this[k] = v } },
    setAttribute(k, v) { this.attrs[k] = v },
    getAttribute(k) { return this.attrs[k] },
    appendChild(c) { this.children.push(c); return c },
    addEventListener(t, f) { (this.listeners[t] = this.listeners[t] || []).push(f) },
    getBoundingClientRect() { return { width: 1180, height: 210, top: 0, left: 0 } },
    clientHeight: 520, clientWidth: 900,
    get textContent() { return this._text },
    set textContent(v) { this._text = String(v) },
    get innerHTML() { return this._html },
    set innerHTML(v) { this._html = v },
    querySelector(sel) {
      const key = sel.replace(/^\./, '')
      if (!this._q) this._q = {}
      if (!this._q[key]) {
        const e = El('span')
        if (this._html) {
          const m = new RegExp('class="[^"]*\\b' + key + '\\b[^"]*"[^>]*>([^<]*)').exec(this._html)
          if (m) e._text = m[1]
        }
        this._q[key] = e
      }
      return this._q[key]
    }
  }
  return el
}
const ids = {}
const timers = []
global.document = {
  getElementById(id) { return ids[id] || (ids[id] = El('div')) },
  createElement(t) {
    const e = El(t)
    e.classList = { _s: new Set(), add(c) { this._s.add(c); e.className = [...this._s].join(' ') }, remove(c) { this._s.delete(c) }, contains(c) { return this._s.has(c) } }
    return e
  },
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
global.setTimeout = (f) => { timers.push(f); return timers.length }
global.clearTimeout = () => { timers.length = 0 }
global.performance = { now: () => 0 }

const file = process.argv[2] || 'cpp/out/ivl_2026_summer_replay.html'
const html = readFileSync(file, 'utf8')
for (const m of html.matchAll(/id="([A-Za-z0-9_]+)"/g)) ids[m[1]] = El('div')
const code = html.match(/<script>([\s\S]*)<\/script>/)[1]
vm.runInContext(code, vm.createContext(global), { filename: 'page.js' })
console.log('script ran, board rows =', ids['board'].children.length)

const rows = ids['board'].children
function snap() {
  return rows.map((r) => ({
    rank: +r.querySelector('.rk').textContent,
    name: r.querySelector('.tname').textContent,
    rec: r.querySelector('.w').textContent + '-' + r.querySelector('.l').textContent,
    nw: r.querySelector('.nw').textContent,
    dc: r.querySelector('.dc').textContent,
    p: r.querySelector('.ptxt').textContent,
    st: r.querySelector('.st').textContent,
    chg: r.querySelector('.chg').textContent,
    tier: r.className.replace('row', '').replace(/\b(hit|lhit)\b/g, '').replace(/\s+/g, ' ').trim() || '-',
    mark: (/\blhit\b/.test(r.className) ? 'LOSE' : /(^|\s)hit(\s|$)/.test(r.className) ? 'WIN' : ''),
    dr: r.attrs['data-r'],
    y: parseFloat((r.style.transform || 'translateY(0)').replace(/[^0-9.\-]/g, '')) || 0
  })).sort((a, b) => a.rank - b.rank)
}
function dump(label) {
  console.log('== ' + label +
    ' | match=' + ids['kMatch'].innerHTML.replace(/<[^>]+>/g, '') +
    ' day=' + ids['kDay'].innerHTML.replace(/<[^>]+>/g, '') +
    ' lead=' + ids['kLead'].textContent + ' err=' + ids['kErr'].textContent)
  console.log('   title=' + ids['mTitle'].textContent + ' | ' + ids['mTime'].textContent + ' | po=' + ids['poHint'].textContent)
  for (const r of snap()) {
    console.log('   ' + String(r.rank).padStart(2) + ' r' + String(r.dr).padStart(2) + ' ' + r.name.padEnd(8) + r.rec.padStart(6) +
      ' nw' + r.nw.padStart(4) + ' dc' + r.dc.padStart(4) + ' p=' + r.p.padStart(5) + ' exp=' + r.st.padStart(5) +
      ' ' + r.tier.padEnd(4) + ' y=' + r.y.toFixed(1) + (r.mark ? ' [' + r.mark + ']' : '') + (r.chg ? ' ' + r.chg : ''))
  }
}
dump('step 0 (pre-season)')
const slider = ids['slider']
function goto(k) { slider.value = k; slider.listeners['input'][0]() }
const L = +(html.match(/id="slider"[^>]*max="(\d+)"/) || [])[1]
const picks = [1, Math.round(L / 2), L - 1]
for (const k of picks) { goto(k); dump('step ' + k) }
goto(L); dump('step ' + L + ' final')
console.log('markers @L:', snap().filter(r => r.mark).map(r => r.rank + ':' + r.mark).join(' ') || '(none)')
console.log('po rows:', (ids['poCard'].innerHTML.match(/class="prow"/g) || []).length,
  ' champ:', /champ/.test(ids['poCard'].innerHTML),
  ' who:', (ids['poCard'].innerHTML.match(/class="who"[^>]*>([^<]+)</) || [])[1],
  ' note:', (ids['poCard'].innerHTML.match(/class="note">([^<]+)</) || [])[1])
console.log('po rows text:')
console.log(ids['poCard'].innerHTML.split('<div class="prow">').slice(1).map((s) => '  ' + s.replace(/<[^>]+>/g, ' ').replace(/\s+/g, ' ').trim()).join('\n'))
console.log('po status classes:')
console.log(ids['poCard'].innerHTML.split('<div class="prow">').slice(1).map((s) => {
  const no = (s.match(/第 (\d+) 场/) || [])[1]
  const teams = [...s.matchAll(/class="n s-(\w)">([^<]+)</g)].map((m) => m[2] + ':' + m[1])
  return '  #' + no + ' ' + teams.join(' / ')
}).join('\n'))
console.log('pkey display:', ids['pkey'].style.display)
console.log('traj paths:', (ids['traj'].innerHTML.match(/<path /g) || []).length, 'viewBox', ids['traj'].attrs.viewBox)
console.log('matchCard:', ids['mCard'].innerHTML.replace(/<[^>]+>/g, ' ').replace(/\s+/g, ' ').trim().slice(0, 200))
console.log('mCard loser style hits:', (ids['mCard'].innerHTML.match(/class="mct[^"]*\blose\b/g) || []).length, 'winner style hits:', (ids['mCard'].innerHTML.match(/class="mct[^"]*\bwin\b/g) || []).length)
for (const k of picks.slice(0, 3)) {
  goto(k)
  const mk = snap().filter(r => r.mark)
  console.log('markers @' + k + ':', mk.map(r => r.rank + ':' + r.mark).join(' ') || '(none)')
}
ids['btnRestart'].listeners['click'][0]()
console.log('after restart step0 lead', ids['kLead'].textContent, 'po', ids['poHint'].textContent, 'rows', rows.length)
ids['btnPlay'].listeners['click'][0]()
for (let q = 1; q <= 4 && timers.length; q++) {
  timers.shift()()
  const mk = snap().filter(r => r.mark)
  console.log('play marker pump ' + q + ': ' + (mk.map(r => r.rank + '.' + r.name + ':' + r.mark).join(' ') || '(none)'))
}
let pumps = 0
while (timers.length && pumps < 6000) { const f = timers.shift(); f(); pumps++ }
console.log('played through, pumps', pumps, 'btn', ids['btnPlay'].textContent, 'final lead', ids['kLead'].textContent, 'po', ids['poHint'].textContent)
console.log('nav:', (html.match(/<div class="seasonnav">([\s\S]*?)<\/div>/) || [])[1].replace(/<[^>]+>/g, ' ').replace(/\s+/g, ' ').trim())
console.log('official rows:', (ids['officialTab'].innerHTML.match(/class="orow"/g) || []).length)
console.log(ids['officialTab'].innerHTML.split('<div class="orow">').slice(1).map((r) => '  ' + r.replace(/<[^>]+>/g, ' ').replace(/\s+/g, ' ').trim()).join('\n'))
console.log('OK')