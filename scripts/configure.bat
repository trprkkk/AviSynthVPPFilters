@echo off
rem Configure only (no build). Arguments are forwarded to the CMake configure step.
setlocal
set "VPP_CONFIGURE_ONLY=1"
call "%~dp0build.bat" %*
exit /b %errorlevel%
