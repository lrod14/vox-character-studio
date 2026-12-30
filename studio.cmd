@echo off
setlocal
cd /d "%~dp0" || exit /b 1
set "release=%~dp0build\Release"
if not exist "%release%\VoxelCharacterStudio.exe" goto rebuild
for %%d in (ui shaders) do for %%f in ("%%d\*") do (
    fc /b "%%f" "%release%\%%d\%%~nxf" >nul 2>nul
    if errorlevel 1 goto rebuild
)
powershell.exe -NoProfile -NonInteractive -Command "$exe=(Get-Item -LiteralPath 'build\Release\VoxelCharacterStudio.exe').LastWriteTimeUtc; if (Get-ChildItem src,include -Recurse -File | Where-Object LastWriteTimeUtc -gt $exe) {exit 1}"
if not errorlevel 1 goto launch
:rebuild
call "%~dp0build.cmd"
if errorlevel 1 exit /b 1
:launch
start "" "%release%\VoxelCharacterStudio.exe" %*
