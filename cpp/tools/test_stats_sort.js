// 得分表排序脚本的回归测试：直接从生成的报告里抽 <script>，用极简 DOM 垫片跑一遍。
// 用法: node tools/test_stats_sort.js [报告路径]  (run inside cpp/; default ../out/ivl_prediction_report_1B.html)
const fs = require('fs');
const path = require('path');
const reportPath = process.argv[2] || path.join(__dirname, '..', 'out', 'ivl_prediction_report_1B.html');
const html = fs.readFileSync(reportPath, 'utf8');
const m = html.match(/<script>([\s\S]*?)<\/script>/);
if (!m) { console.error('报告里没有 <script>'); process.exit(2); }
const src = m[1];

// ---- 极简 DOM 垫片：只实现报告排序脚本真正用到的接口 ----
function ClassList() {
  this.set = new Set();
}
ClassList.prototype.add = function () { for (const c of arguments) this.set.add(c); };
ClassList.prototype.remove = function () { for (const c of arguments) this.set.delete(c); };
ClassList.prototype.contains = function (c) { return this.set.has(c); };

function Ctx() {}
Ctx.prototype.classList = null;

function makeEl(attrs, className) {
  const el = {
    _attrs: Object.assign({}, attrs || {}),
    classList: new ClassList(),
    getAttribute(k) { return Object.prototype.hasOwnProperty.call(this._attrs, k) ? this._attrs[k] : null; },
  };
  if (className) className.split(' ').forEach(c => el.classList.add(c));
  return el;
}

// 数据：来自真实报告里的 10 行（队名 + data-rank + 12 个 data-v）
const data = [
  ['WOLVES', '1.71','1.93','2.50','1.97','3.07','2.21','2.13','2.53','2.39','2.07','2.31','2.25'],
  ['ACT',    '1.93','1.79','1.70','1.83','2.57','2.43','2.40','2.44','2.25','2.11','2.05','2.13'],
  ['GR',     '1.36','1.64','2.23','1.74','2.93','2.71','3.00','2.86','2.14','2.18','2.62','2.30'],
  ['WBG',    '1.60','1.93','2.21','1.91','2.47','2.40','2.29','2.36','2.03','2.17','2.25','2.14'],
  ['MRC',    '1.40','1.47','1.78','1.48','2.60','2.40','3.00','2.57','2.00','1.93','2.39','2.02'],
  ['DOU5',   '1.71','2.00','1.42','1.73','2.36','2.50','1.92','2.27','2.04','2.25','1.67','2.00'],
  ['GG',     '1.43','1.79','1.92','1.70','2.21','2.36','1.75','2.26','1.82','2.07','1.83','1.98'],
  ['FPX.ZQ', '1.69','1.75','1.21','1.57','2.69','2.56','2.50','2.60','2.19','2.16','1.86','2.09'],
  ['TE',     '1.07','1.50','1.40','1.31','2.43','2.43','2.80','2.51','1.75','1.96','2.10','1.91'],
  ['ASC',    '1.25','1.25','1.13','1.20','2.88','2.31','3.50','2.78','2.06','1.78','2.31','1.99'],
];

const rows = data.map((d, idx) => {
  const tr = makeEl({ 'data-rank': String(idx) });
  tr.cells = [];
  const name = makeEl({}, 'stat-team');
  name.textContent = d[0];
  tr.cells.push(name);
  for (let c = 1; c <= 12; ++c) {
    tr.cells.push(makeEl({ 'data-v': d[c] }, 'stat-cell'));
  }
  return tr;
});

const tbody = {
  rows: rows.slice(),
  appendChild(node) {
    const i = this.rows.indexOf(node);
    if (i >= 0) this.rows.splice(i, 1);
    this.rows.push(node);
  },
};

function makeHeads(tag) {
  return [0,1,2,3,4,5,6,7,8,9,10,11,12].map(c => {
    const h = makeEl({ 'data-col': String(c), 'data-sort-type': c === 0 ? 'rank' : 'num' });
    h._tag = tag + c;
    return h;
  });
}

