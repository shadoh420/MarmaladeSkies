@echo off
rem Builds MarmaladeSkies.dll (32-bit, static CRT) with the newest installed Visual Studio C++ tools.
setlocal EnableDelayedExpansion
set "VS="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS (echo Visual Studio C++ tools not found. & exit /b 1)
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul || exit /b 1
cd /d "%~dp0"
cl /nologo /O2 /MT /W4 /EHsc /LD MarmaladeSkies.cpp audio.cpp /link /OUT:MarmaladeSkies.dll opengl32.lib ole32.lib || exit /b 1
del /q MarmaladeSkies.obj audio.obj MarmaladeSkies.exp MarmaladeSkies.lib 2>nul
echo Built %~dp0MarmaladeSkies.dll
