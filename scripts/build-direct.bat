@echo off
rem Direct nvcc build of the CUDA plugin + CUDA self test.
rem This bypasses CMake entirely and is useful on machines without the
rem Visual Studio CUDA build customisation (which the VS generator needs).
setlocal

rem Override any of these from the environment if your install differs.
if not defined VCVARS set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
if not defined VSINSTALLER set "VSINSTALLER=C:\Program Files (x86)\Microsoft Visual Studio\Installer"
if not defined CUDA set "CUDA=C:\Program Files\NVIDIA GPU Computing Toolkit\CUDA\v13.3"
if not defined VPP_CUDA_ARCH set "VPP_CUDA_ARCH=sm_75"
set "NVCC=%CUDA%\bin\nvcc.exe"

if not exist "%NVCC%" (echo [error] nvcc not found: %NVCC% & exit /b 1)
set "PATH=%VSINSTALLER%;%PATH%"
call "%VCVARS%" >nul
if errorlevel 1 (echo [error] vcvars64.bat failed & exit /b 1)

set "ROOT=%~dp0.."
set "OUT=%ROOT%\build-direct"
if not exist "%OUT%" mkdir "%OUT%"

set "INC=-I%ROOT%\common -I%ROOT%\cuda -I%ROOT%\include -I%ROOT%\include\avisynth"
set "BASE=%ROOT%\common\vpp_types.cpp %ROOT%\common\vpp_params.cpp %ROOT%\common\vpp_chain.cpp %ROOT%\common\vpp_cpu_ref.cpp"
set "CU=%ROOT%\cuda\cu_kernels.cu %ROOT%\cuda\cu_backend.cu"
set "FLAGS=-O3 -std=c++17 -arch=%VPP_CUDA_ARCH% -allow-unsupported-compiler -Xcompiler /EHsc,/MD,/wd4819 -DNDEBUG"

echo [1/2] AvsNVVpp.dll
"%NVCC%" %FLAGS% -DVPP_BACKEND_CU -DVPP_FUNC_PREFIX=NVVpp %INC% -shared -o "%OUT%\AvsNVVpp.dll" %BASE% %CU% "%ROOT%\avs\avs_bridge.cpp" "%ROOT%\avs\avs_plugin.cpp" -lcudart
if errorlevel 1 exit /b 1

echo [2/2] vpp_selftest_cuda.exe
"%NVCC%" %FLAGS% -DVPP_HAVE_CUDA=1 %INC% -o "%OUT%\vpp_selftest_cuda.exe" %BASE% %CU% "%ROOT%\tools\selftest\main.cpp" -lcudart
if errorlevel 1 exit /b 1

echo.
echo Built into %OUT%
exit /b 0
