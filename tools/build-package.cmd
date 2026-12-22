@echo off
setlocal
rem Build HugLink, run tests and create a portable package in dist.
rem Usage: tools\build-package.cmd [output-directory]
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

rem Package into dist (or the directory given as the first argument).
set "app=build\win-release\HugLink.exe"
set "out=%~1"
if not defined out set "out=dist"
for %%I in ("%out%") do set "out=%%~fI"
if not exist "%app%" (
  echo Application not found: "%app%"
  exit /b 1
)
if not exist "%QTDIR%\bin\windeployqt.exe" (
  echo Qt deployment tool not found: "%QTDIR%\bin\windeployqt.exe"
  echo Set QTDIR to your Qt 6 MSVC or MinGW x64 installation.
  exit /b 1
)
if not exist "%out%" mkdir "%out%"
if errorlevel 1 exit /b 1
"%QTDIR%\bin\windeployqt.exe" --release --compiler-runtime --no-translations --qmldir "%root%\apps\desktop" --dir "%out%" "%app%"
if errorlevel 1 exit /b 1
copy /y "%app%" "%out%\HugLink.exe" >nul
if errorlevel 1 exit /b 1
copy /y "%root%\third_party\opensky\LICENSE" "%out%\Opensky-LICENSE.txt" >nul
if errorlevel 1 exit /b 1
copy /y "%root%\third_party\log4qt\LICENSE" "%out%\Log4Qt-LICENSE.txt" >nul
if errorlevel 1 exit /b 1
(
  echo [Paths]
  echo Prefix=.
  echo Plugins=.
  echo QmlImports=qml
) > "%out%\qt.conf"
if errorlevel 1 exit /b 1
if not exist "%out%\platforms\qoffscreen.dll" if exist "%QTDIR%\plugins\platforms\qoffscreen.dll" (
  copy /y "%QTDIR%\plugins\platforms\qoffscreen.dll" "%out%\platforms\qoffscreen.dll" >nul
  if errorlevel 1 exit /b 1
)
rem Qt 6 looks for bundled fonts here; an empty folder avoids the startup font warning.
if not exist "%out%\lib\fonts" mkdir "%out%\lib\fonts"
if errorlevel 1 exit /b 1
set "PATH=%SystemRoot%\System32;%SystemRoot%"
set "QT_QPA_PLATFORM=offscreen"
set "QT_QUICK_CONTROLS_STYLE=Basic"
set "QT_QUICK_BACKEND=software"
set "QT_FORCE_STDERR_LOGGING=1"
"%out%\HugLink.exe" --smoke
if errorlevel 1 (
  echo Packaged app smoke check failed.
  exit /b 1
)
echo Portable package ready: "%out%"
exit /b 0
