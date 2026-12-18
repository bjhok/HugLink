@echo off
setlocal
rem Build HugLink and create a portable package.
set "root=%~dp0.."
cd /d "%root%"
set "vswhere=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%vswhere%" for /f "usebackq tokens=*" %%I in (`"%vswhere%" -latest -version [17^,18^) -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "vsroot=%%I"
if defined vsroot (
  call "%vsroot%\VC\Auxiliary\Build\vcvars64.bat"
) else (
  call "D:\BuildTools2022\VC\Auxiliary\Build\vcvars64.bat"
)
if errorlevel 1 exit /b 1
if not defined QTDIR set "QTDIR=C:\Qt\6.5.3\msvc2019_64"
set "PATH=%QTDIR%\bin;C:\Qt\Tools\Ninja;%PATH%"
set "build=build\native"
if not exist "%build%\CMakeCache.txt" (
  cmake --preset win-release
  if errorlevel 1 exit /b 1
  set "build=build\win-release"
)
cmake --build "%build%" --parallel 6
if errorlevel 1 exit /b 1
call tools\package.cmd "%build%\HugLink.exe" "%~1"
exit /b %ERRORLEVEL%
