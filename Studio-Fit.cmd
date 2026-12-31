@echo off
setlocal
set "STUDIO_BUILD=build-craft"
call "%~dp0studio.cmd" --craft-all2-edit %*
