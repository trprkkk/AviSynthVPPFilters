@echo off
rem AviSynthVPPFilters build helper (OpenCL plugin + self test, Visual Studio 2022 x64).
rem
rem   scripts\build.bat                  configure + build Release into build\
rem   scripts\build.bat -DENABLE_CUDA=ON  only if Visual Studio has the CUDA
rem                                       build customisation installed
rem   scripts\configure.bat              configure only
rem
rem Set CMAKE below to a full path if cmake is not on PATH.
setlocal

set "CMAKE=cmake"
where cmake >nul 2>&1 || (
    echo [error] cmake was not found on PATH. Install CMake or edit CMAKE in this file.
    exit /b 1
)

set "SRC=%~dp0.."
set "BUILD=%~dp0..\build"

"%CMAKE%" -S "%SRC%" -B "%BUILD%" -G "Visual Studio 17 2022" -A x64 -DENABLE_OPENCL=ON %*
if errorlevel 1 exit /b 1

if /i "%VPP_CONFIGURE_ONLY%"=="1" (
    echo Configured %BUILD%
    exit /b 0
)

"%CMAKE%" --build "%BUILD%" --config Release
if errorlevel 1 exit /b 1

echo.
echo Build finished. Output: %BUILD%\Release
exit /b 0
