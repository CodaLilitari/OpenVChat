@echo off
rem Builds the 32-bit vchathlp.dll drop-in and runs check.exe against it.
rem Needs Visual Studio (any recent edition) with the x86 C++ tools.
setlocal
cd /d %~dp0
where cl >nul 2>nul
if errorlevel 1 (
  for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -property installationPath`) do set VS=%%i
  if not defined VS (echo Visual Studio not found & exit /b 1)
  call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x86 || exit /b 1
)
if not exist build mkdir build
cl /nologo /W4 /WX /O2 /LD /DVCHATHLP_DLL vchathlp.c /Fo:build\ /Fe:build\vchathlp.dll /link /DEF:vchathlp.def || exit /b 1
dumpbin /nologo /exports build\vchathlp.dll
cl /nologo /W4 /WX /O2 vchathlp.c check.c /Fo:build\ /Fe:build\check.exe || exit /b 1
build\check.exe
