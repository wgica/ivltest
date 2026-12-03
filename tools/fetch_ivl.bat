@echo off
rem IVL 赛程/赛果抓取（等价于 node tools\fetch_ivl_results.mjs %*）
node "%~dp0fetch_ivl_results.mjs" %*
