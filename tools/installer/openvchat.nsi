; OpenVChat 64-bit SDL3 Client — Per-User Windows Installer (NSIS, zero UAC required)
; Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).

; Installs the folder that tools/package_release.py writes with --stage.

!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"

!ifndef APP_VERSION
  !define APP_VERSION "0.4.0"
!endif
!ifndef STAGE
  !define STAGE "..\..\build\stage"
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
  File /r /x Demo "${STAGE}\*"
  ; Of earlier versions
  Delete "$INSTDIR\libssl-3-x64.dll"
  Delete "$INSTDIR\libcrypto-3-x64.dll"
  Delete "$INSTDIR\OpenVChat-Setup-Assets.cmd"

  ; The room is there to be changed, so an update leaves it alone.
  SetOverwrite off
  SetOutPath "$INSTDIR\Demo"
  File /r "${STAGE}\Demo\*"
  SetOverwrite on

  SetOutPath "$INSTDIR"
  CreateDirectory "$SMPROGRAMS\OpenVChat"
  CreateShortcut "$SMPROGRAMS\OpenVChat\OpenVChat.lnk" "$INSTDIR\openvchat-client.exe"
  CreateShortcut "$SMPROGRAMS\OpenVChat\OpenVChat Classic.lnk" "$INSTDIR\openvchat-client.exe" "--renderer classic"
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

; Takes a file away if it is still as it was installed: $0 is its path, $1 its MsiGetFileHash.
; Never by way of a link to another folder.
Function un.RemoveUnchanged
  StrCpy $2 $0
  ${Do}
    System::Call "kernel32::GetFileAttributesW(w r2) i.r3"
    IntOp $3 $3 & 0x400                         ; FILE_ATTRIBUTE_REPARSE_POINT; there too if nothing is there
    ${If} $3 <> 0
    ${OrIf} $2 == ""
      Return
    ${EndIf}
    ${If} $2 == $INSTDIR
      ${Break}
    ${EndIf}
    ${GetParent} "$2" $2
  ${Loop}
  System::Call "*(i 20, i, i, i, i) p.r2"
  System::Call "msi::MsiGetFileHashW(w r0, i 0, p r2) i.r3"
  ${If} $3 == 0
    System::Call "*$2(i, i.r3, i.r4, i.r5, i.r6)"
    IntFmt $3 "%08X" $3
    IntFmt $4 "%08X" $4
    IntFmt $5 "%08X" $5
    IntFmt $6 "%08X" $6
    ${If} "$3$4$5$6" == $1
      Delete "$0"
    ${EndIf}
  ${EndIf}
  System::Free $2
FunctionEnd

Section "Uninstall"
  Delete "$SMPROGRAMS\OpenVChat\OpenVChat.lnk"
  Delete "$SMPROGRAMS\OpenVChat\OpenVChat Classic.lnk"
  Delete "$SMPROGRAMS\OpenVChat\OpenVChat Studio.lnk"
  Delete "$SMPROGRAMS\OpenVChat\OpenVChat Asset Setup.lnk"
  Delete "$SMPROGRAMS\OpenVChat\Try Moon Hall.lnk"
  Delete "$SMPROGRAMS\OpenVChat\Uninstall OpenVChat.lnk"
  RMDir "$SMPROGRAMS\OpenVChat"

  ; Only what was installed and nobody has changed since: the folder may be one that holds other
  ; things too, and with the usual choice it holds the user's settings and V-Chat files.
  SetOutPath "$TEMP"
  RMDir /r "$INSTDIR\python\vchatfmt\__pycache__"              ; Python's, from running the scripts
  RMDir /r "$INSTDIR\python\openvchat_avatar_server\__pycache__"
  !include "${STAGE}-remove.nsh"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"

  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\OpenVChat"
  DeleteRegValue HKCU "Software\OpenVChat" "InstallDir"
  DeleteRegKey /ifempty HKCU "Software\OpenVChat"
SectionEnd
