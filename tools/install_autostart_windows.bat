@echo off
:: SPDX-License-Identifier: MIT
:: Copyright (c) 2026 Simon Kretschmer
REM ============================================================================
REM One-time installer for art2dmx sACN -> Unicast Art-Net Bridge on Windows.
REM 1. Unblocks files (removes Windows "Herausgeber konnte nicht identifiziert
REM    werden" / Mark-of-the-Web security prompt).
REM 2. Creates a direct pyw.exe shortcut in the Windows Autostart folder
REM    (shell:startup) so the GUI starts automatically on login without popups.
REM ============================================================================

set "SCRIPT_DIR=%~dp0"
set "PY_SCRIPT=%SCRIPT_DIR%sacn2artnet.py"
set "STARTUP_LNK=%APPDATA%\Microsoft\Windows\Start Menu\Programs\Startup\art2dmx-sacn2artnet.lnk"

echo [1/2] Removing Windows Mark-of-the-Web (Unblock-File)...
powershell -NoProfile -ExecutionPolicy Bypass -Command ^
    "Get-ChildItem -Path '%SCRIPT_DIR%' -File | Unblock-File -ErrorAction SilentlyContinue"

echo [2/2] Creating Windows Autostart shortcut:
echo       %STARTUP_LNK%

powershell -NoProfile -ExecutionPolicy Bypass -Command ^
    "$pyw = (Get-Command pyw.exe -ErrorAction SilentlyContinue).Source; " ^
    "if (-not $pyw) { $pyw = (Get-Command pythonw.exe -ErrorAction SilentlyContinue).Source }; " ^
    "if (-not $pyw) { Write-Error 'pyw.exe / pythonw.exe not found! Install Python 3 first.'; exit 1 }; " ^
    "$ws = New-Object -ComObject WScript.Shell; " ^
    "$sc = $ws.CreateShortcut('%STARTUP_LNK%'); " ^
    "$sc.TargetPath = $pyw; " ^
    "$sc.Arguments = '\"%PY_SCRIPT%\"'; " ^
    "$sc.WorkingDirectory = '%SCRIPT_DIR%'; " ^
    "$sc.Description = 'art2dmx sACN to Unicast Art-Net Bridge'; " ^
    "$sc.Save(); " ^
    "Write-Host 'SUCCESS: Autostart shortcut created using' $pyw -ForegroundColor Green"

echo.
echo Starting art2dmx Bridge now...
start "" "%STARTUP_LNK%"
pause
