@echo off
setlocal DisableDelayedExpansion
set "TWMN_SETUP_ROOT=%~dp0"
set "TWMN_SETUP_TARGET=%~1"
(
powershell.exe -NoProfile -STA -ExecutionPolicy Bypass -Command "$ErrorActionPreference='Stop'; $u=New-Object Text.UTF8Encoding($false,$true); $s=[IO.File]::ReadAllText((Join-Path $env:TWMN_SETUP_ROOT 'resources/setup/Manage.ps1'),$u); & ([scriptblock]::Create($s)) -ScriptRoot $env:TWMN_SETUP_ROOT -Target $env:TWMN_SETUP_TARGET -Action Setup -ShowExitPrompt"
if errorlevel 1 (
pause >nul
exit /b 1
)
exit /b 0
)