const heads = makeHeads('avg');

const table = {
  tBodies: [tbody],
  tHead: { querySelectorAll: () => heads },
};

heads.forEach(h => { h.closest = (sel) => (sel === 'table' ? table : null); });

// ---- 第二张表（得失比视图）：结构与第一张相同，用来验证两张表各自记排序状态 ----
const data2 = [
  ['WOLVES', '0.73','0.87','1.43','0.91','2.53','1.15','1.06','1.52','1.34','1.00','1.23','1.17'],
  ['ACT',    '0.91','0.77','0.77','0.83','1.65','1.48','1.19','1.41','1.22','1.07','0.96','1.08'],
  ['GR',     '0.51','0.70','1.00','0.73','2.15','1.74','2.00','1.87','1.05','1.10','1.39','1.16'],
  ['WBG',    '0.63','0.94','1.19','0.89','1.48','1.44','1.19','1.34','0.97','1.16','1.19','1.09'],
  ['MRC',    '0.54','0.50','0.88','0.59','1.63','1.29','1.76','1.47','0.95','0.81','1.24','0.93'],
  ['DOU5',   '0.73','0.97','0.50','0.72','1.38','1.59','0.85','1.24','1.00','1.24','0.66','0.95'],
  ['GG',     '0.55','0.79','0.93','0.75','1.18','1.26','0.77','1.17','0.81','1.00','0.84','0.94'],
  ['FPX.ZQ', '0.69','0.78','0.39','0.61','1.95','1.58','1.35','1.63','1.15','1.11','0.74','1.00'],
  ['TE',     '0.34','0.59','0.52','0.48','1.44','1.48','1.88','1.49','0.72','0.94','0.98','0.85'],
  ['ASC',    '0.43','0.42','0.36','0.39','2.19','1.32','3.50','1.97','0.97','0.75','1.12','0.89'],
];
const rows2 = data2.map((d, idx) => {
  const tr = makeEl({ 'data-rank': String(idx) });
  tr.cells = [makeEl({}, 'stat-team')];
  tr.cells[0].textContent = d[0];
  for (let c = 1; c <= 12; ++c) tr.cells.push(makeEl({ 'data-v': d[c] }, 'stat-cell'));
  return tr;
});
const tbody2 = {
  rows: rows2.slice(),
  appendChild(node) {
    const i = this.rows.indexOf(node);
    if (i >= 0) this.rows.splice(i, 1);
    this.rows.push(node);
  },
};
const heads2 = makeHeads('ratio');
const table2 = {
  tBodies: [tbody2],
  tHead: { querySelectorAll: () => heads2 },
};
heads2.forEach(h => { h.closest = (sel) => (sel === 'table' ? table2 : null); });

