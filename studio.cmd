@echo off
setlocal
cd /d "%~dp0" || exit /b 1
if not defined STUDIO_BUILD set "STUDIO_BUILD=build"
set "release=%~dp0%STUDIO_BUILD%\Release"
if not exist "%release%\VoxelCharacterStudio.exe" goto rebuild
for %%d in (ui shaders) do for %%f in ("%%d\*") do (
    fc /b "%%f" "%release%\%%d\%%~nxf" >nul 2>nul
    if errorlevel 1 goto rebuild
)
for %%n in (Alden Rowan Alden-IronGuard) do (
    if exist "assets\%%n.json" (
        fc /b "assets\%%n.json" "%release%\presets\%%n.json" >nul 2>nul
        if errorlevel 1 goto rebuild
    ) else if exist "%STUDIO_BUILD%\local-presets\%%n.json" (
        fc /b "%STUDIO_BUILD%\local-presets\%%n.json" "%release%\presets\%%n.json" >nul 2>nul
        if errorlevel 1 goto rebuild
    ) else if exist "%release%\presets\%%n.json" goto rebuild
)
powershell.exe -NoProfile -NonInteractive -Command "$exe=(Get-Item -LiteralPath '%STUDIO_BUILD%\Release\VoxelCharacterStudio.exe').LastWriteTimeUtc; if (Get-ChildItem src,include -Recurse -File | Where-Object LastWriteTimeUtc -gt $exe) {exit 1}"
if not errorlevel 1 goto launch
:rebuild
call "%~dp0build.cmd"
if errorlevel 1 exit /b 1
:launch
start "" "%release%\VoxelCharacterStudio.exe" %*
