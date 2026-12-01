@echo off
setlocal
set ROOT=%~dp0..
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist "%ROOT%\addon\out" mkdir "%ROOT%\addon\out"
cl /nologo /std:c++17 /EHsc /O2 /MT /W3 /utf-8 /LD /DUNICODE /D_UNICODE ^
  /I "%ROOT%\ext\reshade\include" /I "C:\Program Files\MPC-HC\madVR\developers\interfaces" ^
  /Fo"%ROOT%\addon\out\\" /Fe"%ROOT%\addon\out\cinebridge_spike.addon64" ^
  "%ROOT%\addon\cinebridge_spike.cpp" ^
  /link strmiids.lib ole32.lib uuid.lib psapi.lib user32.lib
exit /b %ERRORLEVEL%
