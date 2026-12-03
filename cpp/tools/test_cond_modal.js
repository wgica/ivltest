// 条件弹窗回归测试：校验报告里内嵌的 140 格条件 JSON 结构、cpp-only 隔离、以及弹窗 JS 语法。
// 用法: node tools/test_cond_modal.js [报告路径]  (默认 cpp/out/ivl_prediction_report_1B.html)
const fs = require('fs');
const path = require('path');

const reportPath = process.argv[2] || path.join(__dirname, '..', 'out', 'ivl_prediction_report_1B.html');
const html = fs.readFileSync(reportPath, 'utf8');

let failures = 0;
const check = (name, ok, detail) => {
  if (!ok) failures++;
  console.log(`  [${ok ? 'PASS' : 'FAIL'}] ${name}${detail ? ' — ' + detail : ''}`);
};

// 1) cpp-only 剥离后不应残留 ivl-cond-，且模态框内不得出现 prob-value（以免 compare_report.py 配对错格）
const stripped = html
  .replace(/[ \t]*\n[ \t]*(?:<!-- cpp-only:start -->|\/\* cpp-only:start \*\/).*?(?:<!-- cpp-only:end -->|\/\* cpp-only:end \*\/)[ \t]*/gs, '');
check('cpp-only 剥离后无 ivl-cond- 残留', !stripped.includes('ivl-cond-') && !stripped.includes('cond-modal'));

const modalMatch = html.match(/<div class="cond-backdrop"[\s\S]*?<\/script>\s*<!-- cpp-only:end -->/);
check('弹窗与脚本完整包在 cpp-only 块内', !!modalMatch);
if (modalMatch) {
  check('弹窗内部不包含 prob-value class', !modalMatch[0].includes('prob-value'));
}

// 2) 提取并解析 ivl-cond-data JSON
const dataMatch = html.match(/<script id="ivl-cond-data" type="application\/json">([\s\S]*?)<\/script>/);
check('存在 ivl-cond-data JSON 脚本', !!dataMatch);

if (dataMatch) {
  let data = null;
  let parseErr = null;
  try {
    data = JSON.parse(dataMatch[1]);
  } catch (e) {
    parseErr = e;
  }
  check('JSON 合法可解析', !!data, parseErr ? parseErr.message : `samples=${data.samples}`);

  if (data) {
    const teamKeys = Object.keys(data.teams || {});
    check('包含 10 支队伍', teamKeys.length === 10, `实际 ${teamKeys.length}`);
    const matchCount = Array.isArray(data.matches) ? data.matches.length : -1;
    check('matches 列表合法', matchCount >= 0, `共 ${matchCount} 场`);

    const validKinds = new Set(['normal', 'impossible', 'locked', 'rare']);
    let totalCells = 0;
    let badCell = '';
    const counts = { normal: 0, impossible: 0, locked: 0, rare: 0 };

    for (const t of teamKeys) {
      const td = data.teams[t];
      if (!Array.isArray(td.g) || td.g.length !== 4 || !Array.isArray(td.r) || td.r.length !== 10) {
        badCell = `${t} g/r 数组长度异常`;
        break;
      }
      const allCells = td.g.concat(td.r);
      for (let i = 0; i < allCells.length; i++) {
        totalCells++;
        const c = allCells[i];
        if (!c || !validKinds.has(c.k) || typeof c.p !== 'string' || !c.p.length) {
          badCell = `${t}[${i}] k=${c && c.k} p=${c && c.p}`;
          break;
        }
        counts[c.k]++;
        if ((c.k === 'impossible' || c.k === 'locked' || c.k === 'rare') && (!c.m || typeof c.m !== 'string')) {
          badCell = `${t}[${i}] (${c.k}) 缺少说明文案`;
          break;
        }
        if (c.k === 'normal') {
          for (const pt of (c.pt || [])) {
            if (typeof pt.cp !== 'number' || pt.cp < 0 || pt.cp > 100.1 ||
                typeof pt.hr !== 'number' || pt.hr < 0 || pt.hr > 100.1) {
              badCell = `${t}[${i}] 路径概率越界 cp=${pt.cp} hr=${pt.hr}`;
              break;
            }
          }
          for (const lv of (c.lv || [])) {
            if (!Number.isInteger(lv.i) || lv.i < 0 || lv.i >= matchCount) {
              badCell = `${t}[${i}] leverage 越界 matchIdx=${lv.i}`;
              break;
            }
          }
        }
        if (badCell) break;
      }
      if (badCell) break;
    }

    check('140 格结构与数值校验全部通过', totalCells === 140 && !badCell,
      badCell || `140 格（常规 ${counts.normal} / 锁定 ${counts.locked} / 极罕见 ${counts.rare} / 不可能 ${counts.impossible}）`);
  }
}

// 3) 弹窗脚本语法检查（必须位于第 2 个可执行 <script>）
const execScripts = [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)];
check('存在第二个可执行 <script>（不破坏 test_stats_sort.js）', execScripts.length >= 2, `共 ${execScripts.length} 个`);
if (execScripts.length >= 2) {
  let syntaxOk = true;
  let errMsg = '';
  try {
    new Function(execScripts[1][1]);
  } catch (e) {
    syntaxOk = false;
    errMsg = e.message;
  }
  check('弹窗 JS 脚本语法正确', syntaxOk, errMsg || `${execScripts[1][1].length} chars`);
}

console.log(failures === 0 ? '\n[PASS] 条件弹窗回归测试全部通过' : `\n[FAIL] ${failures} 项未通过`);
process.exit(failures === 0 ? 0 : 1);
