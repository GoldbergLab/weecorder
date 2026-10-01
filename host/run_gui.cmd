@echo off
cd /d "%~dp0"
python -m weecorder_gui
if errorlevel 1 pause
