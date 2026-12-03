// 积分面板回归测试：抽出 TEAMS/ORIGINAL，用与页面相同的算法生成 JSON 预览，
// 再与 ivlsim 自己写出的 now_score.json 比对（格式与键序必须一致）。
//
// 用法（默认路径按仓库结构解析，可从任意目录调用）：
//   node cpp/tools/test_score_panel.js [面板.html] [ivlsim写出的积分.json]
//
// 第二个参数的默认值优先取 ..\data\now_score.json（与面板 ORIGINAL 同源，永远是最新数据），
// 该文件不存在时退回 fixtures\score_probe.json（旧快照，仅离线时兜底）。
// 想重新生成 fixture 时执行：
//   cpp\build\ivlsim.exe --no-input --sim 100 --scores cpp\tools\fixtures\score_probe.json
const fs = require('fs');
const path = require('path');

const HERE = __dirname;
const CPP = path.resolve(HERE, '..');
const panelPath = process.argv[2] || path.join(CPP, 'out', 'now_score_panel.html');
const livePath = path.join(CPP, '..', 'data', 'now_score.json');
const emittedPath = process.argv[3] ||
  (fs.existsSync(livePath) ? livePath : path.join(HERE, 'fixtures', 'score_probe.json'));

let failures = 0;
const check = (name, ok, detail) => {
  if (!ok) failures++;
  console.log(`  [${ok ? 'PASS' : 'FAIL'}] ${name}${detail ? ' — ' + detail : ''}`);
};

console.log('面板:', panelPath);
console.log('对照:', emittedPath);

const html = fs.readFileSync(panelPath, 'utf8');
const teams = JSON.parse(html.match(/const TEAMS = (\[[^\]]*\]);/)[1]);
const orig = JSON.parse(html.match(/const ORIGINAL = (\[\[.*?\]\]);/)[1]);
const maxGames = Number(html.match(/const MAXGAMES = (\d+);/)[1]);

// 页面里的 renderPreview 算法
function preview(values) {
  const lines = ['{'];
  teams.forEach((t, i) => {
    const v = values[t];
    lines.push('  "' + t + '": [');
    lines.push('    ' + v[0] + ',');
    lines.push('    ' + v[1] + ',');
    lines.push('    ' + v[2] + ',');
    lines.push('    ' + v[3]);
    lines.push('  ]' + (i === teams.length - 1 ? '' : ','));
  });
  lines.push('}');
  return lines.join('\n') + '\n';
}

const values = {};
teams.forEach((t, i) => { values[t] = orig[i].slice(); });
const panelJson = preview(values);

// ivlsim 写出的格式：scoreArrayToJson（缩进 2 空格，数组元素各占一行）
const emitted = fs.readFileSync(emittedPath, 'utf8');

console.log('队伍数:', teams.length, '| ORIGINAL 组数:', orig.length, '| 每队最多场次:', maxGames);

// 比"格式骨架"：把数字换成 #，其余（键序、缩进、逗号、括号）必须逐字节相同
const skeleton = s => s.replace(/\r\n/g, '\n').trimEnd().replace(/-?\d+/g, '#');
const sp = skeleton(panelJson), se = skeleton(emitted);
check('格式骨架与 ivlsim 输出一致', sp === se);
if (sp !== se) {
  const a = sp.split('\n'), b = se.split('\n');
  for (let i = 0; i < Math.max(a.length, b.length); i++) {
    if (a[i] !== b[i]) { console.log('    首个差异行', i + 1, JSON.stringify(a[i]), 'vs', JSON.stringify(b[i])); break; }
  }
}

// 键序必须与 stats.txt 一致（ivlsim 也按同一顺序写）
const panelKeys = [...panelJson.matchAll(/"([a-z0-9._-]+)":/g)].map(m => m[1]);
const emittedKeys = [...emitted.matchAll(/"([a-z0-9._-]+)":/g)].map(m => m[1]);
check('键序一致', panelKeys.join(',') === emittedKeys.join(','), panelKeys.join(', '));

// 数值对照（信息性：文件缺队时会出现 0 兜底）
let diff = 0;
teams.forEach((t, i) => {
  const k = emittedKeys.indexOf(t);
  if (k < 0) return;
  const vals = [...emitted.matchAll(/\[\s*(-?\d+),\s*(-?\d+),\s*(-?\d+),\s*(-?\d+)\s*\]/g)][k];
  if (!vals) return;
  const got = [1, 2, 3, 4].map(n => Number(vals[n]));
  if (got.join(',') !== orig[i].join(',')) diff++;
});
check('面板初始值与 ivlsim 写出的值一致', diff === 0,
      `差异 ${diff} 队（文件里没有的队会被 ivlsim 写成 0）`);

// 校验逻辑：总胜=总负、净胜局合计=0（信息性，不参与 PASS/FAIL）
let w = 0, l = 0, nw = 0;
teams.forEach(t => { w += orig[teams.indexOf(t)][0]; l += orig[teams.indexOf(t)][1]; nw += orig[teams.indexOf(t)][2]; });
console.log(`  当前积分合计: 胜 ${w} / 负 ${l} / 净胜局 ${nw}`);
console.log('  校验结论:', w === l ? (nw === 0 ? '自洽' : '净胜局不闭合') : '胜负不相等');

console.log(failures === 0 ? '\n[PASS] 积分面板回归测试全部通过' : `\n[FAIL] ${failures} 项未通过`);
process.exit(failures === 0 ? 0 : 1);