// ---- 第三张表（场均净胜分视图）：含正负值，用来验证三张表各自记排序状态 ----
const data3 = [
  ['WOLVES', '-0.60','-0.35','+0.75','-0.20','+1.90','+0.40','+0.15','+0.90','+0.65','+0.02','+0.45','+0.35'],
  ['ACT',    '-0.15','-0.45','-0.45','-0.33','+0.95','+0.75','+0.30','+0.70','+0.40','+0.15','-0.07','+0.18'],
  ['GR',     '-1.30','-0.70','0.00', '-0.65','+1.55','+1.10','+1.40','+1.35','+0.12','+0.20','+0.70','+0.35'],
  ['WBG',    '-0.95','-0.35','+0.35','-0.32','+0.75','+0.80','+0.35','+0.62','-0.10','+0.22','+0.35','+0.15'],
  ['MRC',    '-1.20','-1.40','-0.25','-1.00','+1.00','+0.55','+1.20','+0.85','-0.10','-0.42','+0.48','-0.08'],
  ['DOU5',   '-0.90','-0.35','-1.40','-0.80','+0.70','+0.95','-0.30','+0.45','-0.10','+0.30','-0.85','-0.18'],
  ['GG',     '-1.20','-0.45','-0.15','-0.60','+0.35','+0.45','-0.55','+0.25','-0.42','0.00', '-0.35','-0.17'],
  ['FPX.ZQ', '-0.75','-0.50','-1.90','-0.95','+1.30','+0.90','+0.65','+0.95','+0.28','+0.20','-0.62','0.00'],
  ['TE',     '-2.05','-1.05','-1.35','-1.45','+0.70','+0.80','+1.30','+0.85','-0.68','-0.12','-0.02','-0.30'],
  ['ASC',    '-1.70','-1.75','-2.00','-1.80','+1.75','+0.80','+2.50','+1.55','+0.02','-0.48','+0.25','-0.12'],
];
const rows3 = data3.map((d, idx) => {
  const tr = makeEl({ 'data-rank': String(idx) });
  tr.cells = [makeEl({}, 'stat-team')];
  tr.cells[0].textContent = d[0];
  for (let c = 1; c <= 12; ++c) tr.cells.push(makeEl({ 'data-v': d[c] }, 'stat-cell'));
  return tr;
});
const tbody3 = {
  rows: rows3.slice(),
  appendChild(node) {
    const i = this.rows.indexOf(node);
    if (i >= 0) this.rows.splice(i, 1);
    this.rows.push(node);
  },
};
const heads3 = makeHeads('net');
const table3 = {
  tBodies: [tbody3],
  tHead: { querySelectorAll: () => heads3 },
};
heads3.forEach(h => { h.closest = (sel) => (sel === 'table' ? table3 : null); });

// ---- 视图切换用的卡片：三个面板 + 三颗按钮 ----
const panels = [
  { id: 'stat-view-avg', style: {} },
  { id: 'stat-view-ratio', style: {} },
  { id: 'stat-view-net', style: {} },
];
const viewBtns = [
  { _attrs: { 'data-view': 'avg' }, className: 'stat-view-btn active' },
  { _attrs: { 'data-view': 'ratio' }, className: 'stat-view-btn' },
  { _attrs: { 'data-view': 'net' }, className: 'stat-view-btn' },
];
const card = { getElementsByClassName: () => panels };
const box = {
  getElementsByTagName: () => viewBtns,
  parentNode: card,
};
viewBtns.forEach(b => {
  b.getAttribute = (k) => (Object.prototype.hasOwnProperty.call(b._attrs, k) ? b._attrs[k] : null);
  b.parentNode = box;
});
const storage = {};

// 执行报告脚本（差分开关那段会因为 document 不存在而跳过）
global.document = {
  getElementById: () => null,
  querySelector: (sel) => (sel.indexOf('net') >= 0 ? viewBtns[2] : (sel.indexOf('ratio') >= 0 ? viewBtns[1] : viewBtns[0])),
  body: { classList: new ClassList() },
};
global.window = {
  localStorage: {
    getItem: (k) => (Object.prototype.hasOwnProperty.call(storage, k) ? storage[k] : null),
    setItem: (k, v) => { storage[k] = String(v); },
  },
};
eval(src);

function order() { return tbody.rows.map(r => r.cells[0].textContent); }
function expect(label, arr, exp) {
  const ok = arr.join(',') === exp.join(',');
  console.log((ok ? 'PASS' : 'FAIL') + '  ' + label);
  if (!ok) { console.log('   got     ', arr.join(',')); console.log('   expected', exp.join(',')); }
  return ok;
}

// 期望值直接按数据算（并列按 data-rank 兜底），避免手写错
function expectedOrder(col, desc) {
  return data.map((d, idx) => ({ name: d[0], rank: idx, v: parseFloat(d[col]) }))
    .sort((a, b) => (desc ? b.v - a.v : a.v - b.v) || (a.rank - b.rank))
    .map(x => x.name);
}

