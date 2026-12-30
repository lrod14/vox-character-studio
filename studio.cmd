@echo off
setlocal
cd /d "%~dp0" || exit /b 1
set "release=%~dp0build\Release"
if not exist "%release%\VoxelCharacterStudio.exe" goto rebuild
findstr /L /C:"action('assembly')" "%release%\ui\workstation.rml" >nul 2>nul
if not errorlevel 1 goto launch
:rebuild
call "%~dp0build.cmd"
if errorlevel 1 exit /b 1
:launch
start "" "%release%\VoxelCharacterStudio.exe" %*
