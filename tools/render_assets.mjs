#!/usr/bin/env node
/**
 * render_assets.mjs — 使用无头 Edge + 真实赛事概率数据生成极简信息图风封面 (1200x900) 与图标 (500x500)
 *
 * 输出：
 *   cpp/out/timeline/cover_1200x900.png
 *   cpp/out/timeline/icon_500x500.png
 */

import fs from 'node:fs';
import vm from 'node:vm';
import { execFileSync } from 'node:child_process';
import { resolve, join, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';

const __dirname = dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = resolve(__dirname, '..');
const DATA_PATH = join(REPO_ROOT, 'cpp', 'out', 'timeline', 'data', '2025-autumn.js');
const OUT_DIR = join(REPO_ROOT, 'cpp', 'out', 'timeline');
const SCRATCH_DIR = 'C:\\Users\\kenny\\.gemini\\antigravity\\brain\\6a7649f3-0879-460b-98cf-0bcec0694910\\scratch\\assets_tmp';
const EDGE_EXE = 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe';

function loadBundle(p) {
  const code = fs.readFileSync(p, 'utf8');
  let bundle = null;
  vm.runInNewContext(code, {
    window: { __IVL_TIMELINE_LOAD__: (_id, b) => { bundle = b; } },
  });
  if (!bundle) throw new Error('未能解析数据包 ' + p);
  return bundle;
}

function strokeColor(hex) {
  let h = String(hex || '#64748b').replace('#', '');
  if (h.length === 3) h = h[0] + h[0] + h[1] + h[1] + h[2] + h[2];
  const rgb = [0, 2, 4].map((i) => parseInt(h.slice(i, i + 2), 16));
  const lum = rgb.map((c) => {
    c /= 255;
    return c <= 0.04045 ? c / 12.92 : Math.pow((c + 0.055) / 1.055, 2.4);
  });
  const L = 0.2126 * lum[0] + 0.7152 * lum[1] + 0.0722 * lum[2];
  if (L > 0.65) return '#64748b';
  if (L > 0.42) return '#' + rgb.map((v) => ('0' + Math.round(v * 0.62).toString(16)).slice(-2)).join('');
  return '#' + h;
}

function buildCoverHtml(bundle) {
  const frames = bundle.modes.rolling.frames;
  const sim = bundle.simCount;
  const targetStep = 66;
  const barStep = 76;

  // Pick 6 teams with the richest drama / spread up to targetStep
  const top6 = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9]
    .map((ti) => {
      const f = frames[targetStep].rk[ti];
      const pTop4 = ((f[0] + f[1] + f[2] + f[3]) * 100) / sim;
      let maxV = 0, minV = 100;
      for (let k = 0; k <= targetStep; k++) {
        const rk = frames[k].rk[ti];
        const v = ((rk[0] + rk[1] + rk[2] + rk[3]) * 100) / sim;
        if (v > maxV) maxV = v;
        if (v < minV) minV = v;
      }
      return { ti, name: bundle.teams[ti].name, color: bundle.teams[ti].color, pTop4, spread: maxV - minV };
    })
    .sort((a, b) => b.spread - a.spread)
    .slice(0, 6);

  // SVG coordinates inside Card 1 (viewBox 560 x 260)
  const W = 560, H = 260;
  const X0 = 42, X1 = 456, Y0 = 24, Y1 = 232;
  const xOf = (k) => X0 + (k / 90) * (X1 - X0);
  const yOf = (v) => Y1 - (v / 100) * (Y1 - Y0);

  const sprintX = xOf(75);
  let svgParts = [];
  svgParts.push(`<rect x="${sprintX.toFixed(1)}" y="${Y0}" width="${(X1 - sprintX).toFixed(1)}" height="${Y1 - Y0}" rx="4" fill="#FFFBEB"/>`);
  svgParts.push(`<text x="${(sprintX + 5).toFixed(1)}" y="16" font-size="11" font-weight="700" fill="#B45309">冲刺区</text>`);

  for (const pct of [0, 25, 50, 75, 100]) {
    const yy = yOf(pct);
    svgParts.push(`<line x1="${X0}" y1="${yy.toFixed(1)}" x2="${X1}" y2="${yy.toFixed(1)}" stroke="#E2E8F0" stroke-width="1" ${pct === 50 ? 'stroke-dasharray="4,3"' : ''}/>`);
    svgParts.push(`<text x="${X0 - 8}" y="${(yy + 4).toFixed(1)}" text-anchor="end" font-size="11" fill="#94A3B8" font-weight="600">${pct}%</text>`);
  }
  for (const xk of [0, 30, 66, 90]) {
    const xx = xOf(xk);
    svgParts.push(`<text x="${xx.toFixed(1)}" y="${Y1 + 18}" text-anchor="middle" font-size="11" fill="${xk === targetStep ? '#4F46E5' : '#94A3B8'}" font-weight="${xk === targetStep ? '800' : '600'}">${xk}场</text>`);
  }

  // Faint background hint curves targetStep..90
  for (const item of top6) {
    const col = strokeColor(item.color);
    const ptsAll = [];
    for (let k = targetStep; k <= 90; k++) {
      const rk = frames[k].rk[item.ti];
      const v = ((rk[0] + rk[1] + rk[2] + rk[3]) * 100) / sim;
      ptsAll.push(`${xOf(k).toFixed(1)},${yOf(v).toFixed(1)}`);
    }
    svgParts.push(`<polyline fill="none" stroke="${col}" stroke-width="1.6" opacity="0.22" stroke-dasharray="3,3" points="${ptsAll.join(' ')}"/>`);
  }

  // Active curves 0..targetStep
  const labels = [];
  for (const item of top6) {
    const col = strokeColor(item.color);
    const pts = [];
    let endV = 0;
    for (let k = 0; k <= targetStep; k++) {
      const rk = frames[k].rk[item.ti];
      endV = ((rk[0] + rk[1] + rk[2] + rk[3]) * 100) / sim;
      pts.push(`${xOf(k).toFixed(1)},${yOf(endV).toFixed(1)}`);
    }
    svgParts.push(`<polyline fill="none" stroke="${col}" stroke-width="2.8" stroke-linejoin="round" stroke-linecap="round" points="${pts.join(' ')}"/>`);
    svgParts.push(`<circle cx="${xOf(targetStep).toFixed(1)}" cy="${yOf(endV).toFixed(1)}" r="4.8" fill="${item.color}" stroke="${col}" stroke-width="1.8"/>`);
    labels.push({ name: item.name, val: endV, y: yOf(endV), ly: yOf(endV), col, fillCol: item.color });
  }

  const cx = xOf(targetStep);
  svgParts.push(`<line x1="${cx.toFixed(1)}" y1="${Y0}" x2="${cx.toFixed(1)}" y2="${Y1}" stroke="#4F46E5" stroke-width="2" stroke-dasharray="4,3"/>`);

  // Collision-resolved labels placed cleanly to the right of X1
  labels.sort((a, b) => a.y - b.y);
  const gap = 24;
  for (let i = 1; i < labels.length; i++) {
    if (labels[i].ly - labels[i - 1].ly < gap) labels[i].ly = labels[i - 1].ly + gap;
  }
  if (labels.length && labels[labels.length - 1].ly > Y1 - 6) {
    labels[labels.length - 1].ly = Y1 - 6;
    for (let i = labels.length - 2; i >= 0; i--) {
      if (labels[i + 1].ly - labels[i].ly < gap) labels[i].ly = labels[i + 1].ly - gap;
    }
  }
  for (const lb of labels) {
    svgParts.push(`<circle cx="${X1 + 10}" cy="${lb.ly.toFixed(1)}" r="4.2" fill="${lb.fillCol}" stroke="${lb.col}" stroke-width="1.3"/>`);
    svgParts.push(`<text x="${X1 + 19}" y="${(lb.ly + 4).toFixed(1)}" font-size="11.5" font-weight="700" fill="${lb.col}">${lb.name} ${lb.val.toFixed(0)}%</text>`);
  }

  // Group bar snapshot rows at barStep for Card 2 (pick 3 varied teams with partial probs + impossible)
  const frBar = frames[barStep];
  const barTeams = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9].map((ti) => {
    const rk = frBar.rk[ti];
    const rc = frBar.rc[ti];
    const g = [
      { p: ((rk[0] + rk[1] + rk[2] + rk[3]) * 100) / sim, r: Boolean(rc & 0b0000001111) },
      { p: ((rk[4] + rk[5]) * 100) / sim, r: Boolean(rc & 0b0000110000) },
      { p: ((rk[6] + rk[7]) * 100) / sim, r: Boolean(rc & 0b0011000000) },
      { p: ((rk[8] + rk[9]) * 100) / sim, r: Boolean(rc & 0b1100000000) },
    ];
    let avg = 0;
    for (let p = 0; p < 10; p++) avg += rk[p] * (p + 1);
    return { name: bundle.teams[ti].name, g, avg: avg / sim };
  }).sort((a, b) => a.avg - b.avg);

  const previewRows = [barTeams[2], barTeams[5], barTeams[7]];
  const barCls = ['g-w', 'g-a', 'g-b', 'g-e'];
  const barRowsHtml = previewRows.map((row) => {
    const cells = row.g.map((cell, ci) => {
      if (!cell.r) {
        return `<div class="mbar imp"><span>不可能</span></div>`;
      }
      return `<div class="mbar"><div class="mfill ${barCls[ci]}" style="width:${cell.p.toFixed(1)}%"></div><span>${cell.p.toFixed(1)}%</span></div>`;
    }).join('');
    return `<div class="brow"><div class="btname">${row.name}</div>${cells}</div>`;
  }).join('');

  return `<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="UTF-8">
<style>
  * { margin: 0; padding: 0; box-sizing: border-box; }
  html, body { width: 1200px; height: 900px; overflow: hidden; background: #F8FAFC; font-family: 'Microsoft YaHei', 'PingFang SC', sans-serif; }
  .canvas {
    position: relative;
    width: 1200px;
    height: 900px;
    background:
      radial-gradient(circle at 86% 14%, rgba(102, 126, 234, 0.10), transparent 44%),
      radial-gradient(circle at 12% 88%, rgba(118, 75, 162, 0.08), transparent 42%),
      #F8FAFC;
    background-image:
      radial-gradient(rgba(148, 163, 184, 0.25) 1px, transparent 1px),
      radial-gradient(circle at 86% 14%, rgba(102, 126, 234, 0.10), transparent 44%),
      linear-gradient(180deg, #FFFFFF 0%, #F4F6FB 100%);
    background-size: 24px 24px, 100% 100%, 100% 100%;
    padding: 58px 56px 54px 68px;
    display: grid;
    grid-template-columns: 440px 1fr;
    gap: 44px;
    align-items: center;
  }
  .left-stripe {
    position: absolute;
    left: 0; top: 0; bottom: 0;
    width: 12px;
    background: linear-gradient(180deg, #667EEA 0%, #764BA2 100%);
  }
  .left {
    display: flex;
    flex-direction: column;
    align-items: flex-start;
  }
  .eyebrow {
    display: inline-flex;
    align-items: center;
    gap: 8px;
    padding: 8px 16px;
    border-radius: 999px;
    background: #EEF2FF;
    border: 1px solid #C7D2FE;
    color: #4F46E5;
    font-size: 16px;
    font-weight: 800;
    letter-spacing: 0.06em;
    margin-bottom: 26px;
  }
  .eyebrow-dot {
    width: 8px; height: 8px; border-radius: 50%;
    background: #4F46E5;
  }
  h1 {
    font-size: 58px;
    font-weight: 900;
    line-height: 1.16;
    color: #0F172A;
    letter-spacing: -0.02em;
    margin-bottom: 22px;
  }
  .grad-text {
    background: linear-gradient(135deg, #4F46E5 0%, #764BA2 100%);
    -webkit-background-clip: text;
    -webkit-text-fill-color: transparent;
  }
  .sub {
    font-size: 21px;
    line-height: 1.55;
    color: #475569;
    font-weight: 500;
    margin-bottom: 34px;
  }
  .badges {
    display: flex;
    flex-direction: column;
    gap: 14px;
    width: 100%;
    margin-bottom: 36px;
  }
  .badge {
    display: flex;
    align-items: center;
    gap: 12px;
    padding: 13px 18px;
    border-radius: 12px;
    background: #FFFFFF;
    border: 1px solid #E2E8F0;
    box-shadow: 0 4px 14px rgba(15, 23, 42, 0.04);
    font-size: 17px;
    font-weight: 700;
    color: #1E293B;
  }
  .bicon {
    width: 12px; height: 12px; border-radius: 4px; flex: none;
  }
  .meta-foot {
    display: flex;
    gap: 22px;
    font-size: 15px;
    font-weight: 700;
    color: #64748B;
  }
  .meta-foot strong { color: #334155; }

  .right {
    display: flex;
    flex-direction: column;
    gap: 22px;
  }
  .panel {
    background: #FFFFFF;
    border-radius: 20px;
    border: 1px solid #E2E8F0;
    box-shadow: 0 22px 50px rgba(15, 23, 42, 0.08);
    padding: 24px 26px;
  }
  .phead {
    display: flex;
    justify-content: space-between;
    align-items: center;
    margin-bottom: 14px;
  }
  .ptitle {
    font-size: 19px;
    font-weight: 800;
    color: #0F172A;
  }
  .ptag {
    font-size: 13px;
    font-weight: 800;
    padding: 5px 12px;
    border-radius: 999px;
    background: #EEF2FF;
    color: #4F46E5;
  }
  .scrubber {
    margin-top: 12px;
    padding: 10px 14px;
    border-radius: 12px;
    background: #F8FAFC;
    border: 1px solid #E2E8F0;
    display: flex;
    align-items: center;
    gap: 14px;
  }
  .play-btn {
    width: 34px; height: 34px;
    border-radius: 50%;
    background: linear-gradient(135deg, #667EEA, #4F46E5);
    color: #FFF;
    display: flex; align-items: center; justify-content: center;
    font-size: 13px; font-weight: 900;
    box-shadow: 0 4px 12px rgba(79, 70, 229, 0.35);
    padding-left: 2px;
  }
  .track {
    position: relative;
    flex: 1;
    height: 8px;
    border-radius: 999px;
    background: #E2E8F0;
  }
  .track-fill {
    position: absolute; left: 0; top: 0; bottom: 0;
    width: 73.3%;
    border-radius: 999px;
    background: linear-gradient(90deg, #667EEA, #4F46E5);
  }
  .thumb {
    position: absolute;
    left: 73.3%; top: 50%;
    transform: translate(-50%, -50%);
    width: 20px; height: 20px;
    border-radius: 50%;
    background: #FFFFFF;
    border: 4px solid #4F46E5;
    box-shadow: 0 2px 8px rgba(79, 70, 229, 0.45);
  }
  .step-txt {
    font-size: 14px;
    font-weight: 800;
    color: #334155;
    font-variant-numeric: tabular-nums;
  }

  .bhead {
    display: grid;
    grid-template-columns: 76px repeat(4, 1fr);
    gap: 10px;
    margin-bottom: 10px;
    font-size: 13px;
    font-weight: 800;
    text-align: center;
    color: #475569;
  }
  .brow {
    display: grid;
    grid-template-columns: 76px repeat(4, 1fr);
    gap: 10px;
    align-items: center;
    margin-bottom: 10px;
  }
  .brow:last-child { margin-bottom: 0; }
  .btname {
    font-size: 15px;
    font-weight: 800;
    color: #0F172A;
  }
  .mbar {
    position: relative;
    height: 36px;
    border-radius: 7px;
    background: #F1F5F9;
    border: 1px solid #E2E8F0;
    overflow: hidden;
    display: flex; align-items: center; justify-content: center;
  }
  .mbar.imp {
    background: repeating-linear-gradient(45deg, #F8FAFC, #F8FAFC 6px, #EEF2F7 6px, #EEF2F7 12px);
  }
  .mbar.imp span { color: #94A3B8; font-weight: 700; }
  .mfill {
    position: absolute; left: 0; top: 0; bottom: 0;
    border-radius: 5px;
  }
  .g-w { background: linear-gradient(90deg, #4CAF50, #8BC34A); }
  .g-a { background: linear-gradient(90deg, #FF9800, #FFB74D); }
  .g-b { background: linear-gradient(90deg, #2196F3, #64B5F6); }
  .g-e { background: linear-gradient(90deg, #F44336, #EF9A9A); }
  .mbar span {
    position: relative;
    z-index: 2;
    font-size: 14px;
    font-weight: 800;
    color: #1E293B;
    text-shadow: 0 1px 2px rgba(255,255,255,0.9);
  }
</style>
</head>
<body>
<div class="canvas">
  <div class="left-stripe"></div>
  <div class="left">
    <div class="eyebrow"><span class="eyebrow-dot"></span>IVL · 2020–2026</div>
    <h1>IVL 历届赛事<br><span class="grad-text">实时胜率动画</span></h1>
    <div class="sub">14 届常规赛逐场可拖动回放<br>C++ 泊松 BO3 蒙特卡洛引擎驱动</div>
    <div class="badges">
      <div class="badge"><span class="bicon" style="background:#4F46E5"></span>2020夏 – 2026秋 14 届全历史</div>
      <div class="badge"><span class="bicon" style="background:#10B981"></span>实时滚动 vs 全季实力 双模式</div>
      <div class="badge"><span class="bicon" style="background:#F59E0B"></span>冲刺期条件弹窗 · 3 层数学不可达</div>
    </div>
    <div class="meta-foot">
      <span><strong>100,000</strong> 次模拟 / 帧</span>
      <span><strong>90</strong> 场可拖动时间轴</span>
    </div>
  </div>
  <div class="right">
    <div class="panel">
      <div class="phead">
        <span class="ptitle" style="display:inline-flex;align-items:center;gap:8px">
          <svg width="20" height="20" viewBox="0 0 24 24" fill="none"><path d="M4 18V6M4 18H20" stroke="#94A3B8" stroke-width="2" stroke-linecap="round"/><path d="M7 14L11 10L15 12L19 7" stroke="#4F46E5" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round"/></svg>
          胜者组概率走势
        </span>
        <span class="ptag">第 ${targetStep} / 90 场 · 实时回放</span>
      </div>
      <svg width="560" height="260" viewBox="0 0 ${W} ${H}" style="display:block;width:100%;height:auto">${svgParts.join('')}</svg>
      <div class="scrubber">
        <div class="play-btn">▶</div>
        <div class="track">
          <div class="track-fill"></div>
          <div class="thumb"></div>
        </div>
        <div class="step-txt">${targetStep} / 90</div>
      </div>
    </div>
    <div class="panel" style="padding:20px 26px">
      <div class="phead" style="margin-bottom:12px">
        <span class="ptitle" style="font-size:17px;display:inline-flex;align-items:center;gap:8px">
          <svg width="18" height="18" viewBox="0 0 24 24" fill="none"><rect x="3" y="4" width="16" height="4" rx="2" fill="#4CAF50"/><rect x="3" y="10" width="12" height="4" rx="2" fill="#FF9800"/><rect x="3" y="16" width="8" height="4" rx="2" fill="#2196F3"/></svg>
          实时分组概率分布
        </span>
        <span style="font-size:13px;font-weight:700;color:#64748B">第 ${barStep} 场 · 4 组 / 6 队自适应</span>
      </div>
      <div class="bhead">
        <div style="text-align:left">战队</div>
        <div style="color:#2E7D32">胜者组</div>
        <div style="color:#E65100">附加组A</div>
        <div style="color:#1565C0">附加组B</div>
        <div style="color:#C62828">淘汰</div>
      </div>
      ${barRowsHtml}
    </div>
  </div>
</div>
</body>
</html>`;
}

