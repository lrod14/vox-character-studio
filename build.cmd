@echo off
setlocal
cd /d "%~dp0"
set "CMAKE=cmake.exe"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
    for /f "usebackq delims=" %%f in (`"%VSWHERE%" -latest -products * -find Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe`) do set "CMAKE=%%f"
)
if not defined STUDIO_BUILD set "STUDIO_BUILD=build"
"%CMAKE%" -S . -B "%STUDIO_BUILD%" -A x64
if errorlevel 1 exit /b 1
"%CMAKE%" --build "%STUDIO_BUILD%" --config Release --target StandaloneHost StudioCoreTests --parallel 6
if errorlevel 1 exit /b 1
"%STUDIO_BUILD%\Release\StudioCoreTests.exe"
exit /b %errorlevel%
