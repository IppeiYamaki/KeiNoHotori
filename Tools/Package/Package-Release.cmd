@echo off
rem Package-Release.cmd: runs Package-Release.ps1 (FW12-AST-002) with -ExecutionPolicy Bypass for this run only.
rem The machine and user execution policy are not changed. Arguments are passed through (for example -AllowDirty).
rem Double-click: waits for a key at the end so that the result can be read.
setlocal
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Package-Release.ps1" %*
set "PACKAGE_EXIT_CODE=%ERRORLEVEL%"
if "%~1"=="" pause
exit /b %PACKAGE_EXIT_CODE%
