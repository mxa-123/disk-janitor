@echo off
chcp 65001 >nul
setlocal
set "ROOT=%~dp0"
set "ENGINE=%ROOT%scripts\clean-drive.ps1"
set "DATA=%LOCALAPPDATA%\disk-janitor"
if not exist "%DATA%" mkdir "%DATA%"

:menu
cls
echo.
echo   disk-janitor 命令行
echo   ------------------
echo   1. 扫描（不会删任何东西）
echo   2. 清理（清理前会再问一次）
echo   3. 打开报告目录
echo   0. 退出
echo.
set /p "CH=请选择 [0-3]: "
if "%CH%"=="0" goto end
if "%CH%"=="1" goto scan
if "%CH%"=="2" goto clean
if "%CH%"=="3" goto open
goto menu

:scan
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%ENGINE%" -ReportPath "%DATA%\report.json" -LogPath "%DATA%\clean.log"
pause
goto menu

:clean
choice /c YN /n /m "确认真正清理？输入 Y 继续，N 取消: "
if errorlevel 2 goto menu
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%ENGINE%" -Apply -ReportPath "%DATA%\report.json" -LogPath "%DATA%\clean.log"
pause
goto menu

:open
start "" "%DATA%"
goto menu

:end
endlocal
