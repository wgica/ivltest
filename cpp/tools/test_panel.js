// 面板逻辑回归测试：从生成的 HTML 里抽出 TEAMS/DEFAULT_SEL，
// 用与页面相同的算法跑一遍"预览文本"生成，确认与 ivlsim 的读法一致。
// 关键点：key 是**有序对**（i 主 j 客），A-B 与 B-A 是两个独立格子 → 共 N*(N-1) 场。
//
// 用法（默认路径按仓库结构解析，可从任意目录调用）：
//   node cpp/tools/test_panel.js [面板.html] [赛程.txt]
const fs = require('fs');
const path = require('path');

const HERE = __dirname;
const CPP = path.resolve(HERE, '..');
const ROOT = path.resolve(CPP, '..');
const panelPath = process.argv[2] || path.join(CPP, 'out', 'remaining_matches_panel.html');
const matchesPath = process.argv[3] || path.join(ROOT, 'data', 'remaining_matches.txt');

let failures = 0;
const check = (name, ok, detail) => {
  if (!ok) failures++;
  console.log(`  [${ok ? 'PASS' : 'FAIL'}] ${name}${detail ? ' — ' + detail : ''}`);
};

console.log('面板:', panelPath);
console.log('赛程:', matchesPath);

const html = fs.readFileSync(panelPath, 'utf8');
const teams = JSON.parse(html.match(/const TEAMS = (\[[^\]]*\]);/)[1]);
const def = JSON.parse(html.match(/const DEFAULT_SEL = (\[[^\]]*\]);/)[1]);
// 面板里必须内嵌"保存到哪儿"的绝对路径
const target = html.match(/<code>([^<]*remaining_matches\.txt)<\/code>/);

const N = teams.length;
const key = (i, j) => i + '-' + j;
const preview = (sel) => {
  const lines = [];
  for (let i = 0; i < N; i++)
    for (let j = 0; j < N; j++)
      if (i !== j && sel.has(key(i, j))) lines.push(teams[i] + ' ' + teams[j]);
  return lines.join('\n') + (lines.length ? '\n' : '');
};

const all = [];
for (let i = 0; i < N; i++)
  for (let j = 0; j < N; j++)
    if (i !== j) all.push(key(i, j));

console.log('队伍:', teams.join(', '));

check('可勾选格子 = N*(N-1)', all.length === N * (N - 1), `${all.length} (应为 ${N * (N - 1)})`);
check('面板内嵌目标文件绝对路径', !!target, target ? target[1] : '没找到 <code>…remaining_matches.txt</code>');

const text = preview(new Set(def));
const lines = text.split('\n').filter(Boolean);
console.log('  面板默认勾选:', def.length, '场 → 预览', lines.length, '行');

// 每队出场次数（主 + 客）：只有"全选 90 场双循环"时才是 2*(N-1) = 18。
// 面板默认跟着真实赛程走（当前赛季还没打完，每队场次天然不等），
// 所以这个断言只在全选时生效，其余情况只报数不判 FAIL。
const perTeam = teams.map(() => 0);
lines.forEach(l => {
  const [a, b] = l.split(' ');
  perTeam[teams.indexOf(a)]++;
  perTeam[teams.indexOf(b)]++;
});
if (def.length === all.length) {
  check('每队出场次数 = 2*(N-1)', perTeam.every(x => x === 2 * (N - 1)),
        `${perTeam.join(',')} (应为 ${2 * (N - 1)})`);
} else {
  console.log(`  [SKIP] 每队出场次数 = 2*(N-1) — 只勾了 ${def.length}/${all.length} 场，各队场次本就不同：${perTeam.join(',')}`);
}

// 与 data/remaining_matches.txt（非注释行）比对
const repo = fs.readFileSync(matchesPath, 'utf8')
  .split(/\r?\n/).map(s => s.trim())
  .filter(s => s && !s.startsWith('#')).sort().join('\n');
const panel = text.split('\n').filter(Boolean).sort().join('\n');
check('预览与赛程文件一致', repo === panel,
      `面板 ${lines.length} 行 vs 文件 ${repo.split('\n').filter(Boolean).length} 行`);

// === 关键回归：双向是两场独立比赛、不互相绑定 ===
const onlyAB = new Set([key(0, 1)]);
check('只勾 A-B → 1 行', preview(onlyAB).split('\n').filter(Boolean).length === 1);
const both = new Set([key(0, 1), key(1, 0)]);
check('A-B 与 B-A 同时勾 → 2 行', preview(both).split('\n').filter(Boolean).length === 2);
check('A-B 与 B-A 是两个不同 key', key(0, 1) !== key(1, 0));
check('空选择 → 空预览', preview(new Set()) === '');

const inverted = all.filter(x => !def.includes(x));
console.log('  反选后剩余格子数:', inverted.length);
console.log(failures === 0 ? '\n[PASS] 对局面板回归测试全部通过' : `\n[FAIL] ${failures} 项未通过`);
process.exit(failures === 0 ? 0 : 1);
