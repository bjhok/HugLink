@echo off
setlocal
rem Build HugLink and create a portable package.
set "root=%~dp0.."
cd /d "%root%"
set "vswhere=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%vswhere%" for /f "usebackq tokens=*" %%I in (`"%vswhere%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "vsroot=%%I"
if defined vsroot (
  call "%vsroot%\VC\Auxiliary\Build\vcvars64.bat"
) else (
  call "D:\BuildTools2022\VC\Auxiliary\Build\vcvars64.bat"
)
if errorlevel 1 exit /b 1
if not defined QTDIR set "QTDIR=C:\Qt\6.5.3\msvc2019_64"
set "PATH=%QTDIR%\bin;C:\Qt\Tools\Ninja;%PATH%"
rem Some localized MSVC/Ninja combinations miss header dependencies. Do not
rem publish a mixture of old and new object layouts. Keep one build directory.
cmake --preset win-release -DBUILD_TESTING=ON
if errorlevel 1 exit /b 1
cmake --build --preset win-release --clean-first --parallel 5 --target HugLink agent_tests office_flow window_flow
if errorlevel 1 exit /b 1
ctest --preset win-release
if errorlevel 1 exit /b 1
call tools\package.cmd "build\win-release\HugLink.exe" "%~1"
exit /b %ERRORLEVEL%