let allOk = true;
// 1) 按总平均 AVG（data-col=12）排序：首次点击数字列 -> 默认降序
ivlSortBy(heads[12]);
allOk &= expect('总平均降序', order(), expectedOrder(12, true));
allOk &= expect('表头标记 sorted-desc', heads[12].classList.contains('sorted-desc') ? ['y'] : ['n'], ['y']);
allOk &= expect('其它表头已清标记', heads[4].classList.contains('sorted-desc') ? ['y'] : ['n'], ['n']);

// 2) 再点同一列 -> 升序
ivlSortBy(heads[12]);
allOk &= expect('总平均升序', order(), expectedOrder(12, false));
allOk &= expect('表头标记 sorted-asc', heads[12].classList.contains('sorted-asc') ? ['y'] : ['n'], ['y']);

// 3) 按求生平均 AVGS（data-col=4）降序
ivlSortBy(heads[4]);
allOk &= expect('求生平均降序', order(), expectedOrder(4, true));

// 4) 并列处理：G1S(data-col=1) 有 1.71 两个（WOLVES/DOU5）与 1.71 -> 并列按当前排名兜底
const g1s = data.map(d => [d[0], parseFloat(d[1])]).sort((a, b) => b[1] - a[1]);
ivlSortBy(heads[1]);
const ord = order();
allOk &= expect('G1S 降序首行', [ord[0]], [g1s[0][0]]);
// 相同的值必须按 data-rank 升序（当前排名前后）出现
let tieOk = true;
for (let i = 1; i < ord.length; ++i) {
  const prev = parseFloat(rows.find(r => r.cells[0].textContent === ord[i-1]).cells[1].getAttribute('data-v'));
  const cur = parseFloat(rows.find(r => r.cells[0].textContent === ord[i]).cells[1].getAttribute('data-v'));
  if (prev === cur) {
    const rp = +rows.find(r => r.cells[0].textContent === ord[i-1]).getAttribute('data-rank');
    const rc = +rows.find(r => r.cells[0].textContent === ord[i]).getAttribute('data-rank');
    if (rp > rc) tieOk = false;
  }
}
allOk &= expect('并列时按排名兜底', tieOk ? ['y'] : ['n'], ['y']);

// 5) 点第一列 -> 回到当前排名顺序（data-col=0 用 data-rank 升序）
ivlSortBy(heads[0]);
allOk &= expect('第一列恢复排名序', order(), ['WOLVES','ACT','GR','WBG','MRC','DOU5','GG','FPX.ZQ','TE','ASC']);
allOk &= expect('第一列首次点击是升序', heads[0].classList.contains('sorted-asc') ? ['y'] : ['n'], ['y']);
// 再点一次 -> 降序（倒着排）
ivlSortBy(heads[0]);
allOk &= expect('第一列再点变降序', order(), ['ASC','TE','FPX.ZQ','GG','DOU5','MRC','WBG','GR','ACT','WOLVES']);

// 6) 两张表各记状态：第一张表（平均分）点总平均后，第二张表（得失比）第一次点自己的总平均
//    仍应是「数字列首次降序」，而不是接着第一张表的状态翻成升序
const orderBefore = order();
const headMarkBefore = heads[4].classList.contains('sorted-desc') ? 'sorted-desc' : 'none';
ivlSortBy(heads2[12]);
const ord2 = tbody2.rows.map(r => r.cells[0].textContent);
const exp2 = data2.map((d, idx) => ({ name: d[0], rank: idx, v: parseFloat(d[12]) }))
  .sort((a, b) => (b.v - a.v) || (a.rank - b.rank))
  .map(x => x.name);
allOk &= expect('第二张表首次点数字列即降序', ord2, exp2);
allOk &= expect('第二张表表头标记 sorted-desc', heads2[12].classList.contains('sorted-desc') ? ['y'] : ['n'], ['y']);
const headMarkAfter = heads[4].classList.contains('sorted-desc') ? 'sorted-desc' : 'none';
allOk &= expect('第一张表表头标记未受影响', [headMarkAfter], [headMarkBefore]);
allOk &= expect('第一张表的行序未被第二张表打乱', order(), orderBefore);

