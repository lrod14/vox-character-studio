@echo off
setlocal
cd /d "%~dp0"
if not exist "build\Release\VoxelCharacterStudio.exe" call build.cmd
if not exist "build\Release\VoxelCharacterStudio.exe" exit /b 1
start "" "build\Release\VoxelCharacterStudio.exe" %*
