@echo off
rem IVL 名次情景分析：独立于主预测平台的功能入口
chcp 65001 >nul
setlocal
set PY=python
if exist "C:\Python314\python.exe" set PY=C:\Python314\python.exe
"%PY%" "%~dp0ivl.py" %*
endlocal
