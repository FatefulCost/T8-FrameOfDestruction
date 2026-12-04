@echo off
setlocal
pushd "%~dp0.." || exit /b 1
set "OUT=%CD%\dll\x64\Release"
if not exist "%OUT%" mkdir "%OUT%" || exit /b 1
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS (echo MSVC x64 build tools not found. & exit /b 1)
call "%VS%\Common7\Tools\VsDevCmd.bat" -arch=x64 || exit /b 1
pushd dll
cl /nologo /std:c++20 /EHsc /O2 /MD /I. tools\frame_monitor.cpp TekkenBot\MoveInfoEnums.cpp /Fo"%OUT%\\" /Fe"%OUT%\frame_monitor.exe" /link /OPT:REF
if errorlevel 1 exit /b 1
popd
"%OUT%\frame_monitor.exe" %*
exit /b %errorlevel%
