@echo off
setlocal
set ROOT=%~dp0..
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1 || exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /MT /W3 /utf-8 /DUNICODE /D_UNICODE /I "C:\Program Files\MPC-HC\madVR\developers\interfaces" /Fo"%ROOT%\probe\out\\" /Fe"%ROOT%\probe\out\madvr_probe.exe" "%ROOT%\probe\madvr_probe.cpp" /link strmiids.lib ole32.lib uuid.lib user32.lib
exit /b %ERRORLEVEL%
