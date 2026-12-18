@echo off
rem MKDD-NX character picker: draws the pictures once, then opens the page in your browser.
cd /d "%~dp0"
py -3 charpicker.py %*
pause
