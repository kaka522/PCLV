@echo off
rem Wrapper: cmdline <keyword...>  ->  Get-ProcCmdLine.ps1
rem Examples:
rem   cmdline supertank
rem   cmdline tank -Split
rem   cmdline chrome -NameOnly -MaxWidth 120
setlocal
set "PS=pwsh"
where pwsh >nul 2>nul || set "PS=powershell"
"%PS%" -NoProfile -ExecutionPolicy Bypass -File "%~dp0Get-ProcCmdLine.ps1" %*
endlocal