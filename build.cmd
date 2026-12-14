@echo off
rem build.cmd            wattbar.exe, the program itself
rem build.cmd trace      wattbar-trace.exe, the same program with counters (for benchmark\)
rem build.cmd bench      benchmark\probe.exe and benchmark\ebench.exe
rem
rem Needs Visual Studio (any edition, or the free Build Tools) with
rem "Desktop development with C++". No other dependency.
setlocal
cd /d "%~dp0"

rem Find the compiler. Skipped inside a "x64 Native Tools" prompt.
if defined VSCMD_VER goto :have_compiler
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :no_compiler
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR goto :no_compiler
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1 || goto :no_compiler
:have_compiler

if /i "%~1"=="bench" goto :bench

set "OUT=wattbar.exe"
set "DEFS="
if /i "%~1"=="trace" (
  set "OUT=wattbar-trace.exe"
  set "DEFS=/DTRACE"
)

rem /O1           optimise for size
rem /GS- /Gs...   no stack cookies or stack probes: both need the C runtime
rem /Zl           do not ask the linker for the C runtime
cl /nologo /c /O1 /Oi /GS- /Gs1000000 /Zl /W4 /WX /utf-8 %DEFS% src\wattbar.c || exit /b 1

rem /NODEFAULTLIB + /ENTRY:start   no C runtime, our own entry point
rem /MANIFEST:EMBED                DPI awareness and "this app knows Windows 10/11"
rem /EMITPOGOPHASEINFO             leave out 320 bytes of linker statistics
link /nologo wattbar.obj /OUT:%OUT% /SUBSYSTEM:WINDOWS /ENTRY:start /NODEFAULTLIB ^
  kernel32.lib user32.lib gdi32.lib advapi32.lib cfgmgr32.lib ^
  /MANIFEST:EMBED /MANIFESTINPUT:src\wattbar.manifest /MANIFESTUAC:NO ^
  /OPT:REF /OPT:ICF /DEBUG:NONE /EMITPOGOPHASEINFO
if errorlevel 1 (
  del wattbar.obj
  echo.
  echo If the message says "cannot open file", wattbar is still running: wattbar.exe quit
  exit /b 1
)
del wattbar.obj
for %%f in (%OUT%) do echo built %%f (%%~zf bytes)
exit /b 0

:bench
cd benchmark
for %%t in (probe ebench) do (
  cl /nologo /O2 /W4 /utf-8 %%t.c /Fe:%%t.exe || exit /b 1
  del %%t.obj
  echo built benchmark\%%t.exe
)
exit /b 0

:no_compiler
echo Visual Studio with "Desktop development with C++" was not found.
echo Free download: https://visualstudio.microsoft.com/downloads/ ^(Build Tools are enough^)
exit /b 1
