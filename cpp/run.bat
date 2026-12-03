@echo off
rem ===================================================================
rem  ivlsim / ivltable launcher.
rem  Sets the UTF-8 code page so the Chinese console output is readable,
rem  then forwards the arguments to the right executable.
rem
rem     run.bat                      run ivlsim (double-click = wizard)
rem     run.bat --sim 1000000        run ivlsim with flags
rem     run.bat table                generate the match-picker web panel
rem     run.bat table --out x.html   args after "table" go to ivltable
rem     run.bat scores               generate the score editor panel
rem     run.bat scores --scores y.json   args after "scores" go to ivlscore
rem
rem  NOTE: data files live in ..\data (stats.txt / remaining_matches.txt /
rem        now_score.json) and are found automatically (cwd -^> cwd\data -^>
rem        exe dir and up). Panels/reports are always written to out\.
rem  NOTE: keep this file ASCII-only -- cmd.exe parses .bat with the
rem        OEM/ANSI code page, so non-ASCII text breaks parsing.
rem  NOTE: %* is NOT affected by `shift` (shift only rewrites %1..%9),
rem        so the tail is reassembled by hand below.
rem ===================================================================
setlocal enabledelayedexpansion
chcp 65001 >nul
cd /d "%~dp0"

if /i "%~1"=="table" goto :table
if /i "%~1"=="scores" goto :scores

set "EXE=%~dp0build\ivlsim.exe"
if not exist "%EXE%" (
    echo [ERROR] %EXE% not found. Run build.bat first.
    exit /b 1
)
"%EXE%" %*
exit /b %errorlevel%

:table
set "EXE=%~dp0build\ivltable.exe"
goto :passthrough

:scores
set "EXE=%~dp0build\ivlscore.exe"
goto :passthrough

:passthrough
if not exist "%EXE%" (
    echo [ERROR] %EXE% not found. Run build.bat first.
    exit /b 1
)
set "REST="
:collect
shift
if "%~1"=="" goto :run
set "REST=!REST! %1"
goto :collect

:run
"%EXE%"!REST!
exit /b %errorlevel%
