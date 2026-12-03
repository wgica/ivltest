@echo off
rem ===================================================================
rem  ivlsim build script (Windows / MSVC)
rem
rem  Usage:
rem     build.bat          build Release + self test + panel regression tests
rem     build.bat clean    wipe build dir, then build
rem
rem  Data files live in ..\data (stats.txt / remaining_matches.txt / now_score.json);
rem  panels and reports are written to out\ (next to build\).
rem
rem  NOTE: cl.exe is not on PATH on this machine, so we locate and call
rem        vcvars64.bat first (vswhere + common install paths).
rem  NOTE: keep this file ASCII-only -- cmd.exe parses .bat with the
rem        OEM/ANSI code page, so non-ASCII text breaks parsing.
rem ===================================================================
setlocal enabledelayedexpansion
cd /d "%~dp0"

set "OUT=build"
if /i "%~1"=="clean" (
    if exist "%OUT%" rmdir /s /q "%OUT%"
)

rem ---------- 1. locate vcvars64.bat ----------
set "VCVARS="
if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" (
    for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2^>nul`) do set "VCVARS=%%i\VC\Auxiliary\Build\vcvars64.bat"
)
if not defined VCVARS (
    for %%d in ("D:\tool\VS2022" "C:\Program Files\Microsoft Visual Studio\2022\Community" "C:\Program Files\Microsoft Visual Studio\2022\Professional" "C:\Program Files\Microsoft Visual Studio\2022\Enterprise" "C:\Program Files\Microsoft Visual Studio\18" "C:\Program Files (x86)\Microsoft Visual Studio\2019\Community") do (
        if exist "%%~d\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%%~d\VC\Auxiliary\Build\vcvars64.bat"
    )
)
if not defined VCVARS (
    echo [ERROR] vcvars64.bat not found. Install the "Desktop development with C++" workload.
    exit /b 1
)
echo [1/6] vcvars: %VCVARS%
rem ---------- 2. compile ----------
where cl.exe >nul 2>nul
if errorlevel 1 (
    call "%VCVARS%" >nul
    if errorlevel 1 ( echo [ERROR] failed to run vcvars64.bat & exit /b 1 )
)
if not exist "%OUT%" mkdir "%OUT%"
echo [2/6] cl.exe /O2 /utf-8 /arch:AVX2  (ivlsim)
cl.exe /nologo /std:c++17 /EHsc /O2 /utf-8 /W4 /arch:AVX2 /Fe:"%OUT%\ivlsim.exe" /Fo:"%OUT%\\" src\main.cpp
if errorlevel 1 ( echo [ERROR] compile ivlsim failed & exit /b 1 )

echo [3/6] cl.exe /O2 /utf-8  (ivltable)
cl.exe /nologo /std:c++17 /EHsc /O2 /utf-8 /W4 /arch:AVX2 /Fe:"%OUT%\ivltable.exe" /Fo:"%OUT%\ivltable.obj" src\ivltable.cpp
if errorlevel 1 ( echo [ERROR] compile ivltable failed & exit /b 1 )

echo [4/6] cl.exe /O2 /utf-8  (ivlscore)
cl.exe /nologo /std:c++17 /EHsc /O2 /utf-8 /W4 /arch:AVX2 /Fe:"%OUT%\ivlscore.exe" /Fo:"%OUT%\ivlscore.obj" src\ivlscore.cpp
if errorlevel 1 ( echo [ERROR] compile ivlscore failed & exit /b 1 )

rem ---------- 5. self test ----------
echo [5/6] self test:
"%OUT%\ivlsim.exe" --selftest
if errorlevel 1 ( echo [ERROR] self test failed & exit /b 1 )

rem ---------- 6. panel regression tests (need node + ..\data) ----------
set "NODE="
where node >nul 2>nul && set "NODE=node"
if not defined NODE (
    echo [6/6] node not found -- skip panel regression tests
) else if not exist "..\data\stats.txt" (
    echo [6/6] ..\data\stats.txt not found -- skip panel regression tests
) else (
    echo [6/6] panel regression tests:
    "%OUT%\ivltable.exe" >nul
    "%OUT%\ivlscore.exe" >nul
    %NODE% tools\test_panel.js
    if errorlevel 1 ( echo [ERROR] test_panel failed & exit /b 1 )
    %NODE% tools\test_score_panel.js
    if errorlevel 1 ( echo [ERROR] test_score_panel failed & exit /b 1 )
    rem report "team average score" table sort script (node DOM shim, no browser needed)
    "%OUT%\ivlsim.exe" --no-input --sim 100000 --out out\_sort_check.html >nul
    if errorlevel 1 ( echo [ERROR] temp report generation failed & exit /b 1 )
    %NODE% tools\test_stats_sort.js out\_sort_check.html
    if errorlevel 1 ( echo [ERROR] test_stats_sort failed & exit /b 1 )
    %NODE% tools\test_cond_modal.js out\_sort_check.html
    if errorlevel 1 ( echo [ERROR] test_cond_modal failed & exit /b 1 )
    del /q out\_sort_check.html
)

echo.
echo Build OK:
echo   %~dp0%OUT%\ivlsim.exe     -- simulation + HTML report
echo   %~dp0%OUT%\ivltable.exe   -- match picker panel  -^> ..\data\remaining_matches.txt
echo   %~dp0%OUT%\ivlscore.exe   -- score editor panel  -^> ..\data\now_score.json
echo Note: panels and reports are written to %~dp0out\
echo Try:
echo   "%OUT%\ivltable.exe"    [pick matches]
echo   "%OUT%\ivlscore.exe"    [edit current scores]
echo   "%OUT%\ivlsim.exe" --no-input --sim 1000000
endlocal
