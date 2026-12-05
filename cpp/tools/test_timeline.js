// 时间轴动画全量回归测试：
//   1. 校验 14 届 data/*.js 数据包的双模式帧数、行/列和 = simCount、可达性一致、收官帧确定性名次、冲刺期条件载荷
//   2. Node DOM shim 运行 index.html 前端脚本：切赛季 (fmt_8_4g / fmt_8_playin / fmt_6)、切双模式、
//      拖进度条、切指标、排序、视图切换、打开冲刺期条件弹窗，全程 0 异常

const fs = require('fs');
const path = require('path');
const vm = require('vm');
const { execFileSync } = require('child_process');

const TIMELINE_DIR = path.join(__dirname, '..', 'out', 'timeline');
const DATA_DIR = path.join(TIMELINE_DIR, 'data');
const INDEX_HTML = path.join(TIMELINE_DIR, 'index.html');

const EXPECTED_SEASONS = [
  '2026-autumn', '2026-summer', '2025-autumn', '2025-summer',
  '2024-autumn', '2024-summer', '2023-autumn', '2023-summer',
  '2022-autumn', '2022-summer', '2021-autumn', '2021-summer',
  '2020-autumn', '2020-summer',
];

let failures = 0;
const check = (name, ok, detail) => {
  if (!ok) failures++;
  console.log(`  [${ok ? 'PASS' : 'FAIL'}] ${name}${detail ? ' — ' + detail : ''}`);
};

// ---------- 1. 校验全部 14 届数据包 ----------
const bundles = {};
for (const id of EXPECTED_SEASONS) {
  const filePath = path.join(DATA_DIR, id + '.js');
  if (!fs.existsSync(filePath)) {
    check(`存在数据包 ${id}.js`, false, '文件缺失');
    continue;
  }
  const code = fs.readFileSync(filePath, 'utf8');
  let captured = null;
  const ctx = {
    window: {
      __IVL_TIMELINE_LOAD__: (sid, bundle) => {
        if (sid === id) captured = bundle;
      },
    },
  };
  vm.runInNewContext(code, ctx);
  bundles[id] = captured;
}
check('全部 14 届数据包存在且回调解析成功', Object.keys(bundles).length === 14, `${Object.keys(bundles).length}/14`);

