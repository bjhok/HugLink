@echo off
setlocal
rem Usage: tools\package.cmd [HugLink.exe] [output-directory]
set "root=%~dp0.."
cd /d "%root%"
set "app=%~1"
if not defined app set "app=build\win-release\HugLink.exe"
set "out=%~2"
if not defined out set "out=dist"
for %%I in ("%out%") do set "out=%%~fI"
if not exist "%app%" (
  echo Application not found: "%app%"
  echo Build it first with tools\build-package.cmd
  exit /b 1
)
if not defined QTDIR set "QTDIR=C:\Qt\6.5.3\msvc2019_64"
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
