@echo off
rem ===========================================================================
rem  update_ivl.bat — 手动一键刷新 IVL 比赛记录（双击即可，可选）
rem
rem  自动更新请看 tools/README.md 的「DSH 定时任务」一节；
rem  这个脚本只是给「想手动跑一次」的场合准备的外部入口。
rem
rem  做的事：
rem    1) 抓取官网最新赛程与比分   -> data/ivl_<赛季>_matches.json + _schedule.md
rem    2) 重算当前积分与剩余赛程   -> data/now_score.json + data/remaining_matches.txt
rem    3) 用 Liquipedia 补地图名/录像（失败不影响主流程）
rem    4) 输出追加到 logs/update_ivl.log
rem
rem  参数：直接透传给 fetch_ivl_results.mjs（如 --season 2025-秋季赛）
rem ===========================================================================
setlocal enabledelayedexpansion

rem 全程 UTF-8，否则中文日志会乱码
chcp 65001 >nul 2>&1

set "ROOT=%~dp0.."
cd /d "%ROOT%" || exit /b 1

if not exist "logs" mkdir "logs"
set "LOG=logs\update_ivl.log"

rem --- 日志超过 1MB 就轮转成 .1 ---
for %%A in ("%LOG%") do if %%~zA GTR 1000000 move /y "%LOG%" "%LOG%.1" >nul 2>&1

rem --- 找 node：优先用当前 PATH，其次常见安装位置 ---
set "NODE="
for %%i in (node.exe) do if not defined NODE set "NODE=%%~$PATH:i"
if not defined NODE if exist "D:\tool\node.js\node.exe" set "NODE=D:\tool\node.js\node.exe"
if not defined NODE if exist "%ProgramFiles%\nodejs\node.exe" set "NODE=%ProgramFiles%\nodejs\node.exe"
if not defined NODE if exist "%LOCALAPPDATA%\Programs\nodejs\node.exe" set "NODE=%LOCALAPPDATA%\Programs\nodejs\node.exe"
if not defined NODE (
  echo [%DATE% %TIME%] ERROR: 找不到 node.exe，请安装 Node.js 或把 node 加入 PATH>>"%LOG%"
  exit /b 127
)

echo.>>"%LOG%"
echo ===== %DATE% %TIME% =====>>"%LOG%"
echo [node] !NODE!>>"%LOG%"

"!NODE!" tools\fetch_ivl_results.mjs --update-project-data --liquipedia %* >>"%LOG%" 2>&1
set RC=!ERRORLEVEL!

rem --- 第二步：从官网小局数据重算队伍实力统计 data\stats.txt ---
if !RC! EQU 0 (
  echo [stats] update_stats.mjs>>"%LOG%"
  "!NODE!" tools\update_stats.mjs >>"%LOG%" 2>&1
  if !ERRORLEVEL! NEQ 0 (
    echo [stats] FAILED，stats.txt 未更新（模拟仍用旧统计，结果会偏旧）>>"%LOG%"
    set RC=1
  )
)
rem --- 第三步：数据变了就重跑 C++ 蒙特卡洛模拟，刷新预测报告 HTML ---
if !RC! EQU 0 if exist "cpp\build\ivlsim.exe" (
  echo [report] ivlsim --no-input --sim 1000000>>"%LOG%"
  cpp\build\ivlsim.exe --no-input --sim 1000000 --data data\stats.txt --scores data\now_score.json --matches data\remaining_matches.txt --out cpp\out\ivl_prediction_report_1M.html >>"%LOG%" 2>&1
  if !ERRORLEVEL! NEQ 0 echo [report] FAILED 预测报告未更新>>"%LOG%"
)

if !RC! NEQ 0 (echo [%DATE% %TIME%] FAILED exit=!RC!>>"%LOG%") else (echo [%DATE% %TIME%] OK>>"%LOG%")

exit /b !RC!
