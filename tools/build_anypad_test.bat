@echo off
rem Builds tools\anypad_test.cpp + src\pads.cpp, pads_win.cpp into build\anypad_test.exe (run by tools\anypad_test.sh)
setlocal
set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" echo vcvars64.bat not found& exit /b 1
call "%VCVARS%" >nul
if errorlevel 1 exit /b 1
cd /d "%~dp0.."
if not exist build\anypadtest mkdir build\anypadtest
cl /nologo /std:c++17 /O2 /EHsc /W4 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /Fobuild\anypadtest\ /Febuild\anypad_test.exe tools\anypad_test.cpp src\pads.cpp src\pads_win.cpp /link user32.lib hid.lib
exit /b %errorlevel%