function buildIconHtml() {
  return `<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="UTF-8">
<style>
  * { margin: 0; padding: 0; box-sizing: border-box; }
  html, body { width: 500px; height: 500px; overflow: hidden; }
  .wrap {
    width: 500px;
    height: 500px;
    background: linear-gradient(145deg, #FFFFFF 0%, #F1F5FB 100%);
    display: flex;
    align-items: center;
    justify-content: center;
  }
</style>
</head>
<body>
<div class="wrap">
  <svg width="500" height="500" viewBox="0 0 500 500">
    <defs>
      <linearGradient id="lineGrad" x1="78" y1="350" x2="412" y2="108" gradientUnits="userSpaceOnUse">
        <stop offset="0%" stop-color="#667EEA"/>
        <stop offset="100%" stop-color="#4F46E5"/>
      </linearGradient>
      <linearGradient id="barG" x1="0" y1="0" x2="1" y2="0">
        <stop offset="0%" stop-color="#4CAF50"/>
        <stop offset="100%" stop-color="#8BC34A"/>
      </linearGradient>
      <linearGradient id="barO" x1="0" y1="0" x2="1" y2="0">
        <stop offset="0%" stop-color="#FF9800"/>
        <stop offset="100%" stop-color="#FFB74D"/>
      </linearGradient>
      <linearGradient id="barB" x1="0" y1="0" x2="1" y2="0">
        <stop offset="0%" stop-color="#2196F3"/>
        <stop offset="100%" stop-color="#64B5F6"/>
      </linearGradient>
      <linearGradient id="barR" x1="0" y1="0" x2="1" y2="0">
        <stop offset="0%" stop-color="#F44336"/>
        <stop offset="100%" stop-color="#EF9A9A"/>
      </linearGradient>
      <filter id="softShadow" filterUnits="userSpaceOnUse" x="0" y="0" width="500" height="500">
        <feDropShadow dx="0" dy="8" stdDeviation="10" flood-color="#4F46E5" flood-opacity="0.22"/>
      </filter>
    </defs>

    <!-- 4 horizontal probability bars (clean infographic backdrop, no outer double border) -->
    <rect x="76" y="106" width="348" height="46" rx="15" fill="#E8EEF6" opacity="0.65"/>
    <rect x="76" y="106" width="296" height="46" rx="15" fill="url(#barG)"/>

    <rect x="76" y="172" width="348" height="46" rx="15" fill="#E8EEF6" opacity="0.65"/>
    <rect x="76" y="172" width="228" height="46" rx="15" fill="url(#barO)"/>

    <rect x="76" y="238" width="348" height="46" rx="15" fill="#E8EEF6" opacity="0.65"/>
    <rect x="76" y="238" width="162" height="46" rx="15" fill="url(#barB)"/>

    <rect x="76" y="304" width="348" height="46" rx="15" fill="#E8EEF6" opacity="0.65"/>
    <rect x="76" y="304" width="96" height="46" rx="15" fill="url(#barR)"/>

    <!-- Vertical dashed time cursor aligned neatly from top of chart to bottom track -->
    <line x1="364" y1="90" x2="364" y2="394" stroke="#4F46E5" stroke-width="5" stroke-dasharray="10,9" opacity="0.40"/>

    <!-- White halo under rising trajectory line for crisp separation -->
    <polyline fill="none" stroke="#F7F9FD" stroke-width="36" stroke-linecap="round" stroke-linejoin="round"
      points="88,334 176,272 248,292 364,124"/>

    <!-- Indigo-purple bold win-rate trajectory curve -->
    <polyline fill="none" stroke="url(#lineGrad)" stroke-width="22" stroke-linecap="round" stroke-linejoin="round"
      filter="url(#softShadow)"
      points="88,334 176,272 248,292 364,124"/>

    <!-- Peak glowing node on cursor -->
    <circle cx="364" cy="124" r="22" fill="#FFFFFF" stroke="#4F46E5" stroke-width="10"/>

    <!-- Bottom timeline track + playhead thumb aligned with vertical cursor -->
    <rect x="76" y="388" width="256" height="14" rx="7" fill="#E2E8F0"/>
    <rect x="76" y="388" width="212" height="14" rx="7" fill="url(#lineGrad)"/>
    <circle cx="288" cy="395" r="15" fill="#FFFFFF" stroke="#4F46E5" stroke-width="6"/>

    <!-- Mini indigo play circle badge -->
    <circle cx="388" cy="392" r="34" fill="url(#lineGrad)" filter="url(#softShadow)"/>
    <polygon points="379,376 379,408 406,392" fill="#FFFFFF"/>
  </svg>
</div>
</body>
</html>`;
}

