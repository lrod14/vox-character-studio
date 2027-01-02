@echo off
setlocal
cd /d "%~dp0"
if exist "VoxelCharacterStudio.exe" (
    start "" "VoxelCharacterStudio.exe" --new-hero
    exit /b
)
call "%~dp0studio.cmd" --new-hero
