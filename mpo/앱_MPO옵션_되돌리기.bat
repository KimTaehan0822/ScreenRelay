@echo off
chcp 65001 >nul
rem 관리자 권한이 필요합니다 (모든 사용자용 바로가기와 자동 실행 항목을 고치기 때문).
powershell -NoProfile -ExecutionPolicy Bypass -Command "Start-Process powershell -Verb RunAs -ArgumentList '-NoProfile -ExecutionPolicy Bypass -NoExit -File \"%~dp0app-mpo.ps1\" -Mode Revert'"
