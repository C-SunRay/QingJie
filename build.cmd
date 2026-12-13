@echo off
setlocal
cd /d "%~dp0"
if not defined VSCMD_VER (
  for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%i"
)
if not defined VSCMD_VER call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
if not exist build mkdir build
rc /nologo /fo build\app.res app.rc || exit /b 1
cl /nologo /std:c++17 /utf-8 /EHsc /O2 /MT /W4 /DUNICODE /D_UNICODE /DNOMINMAX /Fo:build\ /Fe:QingJie.exe main.cpp video.cpp build\app.res /link /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF /DELAYLOAD:mfplat.dll /DELAYLOAD:mfreadwrite.dll delayimp.lib advapi32.lib user32.lib gdi32.lib gdiplus.lib shell32.lib comdlg32.lib ole32.lib shlwapi.lib mfplat.lib mfreadwrite.lib mfuuid.lib dwmapi.lib
