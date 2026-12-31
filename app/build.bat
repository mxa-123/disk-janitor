@echo off
chcp 65001 >nul
setlocal
set "ROOT=%~dp0.."
cd /d "%ROOT%"

set "CC=C:\msys64\ucrt64\bin\gcc.exe"
set "RC=C:\msys64\ucrt64\bin\windres.exe"
if not exist "%CC%" set "CC=gcc"
if not exist "%RC%" set "RC=windres"

if not exist "build" mkdir "build"

echo [1/3] compiling resources ...
"%RC%" app\app.rc -O coff -o build\app.res
if errorlevel 1 goto fail

echo [2/3] compiling C source ...
"%CC%" -O2 -s -municode -mwindows -finput-charset=UTF-8 ^
  -static -static-libgcc ^
  app\disk_janitor.c build\app.res -o build\DiskJanitor.exe ^
  -lcomctl32 -lshell32 -luser32 -lgdi32 -ladvapi32 -luxtheme
if errorlevel 1 goto fail

echo [3/3] copying exe ...
copy /y build\DiskJanitor.exe "%ROOT%\DiskJanitor.exe" >nul
echo Built: %ROOT%\DiskJanitor.exe
exit /b 0

:fail
echo Build failed.
exit /b 1
