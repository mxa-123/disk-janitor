@echo off
chcp 65001 >nul
setlocal
set "ROOT=%~dp0"

if exist "%ROOT%DiskJanitor.exe" (
  start "" "%ROOT%DiskJanitor.exe"
  exit /b 0
)
if exist "%ROOT%dist\DiskJanitor.exe" (
  start "" "%ROOT%dist\DiskJanitor.exe"
  exit /b 0
)

echo.
echo 没有找到 DiskJanitor.exe。
echo 请先运行 app\build.bat 编译（需要 MinGW-w64 gcc 和 windres）。
echo.
pause
