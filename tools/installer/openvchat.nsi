; OpenVChat 64-bit SDL3 Client — Per-User Windows Installer (NSIS, zero UAC required)
; Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).

!include "MUI2.nsh"

!ifndef APP_VERSION
  !define APP_VERSION "0.1.0"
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

  CreateDirectory "$SMPROGRAMS\OpenVChat"
  CreateShortcut "$SMPROGRAMS\OpenVChat\OpenVChat.lnk" "$INSTDIR\openvchat-client.exe"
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
  Delete "$SMPROGRAMS\OpenVChat\Uninstall OpenVChat.lnk"
  RMDir "$SMPROGRAMS\OpenVChat"

  Delete "$INSTDIR\openvchat-client.exe"
  Delete "$INSTDIR\*.dll"
  Delete "$INSTDIR\LICENSE"
  Delete "$INSTDIR\LICENSE-ADDENDUM.md"
  Delete "$INSTDIR\NOTICE"
  Delete "$INSTDIR\README.md"
  Delete "$INSTDIR\CLIENT-README.md"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"

  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\OpenVChat"
  DeleteRegKey HKCU "Software\OpenVChat"
SectionEnd
