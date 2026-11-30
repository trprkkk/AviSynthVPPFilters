@echo off
rem Runs the AviSynth level validation suite (see test-avisynth.ps1).
rem   scripts\test-avisynth.bat
rem   scripts\test-avisynth.bat -OpenCL build\Release\AvsCLVpp.dll -CUDA build-direct\AvsNVVpp.dll
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0test-avisynth.ps1" %*
exit /b %ERRORLEVEL%
