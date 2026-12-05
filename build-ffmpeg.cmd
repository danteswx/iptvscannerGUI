@echo off
setlocal
pushd "%~dp0"
if not exist Temp\tool-tmp mkdir Temp\tool-tmp
set "TEMP=%CD%\Temp\tool-tmp"
set "TMP=%TEMP%"
if not defined GIT_BASH (
  for /f "delims=" %%G in ('where git.exe 2^>nul') do if not defined GIT_BASH if exist "%%~dpG..\bin\bash.exe" set "GIT_BASH=%%~dpG..\bin\bash.exe"
)
if not defined GIT_BASH (
  echo Git for Windows not found. Set GIT_BASH to its bin\bash.exe path.
  goto :failed
)
if not exist "%GIT_BASH%" (
  echo Set GIT_BASH to your Git for Windows bin\bash.exe path.
  goto :failed
)
for %%I in ("%GIT_BASH%\..\..\usr\bin") do set "PATH=%%~fI;%PATH%"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :failed
"%VSWHERE%" -latest -version "[16.0,18.0)" -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath > Temp\vsroot.txt
set "VSROOT="
set /p VSROOT=<Temp\vsroot.txt
if not defined VSROOT goto :failed
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 goto :failed
"%GIT_BASH%" native/build-ffmpeg.sh
if errorlevel 1 goto :failed
popd
exit /b 0
:failed
popd
exit /b 1