for (const id of EXPECTED_SEASONS) {
  const b = bundles[id];
  if (!b) continue;
  const expectedGroups = b.format === 'fmt_8_4g' ? 4 : 3;
  let ok = b.teams.length === 10 && b.matches.length === 90 && b.groups.length === expectedGroups;
  let err = '';

  // 独立计算到终局的常规赛积分以校对 k=finished
  const finStandings = Array.from({ length: 10 }, (_, idx) => ({ idx, w: 0, l: 0, nw: 0, dc: 0 }));
  for (let i = 0; i < b.finished; i++) {
    const m = b.matches[i];
    if (m.w === 0) { finStandings[m.a].w++; finStandings[m.b].l++; }
    else { finStandings[m.b].w++; finStandings[m.a].l++; }
    finStandings[m.a].nw += m.nw; finStandings[m.b].nw -= m.nw;
    finStandings[m.a].dc += m.dc; finStandings[m.b].dc -= m.dc;
  }
  const sortedFin = finStandings.slice().sort((x, y) => (y.w - x.w) || (y.nw - x.nw) || (y.dc - x.dc) || (x.idx - y.idx));

  for (const modeName of ['rolling', 'prior', 'full']) {
    const mObj = b.modes[modeName];
    if (!mObj || mObj.frames.length !== b.finished + 1) {
      ok = false; err = `${modeName} 帧数异常`; break;
    }
    for (let k = 0; k <= b.finished && ok; k++) {
      const fr = mObj.frames[k];
      for (let t = 0; t < 10; t++) {
        let rowSum = 0;
        for (let p = 0; p < 10; p++) {
          const cnt = fr.rk[t][p];
          const reach = (fr.rc[t] >> p) & 1;
          if (!reach && cnt !== 0) {
            ok = false; err = `${modeName} k=${k} team=${t} rank=${p} 不可达却有命中 ${cnt}`; break;
          }
          rowSum += cnt;
        }
        if (!ok) break;
        if (rowSum !== b.simCount) {
          ok = false; err = `${modeName} k=${k} team=${t} 行和 ${rowSum} != ${b.simCount}`; break;
        }
      }
      for (let p = 0; p < 10 && ok; p++) {
        let colSum = 0;
        for (let t = 0; t < 10; t++) colSum += fr.rk[t][p];
        if (colSum !== b.simCount) {
          ok = false; err = `${modeName} k=${k} rank=${p} 列和 ${colSum} != ${b.simCount}`; break;
        }
      }
    }

    // 校验 rolling k=0 对称先验分布无查表偏移（10队均分 0-0 + 相同先验，胜者组概率应落在 35%~45%）
    if (ok && modeName === 'rolling') {
      const f0 = mObj.frames[0];
      for (let t = 0; t < 10; t++) {
        const top4Pct = (f0.rk[t][0] + f0.rk[t][1] + f0.rk[t][2] + f0.rk[t][3]) * 100 / b.simCount;
        let avgR = 0;
        for (let p = 0; p < 10; p++) avgR += f0.rk[t][p] * (p + 1);
        avgR /= b.simCount;
        if (top4Pct < 35 || top4Pct > 45 || avgR < 5.1 || avgR > 5.9) {
          ok = false;
          err = `rolling k=0 ${b.teams[t].name} 对称性破坏 (top4=${top4Pct.toFixed(1)}%, avg=${avgR.toFixed(2)})`;
          break;
        }
      }
    }

    // 校验 prior k=0：有上届的赛季应拉开强弱梯度（max-min > 10%），首届 2020-summer 保持对称
    if (ok && modeName === 'prior') {
      const f0 = mObj.frames[0];
      const top4s = [];
      for (let t = 0; t < 10; t++) {
        top4s.push((f0.rk[t][0] + f0.rk[t][1] + f0.rk[t][2] + f0.rk[t][3]) * 100 / b.simCount);
      }
      const spread = Math.max(...top4s) - Math.min(...top4s);
      if (b.prevSeasonTitle) {
        if (spread < 10) {
          ok = false;
          err = `prior k=0 未体现上届强弱分化 (spread=${spread.toFixed(1)}%)`;
        }
      } else {
        if (Math.min(...top4s) < 35 || Math.max(...top4s) > 45) {
          ok = false;
          err = `prior k=0 (首届) 应回退对称先验`;
        }
      }
    }

    // 对已完赛的 13 届检查收官帧 k=90 确定性排名
    if (ok && b.finished === b.total) {
      const last = mObj.frames[b.finished];
      for (let p = 0; p < 10; p++) {
        const ti = sortedFin[p].idx;
        if (last.rk[ti][p] !== b.simCount) {
          ok = false; err = `${modeName} 收官第${p + 1}名 ${b.teams[ti].name} 计数=${last.rk[ti][p]}`; break;
        }
      }
    }

    // 校验冲刺期条件 JSON 完整
    if (ok && b.condSprint > 0) {
      const startK = Math.max(0, b.total - b.condSprint);
      const endK = Math.min(b.finished, b.total - 1);
      for (let k = startK; k <= endK; k++) {
        const cond = mObj.cond && mObj.cond[String(k)];
        if (!cond || !Array.isArray(cond.t) || cond.t.length !== 10) {
          ok = false; err = `${modeName} k=${k} 缺少冲刺条件`; break;
        }
        for (let t = 0; t < 10; t++) {
          if (cond.t[t].g.length !== expectedGroups || cond.t[t].r.length !== 10) {
            ok = false; err = `${modeName} k=${k} team=${t} 条件格子数异常`; break;
          }
        }
        if (!ok) break;
      }
    }
    if (!ok) break;
  }

  check(`数据包校验 ${id} (${b.format})`, ok, err || `${b.finished + 1} 帧×3, sim=${b.simCount}`);
}

