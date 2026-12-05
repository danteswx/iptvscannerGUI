@echo off
setlocal
pushd "%~dp0"
rem For the redistributable package: objects and matching LGPL libraries are supplied.
rem Override FFMPEG_LIB_DIR to link modified ABI-compatible FFmpeg 7.1 libraries.
if not defined FFMPEG_LIB_DIR set "FFMPEG_LIB_DIR=%CD%\relink\lib"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :failed
if not exist relink\obj\main.obj goto :failed
if not exist relink\obj\app.res goto :failed
if not exist relink\Temp mkdir relink\Temp
set "TEMP=%CD%\relink\Temp"
set "TMP=%TEMP%"
"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath > relink\Temp\vsroot.txt
set "VSROOT="
set /p VSROOT=<relink\Temp\vsroot.txt
if not defined VSROOT goto :failed
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 goto :failed
link /nologo /OUT:iptvscannerGUI-relinked.exe /SUBSYSTEM:WINDOWS /MACHINE:X64 /OPT:REF /OPT:ICF /DYNAMICBASE /NXCOMPAT /MANIFEST:EMBED /MANIFESTINPUT:relink\app.manifest relink\obj\core.obj relink\obj\media_probe.obj relink\obj\media_capture.obj relink\obj\engine.obj relink\obj\main.obj relink\obj\app.res "%FFMPEG_LIB_DIR%\libavformat.a" "%FFMPEG_LIB_DIR%\libavcodec.a" "%FFMPEG_LIB_DIR%\libswscale.a" "%FFMPEG_LIB_DIR%\libavutil.a" winhttp.lib user32.lib gdi32.lib comctl32.lib shell32.lib ole32.lib uuid.lib comdlg32.lib ws2_32.lib iphlpapi.lib bcrypt.lib advapi32.lib
if errorlevel 1 goto :failed
echo Relinked: %CD%\iptvscannerGUI-relinked.exe
popd
exit /b 0
:failed
echo Relink failed. Install VS C++ x64 Build Tools and verify relink material paths.
popd
exit /b 1
