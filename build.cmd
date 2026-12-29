@echo off
setlocal
cd /d "%~dp0"
set "CMAKE=cmake.exe"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
    for /f "usebackq delims=" %%f in (`"%VSWHERE%" -latest -products * -find Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe`) do set "CMAKE=%%f"
)
"%CMAKE%" -S . -B build -A x64
if errorlevel 1 exit /b 1
"%CMAKE%" --build build --config Release --target StandaloneHost StudioCoreTests --parallel 6
if errorlevel 1 exit /b 1
build\Release\StudioCoreTests.exe
exit /b %errorlevel%
