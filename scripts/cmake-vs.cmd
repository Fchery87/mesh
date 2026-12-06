@echo off
rem Run CMake inside a Visual Studio 2022 x64 developer environment.
rem Usage: scripts\cmake-vs.cmd --workflow --preset release
rem Override the compiler environment with MESH_VCVARS=<full path to vcvars64.bat>.
setlocal

if defined MESH_VCVARS (
    set "VCVARS=%MESH_VCVARS%"
) else (
    set "VCVARS="
    set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
    if exist "%VSWHERE%" (
        for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
            if exist "%%i\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%%i\VC\Auxiliary\Build\vcvars64.bat"
        )
    )
    if not defined VCVARS set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
)

if not exist "%VCVARS%" (
    echo error: could not locate vcvars64.bat; set MESH_VCVARS to its full path. 1>&2
    exit /b 1
)

call "%VCVARS%" >nul
if errorlevel 1 exit /b 1

cmake %*
exit /b %ERRORLEVEL%