function capturePng(htmlPath, outPath, width, height) {
  const userDataDir = join(SCRATCH_DIR, `profile_${width}x${height}`);
  fs.mkdirSync(userDataDir, { recursive: true });
  // Ask Edge for slightly taller window if needed, then Python trims to exact (width, height) top-left
  execFileSync(EDGE_EXE, [
    '--headless=new',
    '--disable-gpu',
    '--hide-scrollbars',
    '--no-first-run',
    '--no-default-browser-check',
    '--force-device-scale-factor=1',
    `--user-data-dir=${userDataDir}`,
    `--window-size=${width},${height}`,
    `--screenshot=${outPath}`,
    'file:///' + htmlPath.replace(/\\/g, '/'),
  ], { stdio: 'ignore' });
}

function main() {
  if (!fs.existsSync(EDGE_EXE)) {
    throw new Error('未找到 Edge: ' + EDGE_EXE);
  }
  const bundle = loadBundle(DATA_PATH);
  fs.mkdirSync(SCRATCH_DIR, { recursive: true });
  fs.mkdirSync(OUT_DIR, { recursive: true });

  const coverHtml = join(SCRATCH_DIR, 'cover.html');
  const iconHtml = join(SCRATCH_DIR, 'icon.html');
  const coverPng = join(OUT_DIR, 'cover_1200x900.png');
  const iconPng = join(OUT_DIR, 'icon_500x500.png');

  fs.writeFileSync(coverHtml, buildCoverHtml(bundle));
  fs.writeFileSync(iconHtml, buildIconHtml());

  capturePng(coverHtml, coverPng, 1200, 900);
  capturePng(iconHtml, iconPng, 500, 500);

  console.log('Generated:');
  console.log(' ', coverPng);
  console.log(' ', iconPng);
}

main();