// ---------- 1b. 2026-autumn k=81 (full) 与 ivlsim 主程序直接交叉校验 ----------
{
  const b26 = bundles['2026-autumn'];
  const ivlsimExe = path.join(__dirname, '..', 'build', 'ivlsim.exe');
  if (b26 && fs.existsSync(ivlsimExe)) {
    const tmpOut = path.join(__dirname, '..', 'out', '_parity_check.html');
    const stdout = execFileSync(ivlsimExe, [
      '--no-input', '--sim', '100000', '--no-diff', '--no-cond', '--out', tmpOut,
    ], { encoding: 'utf8' });
    try { fs.unlinkSync(tmpOut); } catch {}
    const parsed = {};
    for (const ln of stdout.split(/\r?\n/)) {
      const m = ln.trim().match(/^(\S+)\s+(\S+)\s+(\S+)\s+(\S+)\s+(\S+)\s+(\d+\.\d+)\s/);
      if (m) {
        const parseP = (s) => (s.endsWith('%') ? parseFloat(s) : 0);
        parsed[m[1].toLowerCase()] = [parseP(m[2]), parseP(m[3]), parseP(m[4]), parseP(m[5])];
      }
    }
    const fr81 = b26.modes.full.frames[81];
    const ascIdx = b26.teams.findIndex((t) => t.name === 'ASC');
    const ascPb = (fr81.rk[ascIdx][6] + fr81.rk[ascIdx][7]) * 100 / b26.simCount;
    check('2026-autumn full k=81 ASC 附加组B概率落在 8%~10.5% (~9.25%)',
      ascPb >= 8.0 && ascPb <= 10.5, `实测 ${ascPb.toFixed(2)}%`);

    const fr = b26.modes.full.frames[b26.finished];
    let maxDiff = 0;
    let maxDesc = '';
    for (let t = 0; t < 10; t++) {
      const name = b26.teams[t].name.toLowerCase();
      const ref = parsed[name];
      if (!ref) { maxDiff = 999; maxDesc = `缺失 ${name}`; break; }
      const tlG = [
        (fr.rk[t][0] + fr.rk[t][1] + fr.rk[t][2] + fr.rk[t][3]) * 100 / b26.simCount,
        (fr.rk[t][4] + fr.rk[t][5]) * 100 / b26.simCount,
        (fr.rk[t][6] + fr.rk[t][7]) * 100 / b26.simCount,
        (fr.rk[t][8] + fr.rk[t][9]) * 100 / b26.simCount,
      ];
      for (let g = 0; g < 4; g++) {
        const d = Math.abs(tlG[g] - ref[g]);
        if (d > maxDiff) {
          maxDiff = d;
          maxDesc = `${b26.teams[t].name} g${g}: tl=${tlG[g].toFixed(2)}% vs ivlsim=${ref[g].toFixed(2)}%`;
        }
      }
    }
    check(`2026-autumn full k=${b26.finished} 与 ivlsim 主程序分组概率对齐 (<1.5%)`, maxDiff < 1.5,
      `最大差 ${maxDiff.toFixed(2)}% (${maxDesc})`);
  }
}

// ---------- 2. Node DOM Shim 前端交互冒烟测试 ----------
const html = fs.readFileSync(INDEX_HTML, 'utf8');
const scriptMatch = html.match(/<script>([\s\S]*?)<\/script>\s*<\/body>/);
check('index.html 包含主可执行 <script>', !!scriptMatch);

