@echo off
rem Run CTest from the VS 2022 Build Tools CMake install (not on PATH).
rem Usage: scripts\ctest-vs.cmd --preset release
rem        scripts\ctest-vs.cmd --preset debug -R mesh_dsp_tests
setlocal

set "CTEST="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
    for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
        if exist "%%i\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe" set "CTEST=%%i\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe"
    )
)
if not defined CTEST set "CTEST=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe"

if not exist "%CTEST%" (
    echo error: could not locate ctest.exe 1>&2
    exit /b 1
)

"%CTEST%" %*
exit /b %ERRORLEVEL%
