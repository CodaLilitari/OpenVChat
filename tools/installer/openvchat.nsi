; OpenVChat 64-bit SDL3 Client — Per-User Windows Installer (NSIS, zero UAC required)
; Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).

!include "MUI2.nsh"
!include "FileFunc.nsh"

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

; Build from the repository layout after staging Demo and Try Moon Hall.cmd
; from the portable ZIP in build\studio. Requires Python 3 for Windows.
!tempfile ASSET_LAUNCHER
!appendfile "${ASSET_LAUNCHER}" '@echo off$\r$\nstart "" "%~dp0OpenVChat-Assets.exe" %*$\r$\n'
!tempfile REMOVE_LIST
!system 'python -B build_uninstall.py "${REMOVE_LIST}" "${CLIENT_EXE}" "${ASSET_LAUNCHER}"' = 0

Section "OpenVChat 64-bit Client" SecMain
  SetOutPath "$INSTDIR"
  File /oname=openvchat-client.exe "${CLIENT_EXE}"
  File /nonfatal "..\..\build\client\Release\*.dll"
  File /nonfatal "..\..\build\client\Release\OpenSSL-LICENSE.txt"
  File "..\..\LICENSE"
  File "..\..\LICENSE-ADDENDUM.md"
  File "..\..\NOTICE"
  File "..\..\README.md"
  File /oname=CLIENT-README.md "..\..\client\README.md"
  File "..\..\build\studio\OpenVChat-Studio.exe"
  File "..\..\build\studio\OpenVChat-Assets.exe"
  File "..\..\build\studio\Try Moon Hall.cmd"
  File /oname=OpenVChat-Setup-Assets.cmd "${ASSET_LAUNCHER}"
  File /oname=STUDIO.md "..\..\docs\studio.md"
  SetOutPath "$INSTDIR\docs"
  File "..\..\docs\classic-controls.md"
  SetOutPath "$INSTDIR"

  ; Keep local edits to this example on upgrade.
  SetOutPath "$INSTDIR\Demo"
  SetOverwrite off
  File /r "..\..\build\studio\Demo\*.*"
  SetOverwrite on

  SetOutPath "$INSTDIR\tools"
  File "..\..\tools\vchat_setup_gui.py"
  File "..\..\tools\vchat_studio.pyw"
  File "..\..\tools\ws_irc_gateway.py"

  SetOutPath "$INSTDIR\python\vchatfmt"
  File "..\..\python\vchatfmt\*.py"

  SetOutPath "$INSTDIR\python\openvchat_avatar_server"
  File "..\..\python\openvchat_avatar_server\*.py"

  SetOutPath "$INSTDIR"
  CreateDirectory "$SMPROGRAMS\OpenVChat"
  CreateShortcut "$SMPROGRAMS\OpenVChat\OpenVChat.lnk" "$INSTDIR\openvchat-client.exe"
  CreateShortcut "$SMPROGRAMS\OpenVChat\OpenVChat Classic.lnk" "$INSTDIR\openvchat-client.exe" "--renderer classic --width 884 --height 681"
  CreateShortcut "$SMPROGRAMS\OpenVChat\OpenVChat Studio.lnk" "$INSTDIR\OpenVChat-Studio.exe"
  CreateShortcut "$SMPROGRAMS\OpenVChat\OpenVChat Asset Setup.lnk" "$INSTDIR\OpenVChat-Assets.exe"
  CreateShortcut "$SMPROGRAMS\OpenVChat\Try Moon Hall.lnk" "$INSTDIR\Try Moon Hall.cmd" "" "$INSTDIR\openvchat-client.exe" 0
  CreateShortcut "$SMPROGRAMS\OpenVChat\Uninstall OpenVChat.lnk" "$INSTDIR\Uninstall.exe"

  WriteRegStr HKCU "Software\OpenVChat" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\OpenVChat" "DisplayName" "OpenVChat ${APP_VERSION}"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\OpenVChat" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\OpenVChat" "Publisher" "OpenVChat Contributors"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\OpenVChat" "DisplayVersion" "${APP_VERSION}"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
SectionEnd

; The build embeds each relative path and its original MSI file hash. Never
; trust a file list from the installed tree or follow a directory junction.
Function un.RemoveUnchanged
  StrCpy $2 $0
  check_path:
    System::Call "kernel32::GetFileAttributesW(w r2) i.r3"
    IntOp $3 $3 & 0x400
    StrCmp $3 0 0 keep
    StrCmp $2 "$INSTDIR" hash_file
    ${GetParent} "$2" $2
    StrCmp $2 "" keep check_path
  hash_file:
    System::Call "*(i 20, i, i, i, i) p.r2"
    StrCmp $2 0 keep
    System::Call "msi::MsiGetFileHashW(w r0, i 0, p r2) i.r3"
    ${If} $3 == 0
      System::Call "*$2(i, i.r3, i.r4, i.r5, i.r6)"
      IntFmt $3 "%08X" $3
      IntFmt $4 "%08X" $4
      IntFmt $5 "%08X" $5
      IntFmt $6 "%08X" $6
      StrCmp "$3$4$5$6" "$1" 0 +2
        Delete "$0"
    ${EndIf}
    System::Free $2
  keep:
FunctionEnd

Section "Uninstall"
  Delete "$SMPROGRAMS\OpenVChat\OpenVChat.lnk"
  Delete "$SMPROGRAMS\OpenVChat\OpenVChat Classic.lnk"
  Delete "$SMPROGRAMS\OpenVChat\OpenVChat Studio.lnk"
  Delete "$SMPROGRAMS\OpenVChat\OpenVChat Asset Setup.lnk"
  Delete "$SMPROGRAMS\OpenVChat\Try Moon Hall.lnk"
  Delete "$SMPROGRAMS\OpenVChat\Uninstall OpenVChat.lnk"
  RMDir "$SMPROGRAMS\OpenVChat"

  SetOutPath "$TEMP"
  !include /CHARSET=UTF8 "${REMOVE_LIST}"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"

  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\OpenVChat"
  DeleteRegValue HKCU "Software\OpenVChat" "InstallDir"
  DeleteRegKey /ifempty HKCU "Software\OpenVChat"
SectionEnd

!delfile "${ASSET_LAUNCHER}"
!delfile "${REMOVE_LIST}"
