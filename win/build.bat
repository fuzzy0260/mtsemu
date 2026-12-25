@echo off
rem Build win\build\mtsemu.exe. Needs Visual Studio (C++).
setlocal
set VCVARS=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvarsall.bat
call "%VCVARS%" x64 >nul || exit /b 1
cd /d "%~dp0"
if not exist build mkdir build
cd build
cl /nologo /c /O2 /we4013 /W3 /MT /D_CRT_SECURE_NO_WARNINGS ..\..\core\mach.c ..\..\core\coral.c ..\..\core\dev.c ..\..\core\sh4.c || exit /b 1
cl /nologo /c /O2 /W3 /MT /EHsc /std:c++17 /utf-8 /DUNICODE /D_CRT_SECURE_NO_WARNINGS /I..\..\core ..\main.cpp ..\player.cpp ..\..\core\session.cpp || exit /b 1
link /nologo /subsystem:windows /manifest:embed /manifestinput:..\app.manifest /out:mtsemu.exe main.obj player.obj session.obj mach.obj coral.obj dev.obj sh4.obj user32.lib gdi32.lib winmm.lib || exit /b 1
echo build ok
