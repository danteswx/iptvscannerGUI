@echo off
setlocal
pushd "%~dp0"
if not exist build\native\obj mkdir build\native\obj
if not exist Temp\native-tests mkdir Temp\native-tests
set "TEMP=%CD%\Temp\native-tests"
set "TMP=%TEMP%"
if not defined FFMPEG_PREFIX set "FFMPEG_PREFIX=%CD%\Temp\ffmpeg-min"
if not exist "%FFMPEG_PREFIX%\lib\libavformat.a" (
  echo Missing FFmpeg static libraries. Run build-ffmpeg.cmd first.
  goto :failed
)
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :failed
"%VSWHERE%" -latest -version "[16.0,18.0)" -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath > build\native\vsroot.txt
set "VSROOT="
set /p VSROOT=<build\native\vsroot.txt
if not defined VSROOT goto :failed
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 goto :failed
set "CXX=/nologo /EHsc /std:c++17 /utf-8 /W4 /O1 /MT /Gy /Gw /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0602"
set "LIBS=winhttp.lib user32.lib gdi32.lib comctl32.lib shell32.lib ole32.lib uuid.lib comdlg32.lib ws2_32.lib iphlpapi.lib bcrypt.lib advapi32.lib"
set MEDIA="%FFMPEG_PREFIX%\lib\libavformat.a" "%FFMPEG_PREFIX%\lib\libavcodec.a" "%FFMPEG_PREFIX%\lib\libswscale.a" "%FFMPEG_PREFIX%\lib\libavutil.a"
cl %CXX% /c /I"%FFMPEG_PREFIX%\include" /Iiptvscanner\Include native\core.cpp native\media_probe.cpp native\media_capture.cpp native\engine.cpp native\main.cpp /Fobuild\native\obj\
if errorlevel 1 goto :failed
rc /nologo /I native /fo build\native\obj\app.res native\app.rc
if errorlevel 1 goto :failed
link /nologo /OUT:build\native\iptvscannerGUI.exe /SUBSYSTEM:WINDOWS /MACHINE:X64 /OPT:REF /OPT:ICF /DYNAMICBASE /NXCOMPAT /MANIFEST:EMBED /MANIFESTINPUT:native\app.manifest build\native\obj\core.obj build\native\obj\media_probe.obj build\native\obj\media_capture.obj build\native\obj\engine.obj build\native\obj\main.obj build\native\obj\app.res %MEDIA% %LIBS%
if errorlevel 1 goto :failed
for %%T in (media_packet native_packet) do (
  cl %CXX% /WX tests\%%T_tests.cpp /Fobuild\native\obj\%%T_tests.obj /Febuild\native\%%T_tests.exe
  if errorlevel 1 goto :failed
  build\native\%%T_tests.exe
  if errorlevel 1 goto :failed
)
cl %CXX% /WX tests\native_core_tests.cpp build\native\obj\core.obj /Fobuild\native\obj\native_core_tests.obj /Febuild\native\native_core_tests.exe /link winhttp.lib
if errorlevel 1 goto :failed
build\native\native_core_tests.exe "%CD%\Temp\native-tests"
if errorlevel 1 goto :failed
cl %CXX% /I"%FFMPEG_PREFIX%\include" tests\native_media_tests.cpp build\native\obj\core.obj build\native\obj\media_probe.obj /Fobuild\native\obj\native_media_tests.obj /Febuild\native\native_media_tests.exe /link %MEDIA% %LIBS% /OPT:REF /OPT:ICF
if errorlevel 1 goto :failed
build\native\native_media_tests.exe
if errorlevel 1 goto :failed
cl %CXX% /WX /I"%FFMPEG_PREFIX%\include" tests\native_capture_tests.cpp build\native\obj\core.obj build\native\obj\media_capture.obj /Fobuild\native\obj\native_capture_tests.obj /Febuild\native\native_capture_tests.exe /link %MEDIA% %LIBS% /OPT:REF /OPT:ICF
if errorlevel 1 goto :failed
build\native\native_capture_tests.exe
if errorlevel 1 goto :failed
cl %CXX% /Iiptvscanner\Include tests\native_engine_tests.cpp build\native\obj\core.obj /Fobuild\native\obj\native_engine_tests.obj /Febuild\native\native_engine_tests.exe /link %LIBS%
if errorlevel 1 goto :failed
build\native\native_engine_tests.exe
if errorlevel 1 goto :failed
cl %CXX% /Iiptvscanner\Include tests\native_gui_tests.cpp build\native\obj\core.obj build\native\obj\engine.obj build\native\obj\media_probe.obj build\native\obj\media_capture.obj build\native\obj\app.res /Fobuild\native\obj\native_gui_tests.obj /Febuild\native\native_gui_tests.exe /link %MEDIA% %LIBS% /OPT:REF /OPT:ICF
if errorlevel 1 goto :failed
build\native\native_gui_tests.exe "%CD%\Temp"
if errorlevel 1 goto :failed
start "" /wait build\native\iptvscannerGUI.exe --ui-smoke
if errorlevel 1 goto :failed
powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File tests\mcp_stdio_tests.ps1 -Exe "%CD%\build\native\iptvscannerGUI.exe"
if errorlevel 1 goto :failed
echo Built and tested: %CD%\build\native\iptvscannerGUI.exe
popd
exit /b 0
:failed
popd
exit /b 1
