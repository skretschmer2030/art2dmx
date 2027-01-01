@echo off
:: SPDX-License-Identifier: MIT
:: Copyright (c) 2026 Simon Kretschmer
REM Launch art2dmx sACN -> Unicast Art-Net Bridge GUI on Windows.
REM Automatically tries pyw (Windows Python Launcher), pythonw, py, or python.
REM To run at Windows login: press Win+R, type shell:startup, and create a shortcut to this .bat file.

where pyw >nul 2>nul
if %ERRORLEVEL% EQU 0 (
    start "" pyw "%~dp0sacn2artnet.py" %*
    exit /b 0
)

where pythonw >nul 2>nul
if %ERRORLEVEL% EQU 0 (
    start "" pythonw "%~dp0sacn2artnet.py" %*
    exit /b 0
)

where py >nul 2>nul
if %ERRORLEVEL% EQU 0 (
    start "" py "%~dp0sacn2artnet.py" %*
    exit /b 0
)

where python >nul 2>nul
if %ERRORLEVEL% EQU 0 (
    start "" python "%~dp0sacn2artnet.py" %*
    exit /b 0
)

echo Python was not found on this PC.
echo Install it with:  winget install -e --id Python.Python.3.12
echo Or download from: https://www.python.org/downloads/ (check "Add python.exe to PATH")
pause
