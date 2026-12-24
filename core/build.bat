@echo off
setlocal
set VCVARS=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvarsall.bat
call "%VCVARS%" x64 >nul || exit /b 1
cd /d "%~dp0"
if not exist build mkdir build
cl /nologo /O2 /we4013 /W3 /MT /D_CRT_SECURE_NO_WARNINGS /Fobuild\ /Fe:build\mts250.exe main.c mach.c coral.c dev.c sh4.c || exit /b 1
echo build ok