// 7) 视图切换：切到得失比与场均净胜分
ivlSwitchStatView(viewBtns[1]);
allOk &= expect('切到得失比：ratio 面板显示', [panels[1].style.display === '' ? 'shown' : 'hidden'], ['shown']);
allOk &= expect('切到得失比：avg 面板隐藏', [panels[0].style.display === 'none' ? 'hidden' : 'shown'], ['hidden']);
allOk &= expect('切到得失比：net 面板隐藏', [panels[2].style.display === 'none' ? 'hidden' : 'shown'], ['hidden']);
allOk &= expect('切换后按钮状态', [viewBtns[1].className.indexOf('active') >= 0 ? 'y' : 'n'], ['y']);
allOk &= expect('另一个按钮取消选中', [viewBtns[0].className.indexOf('active') >= 0 ? 'y' : 'n'], ['n']);
allOk &= expect('视图选择被记住(ratio)', [storage['ivl-stat-view'] || ''], ['ratio']);
// 切到场均净胜分
ivlSwitchStatView(viewBtns[2]);
allOk &= expect('切到场均净胜分：net 面板显示', [panels[2].style.display === '' ? 'shown' : 'hidden'], ['shown']);
allOk &= expect('切到场均净胜分：avg 面板隐藏', [panels[0].style.display === 'none' ? 'hidden' : 'shown'], ['hidden']);
allOk &= expect('切到场均净胜分：ratio 面板隐藏', [panels[1].style.display === 'none' ? 'hidden' : 'shown'], ['hidden']);
allOk &= expect('视图选择被记住(net)', [storage['ivl-stat-view'] || ''], ['net']);
// 切回来
ivlSwitchStatView(viewBtns[0]);
allOk &= expect('切回平均分：avg 面板显示', [panels[0].style.display === '' ? 'shown' : 'hidden'], ['shown']);

// 8) 第二张表也能回到排名序
ivlSortBy(heads2[0]);
allOk &= expect('第二张表第一列恢复排名序', tbody2.rows.map(r => r.cells[0].textContent),
  ['WOLVES','ACT','GR','WBG','MRC','DOU5','GG','FPX.ZQ','TE','ASC']);

// 9) 第三张表（场均净胜分）正负值排序与独立状态
ivlSortBy(heads3[12]);
const ord3 = tbody3.rows.map(r => r.cells[0].textContent);
const exp3 = data3.map((d, idx) => ({ name: d[0], rank: idx, v: parseFloat(d[12]) }))
  .sort((a, b) => (b.v - a.v) || (a.rank - b.rank))
  .map(x => x.name);
allOk &= expect('第三张表总净胜降序(含正负值与并列兜底)', ord3, exp3);
allOk &= expect('第三张表表头标记 sorted-desc', heads3[12].classList.contains('sorted-desc') ? ['y'] : ['n'], ['y']);
ivlSortBy(heads3[12]);
const ord3Asc = tbody3.rows.map(r => r.cells[0].textContent);
const exp3Asc = data3.map((d, idx) => ({ name: d[0], rank: idx, v: parseFloat(d[12]) }))
  .sort((a, b) => (a.v - b.v) || (a.rank - b.rank))
  .map(x => x.name);
allOk &= expect('第三张表总净胜升序(负数在前)', ord3Asc, exp3Asc);
ivlSortBy(heads3[0]);
allOk &= expect('第三张表第一列恢复排名序', tbody3.rows.map(r => r.cells[0].textContent),
  ['WOLVES','ACT','GR','WBG','MRC','DOU5','GG','FPX.ZQ','TE','ASC']);

console.log(allOk ? '\nALL PASS' : '\nSOME FAILED');
process.exit(allOk ? 0 : 1);