if (scriptMatch) {
  let syntaxOk = true;
  let syntaxErr = '';
  try {
    new Function(scriptMatch[1]);
  } catch (e) {
    syntaxOk = false;
    syntaxErr = e.message;
  }
  check('index.html 主脚本语法正确', syntaxOk, syntaxErr);

  if (syntaxOk) {
    function makeEl(tag, id) {
      const classes = new Set();
      const attrs = {};
      const listeners = {};
      let children = [];
      let _innerHTML = '';
      let _textContent = '';
      const el = {
        tagName: tag.toUpperCase(),
        id: id || '',
        parentNode: null,
        style: { setProperty: (k, v) => { el.style[k] = String(v); } },
        value: '0',
        max: '90',
        checked: false,
        className: '',
        offsetHeight: 560,
        get children() { return children; },
        classList: {
          add: (c) => { classes.add(c); el.className = [...classes].join(' '); },
          remove: (c) => { classes.delete(c); el.className = [...classes].join(' '); },
          toggle: (c, force) => {
            const on = force === undefined ? !classes.has(c) : Boolean(force);
            if (on) classes.add(c); else classes.delete(c);
            el.className = [...classes].join(' ');
            return on;
          },
          contains: (c) => classes.has(c),
        },
        setAttribute: (k, v) => { attrs[k] = String(v); },
        getAttribute: (k) => (k in attrs ? attrs[k] : null),
        removeAttribute: (k) => { delete attrs[k]; },
        addEventListener: (ev, fn) => { (listeners[ev] = listeners[ev] || []).push(fn); },
        appendChild: (ch) => {
          if (ch.parentNode && ch.parentNode.children) {
            const oldIdx = ch.parentNode.children.indexOf(ch);
            if (oldIdx >= 0) ch.parentNode.children.splice(oldIdx, 1);
          }
          ch.parentNode = el;
          children.push(ch);
          if (ch.tagName === 'SCRIPT' && ch.src) {
            const m = ch.src.match(/data\/([^/]+)\.js$/);
            if (m && bundles[decodeURIComponent(m[1])]) {
              Promise.resolve().then(() => {
                win.__IVL_TIMELINE_LOAD__(decodeURIComponent(m[1]), bundles[decodeURIComponent(m[1])]);
              });
            }
          }
          return ch;
        },
        insertBefore: (ch, ref) => {
          if (ch.parentNode && ch.parentNode.children) {
            const oldIdx = ch.parentNode.children.indexOf(ch);
            if (oldIdx >= 0) ch.parentNode.children.splice(oldIdx, 1);
          }
          ch.parentNode = el;
          const idx = ref ? children.indexOf(ref) : -1;
          if (idx >= 0) children.splice(idx, 0, ch);
          else children.push(ch);
          return ch;
        },
        closest: () => null,
        querySelectorAll: () => [],
        querySelector: () => null,
        getBoundingClientRect: () => {
          if (el.tagName === 'TR' && el.parentNode && el.parentNode.children) {
            const rowIdx = el.parentNode.children.indexOf(el);
            return { left: 0, width: 960, top: Math.max(0, rowIdx) * 56, height: 56 };
          }
          return { left: 0, width: 960, top: 0, height: 330 };
        },
        get innerHTML() { return _innerHTML; },
        set innerHTML(v) { _innerHTML = String(v); if (_innerHTML === '') children = []; },
        get textContent() { return _textContent; },
        set textContent(v) { _textContent = String(v); },
      };
      return el;
    }

    const byId = {};
    const ids = [
      'loading-banner', 'season-nav', 'page-subtitle', 'mode-seg', 'mode-desc',
      'delta-toggle-input', 'summary-kpis', 'match-banner', 'metric-tabs', 'tab-playoff',
      'spoiler-toggle', 'traj-svg', 'team-legend', 'sort-exp-btn', 'sort-cur-btn',
      'group-legend', 'group-thead', 'group-tbody', 'reach-note', 'sprint-action-box',
      'sprint-banner', 'rank-thead', 'rank-tbody', 'mv-title', 'mv-tools', 'mv-body',
      'stats-title', 'stats-table',
      'stats-thead', 'stats-tbody', 'stats-note', 'cutline-grid', 'team-cards-grid',
      'btn-play', 'btn-start', 'btn-prev', 'btn-next', 'btn-prev-day', 'btn-next-day',
      'tl-step-label', 'tl-date-label', 'tl-slider', 'tl-ticks', 'btn-sprint', 'btn-end',
      'tl-speed', 'ivl-cond-backdrop', 'ivl-cond-modal', 'ivl-cond-title', 'ivl-cond-sub',
      'ivl-cond-close', 'ivl-cond-tabs', 'ivl-cond-body', 'ivl-cond-foot',
    ];
    for (const id of ids) byId[id] = makeEl('div', id);

    const statToggle = makeEl('div', '');
    const docListeners = {};
    const winListeners = {};
    const doc = {
      body: makeEl('body', 'body'),
      head: makeEl('head', 'head'),
      getElementById: (id) => byId[id] || (byId[id] = makeEl('div', id)),
      createElement: (tag) => makeEl(tag, ''),
      querySelector: (sel) => (sel === '.stat-view-toggle' ? statToggle : null),
      querySelectorAll: () => [],
      addEventListener: (ev, fn) => { (docListeners[ev] = docListeners[ev] || []).push(fn); },
    };
    const win = {
      document: doc,
      location: { hash: '' },
      history: { replaceState: (_a, _b, h) => { win.location.hash = h; } },
      addEventListener: (ev, fn) => { (winListeners[ev] = winListeners[ev] || []).push(fn); },
      setInterval,
      clearInterval,
      setTimeout,
      clearTimeout,
      Promise,
    };
    win.window = win;

    (async () => {
      try {
        vm.runInNewContext(scriptMatch[1], {
          ...win,
          document: doc,
          history: win.history,
          location: win.location,
          console,
          Math,
          Date,
          JSON,
          Array,
          Object,
          String,
          Number,
          Boolean,
          parseInt,
          parseFloat,
          isNaN,
          encodeURIComponent,
          setInterval,
          clearInterval,
          setTimeout,
          clearTimeout,
          Promise,
        });
        await new Promise((r) => setTimeout(r, 20));
        const app = win.__IVL_TIMELINE_APP__;
        check('DOM 启动并加载默认赛季 (2026-autumn)', app && app.getCurrentSeason() && app.getCurrentSeason().id === '2026-autumn');

        // 切步、切模式、开条件弹窗、切不同赛制赛季
        app.setStep(0);
        check('第 0 场渲染无异常且 svg 有输出', byId['traj-svg'].innerHTML.includes('<polyline') || byId['traj-svg'].innerHTML.includes('<circle'));
        check('第 0 场对局可视化自动展示首场前瞻', byId['mv-tools'].innerHTML.includes('首场前瞻') && byId['mv-body'].innerHTML.includes('第 1 局 · BO1'));

        // 验证分组概率表持久化 <tr> 行池 + FLIP 排名变动动画
        const rowsBefore = byId['group-tbody'].children.slice();
        app.setStep(5);
        const rowsAfter = byId['group-tbody'].children.slice();
        const sameNodes = rowsBefore.length === 10 && rowsAfter.length === 10 &&
          rowsBefore.every((n) => rowsAfter.includes(n));
        const hasFlipMove = rowsAfter.some((r) => r.classList.contains('row-moving-up') || r.classList.contains('row-moving-down'));
        check('分组表行节点复用且排名变动触发 FLIP 动画', sameNodes && hasFlipMove,
          `rows=${rowsAfter.length}, sameNodes=${sameNodes}, flipTriggered=${hasFlipMove}`);
        check('第 5 场对局可视化含上下半局分开预测与胜率走势 SVG',
          byId['mv-body'].innerHTML.includes('mv-track-svg') &&
          byId['mv-body'].innerHTML.includes('第 1 局 · BO1') &&
          byId['mv-body'].innerHTML.includes('上半局') &&
          byId['mv-body'].innerHTML.includes('下半局') &&
          byId['mv-body'].innerHTML.includes('4抓'));

        app.setStep(87);
        app.setMatchView('next');
        check('2026-autumn 第87场切至下场前瞻 (第88场未开赛) 正常',
          byId['mv-body'].innerHTML.includes('尚未开赛') && byId['mv-body'].innerHTML.includes('第 88 场'));
        app.setMatchView('cur');

        app.setStep(78);
        app.openModal(0, 'g', 0);
        check('2026-autumn 第78场冲刺期分组条件弹窗打开成功', byId['ivl-cond-backdrop'].classList.contains('open') && byId['ivl-cond-body'].innerHTML.length > 40);
        app.openModal(2, 'r', 3);
        check('2026-autumn 第78场冲刺期名次条件弹窗打开成功', byId['ivl-cond-title'].innerHTML.includes('第4名'));
        app.closeModal();

        app.setMode('prior');
        check('切换上届均值回归先验模式成功', app.getState().mode === 'prior' && byId['mode-desc'].textContent.includes('50%'));

        app.setMode('full');
        check('切换全季实力模式成功', app.getState().mode === 'full' && byId['group-tbody'].children.length === 10);

        await app.switchSeason('2025-summer', 80);
        app.openModal(0, 'g', 1);
        check('切换 fmt_8_playin (2025-summer) 3分组表 & 弹窗正常', byId['group-thead'].innerHTML.includes('附加赛') && byId['ivl-cond-title'].innerHTML.includes('附加赛') && byId['group-tbody'].children[0].children.length === 6);
        app.closeModal();

        await app.switchSeason('2024-autumn', 85);
        app.setMetric('playoff');
        app.setGroupSort('cur');
        app.openModal(1, 'g', 1);
        check('切换 fmt_6 (2024-autumn) 3分组表 & 败者组弹窗正常', byId['group-thead'].innerHTML.includes('败者组') && byId['ivl-cond-title'].innerHTML.includes('败者组') && byId['group-tbody'].children[0].children.length === 6);
        app.closeModal();
      } catch (err) {
        check('DOM shim 前端交互零异常', false, err && (err.stack || err.message));
      }

      console.log(failures === 0 ? '\n[PASS] 时间轴全量校验与前端交互测试全部通过' : `\n[FAIL] ${failures} 项未通过`);
      process.exit(failures === 0 ? 0 : 1);
    })();
  }
} else {
  process.exit(1);
}
