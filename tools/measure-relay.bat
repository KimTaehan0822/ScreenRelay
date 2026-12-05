@echo off
rem One click: measure ScreenRelay without menus. Stop with Ctrl+Shift+F12 in game.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0measure.ps1" -Auto
