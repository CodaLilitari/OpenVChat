; OpenVChat 64-bit SDL3 Client — Per-User Windows Installer (NSIS, zero UAC required)
; Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).

!include "MUI2.nsh"

!ifndef APP_VERSION
  !define APP_VERSION "0.2.0"
!endif
!ifndef CLIENT_EXE
  !define CLIENT_EXE "..\..\build\client\Release\openvchat-client.exe"
!endif
!ifndef OUT_FILE
  !define OUT_FILE "..\..\dist\OpenVChat-Setup-x64.exe"
!endif

Name "OpenVChat ${APP_VERSION}"
OutFile "${OUT_FILE}"
Unicode True
InstallDir "$LOCALAPPDATA\OpenVChat"
InstallDirRegKey HKCU "Software\OpenVChat" "InstallDir"
RequestExecutionLevel user
SetCompressor /SOLID lzma

!define MUI_ABORTWARNING
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "..\..\LICENSE"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Section "OpenVChat 64-bit Client" SecMain
  SetOutPath "$INSTDIR"
  File "${CLIENT_EXE}"
  File /nonfatal "..\..\build\client\Release\*.dll"
  File "..\..\LICENSE"
  File "..\..\LICENSE-ADDENDUM.md"
  File "..\..\NOTICE"
  File "..\..\README.md"
  File /oname=CLIENT-README.md "..\..\client\README.md"

  SetOutPath "$INSTDIR\tools"
  File "..\..\tools\vchat_setup_gui.py"
  File "..\..\tools\ws_irc_gateway.py"

  SetOutPath "$INSTDIR\python\vchatfmt"
  File "..\..\python\vchatfmt\*.py"

  SetOutPath "$INSTDIR\python\openvchat_avatar_server"
  File "..\..\python\openvchat_avatar_server\*.py"

  SetOutPath "$INSTDIR"
  FileOpen $0 "$INSTDIR\OpenVChat-Setup-Assets.cmd" w
  FileWrite $0 "@echo off$\r$\n"
  FileWrite $0 "setlocal$\r$\n"
  FileWrite $0 'where pythonw >nul 2>nul && (start "" pythonw "%~dp0tools\vchat_setup_gui.py" %* & exit /b 0)$\r$\n'
  FileWrite $0 'where python >nul 2>nul && (python "%~dp0tools\vchat_setup_gui.py" %* & exit /b %ERRORLEVEL%)$\r$\n'
  FileWrite $0 'where py >nul 2>nul && (py -3 "%~dp0tools\vchat_setup_gui.py" %* & exit /b %ERRORLEVEL%)$\r$\n'
  FileWrite $0 '"%~dp0openvchat-client.exe" %*$\r$\n'
  FileClose $0

  CreateDirectory "$SMPROGRAMS\OpenVChat"
  CreateShortcut "$SMPROGRAMS\OpenVChat\OpenVChat.lnk" "$INSTDIR\openvchat-client.exe"
  CreateShortcut "$SMPROGRAMS\OpenVChat\OpenVChat Asset Setup.lnk" "$INSTDIR\OpenVChat-Setup-Assets.cmd" "" "$INSTDIR\openvchat-client.exe" 0
  CreateShortcut "$SMPROGRAMS\OpenVChat\Uninstall OpenVChat.lnk" "$INSTDIR\Uninstall.exe"

  WriteRegStr HKCU "Software\OpenVChat" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\OpenVChat" "DisplayName" "OpenVChat ${APP_VERSION}"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\OpenVChat" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\OpenVChat" "Publisher" "OpenVChat Contributors"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\OpenVChat" "DisplayVersion" "${APP_VERSION}"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
SectionEnd

Section "Uninstall"
  Delete "$SMPROGRAMS\OpenVChat\OpenVChat.lnk"
  Delete "$SMPROGRAMS\OpenVChat\OpenVChat Asset Setup.lnk"
  Delete "$SMPROGRAMS\OpenVChat\Uninstall OpenVChat.lnk"
  RMDir "$SMPROGRAMS\OpenVChat"

  Delete "$INSTDIR\openvchat-client.exe"
  Delete "$INSTDIR\*.dll"
  Delete "$INSTDIR\OpenVChat-Setup-Assets.cmd"
  Delete "$INSTDIR\LICENSE"
  Delete "$INSTDIR\LICENSE-ADDENDUM.md"
  Delete "$INSTDIR\NOTICE"
  Delete "$INSTDIR\README.md"
  Delete "$INSTDIR\CLIENT-README.md"
  RMDir /r "$INSTDIR\tools"
  RMDir /r "$INSTDIR\python"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"

  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\OpenVChat"
  DeleteRegKey HKCU "Software\OpenVChat"
SectionEnd
