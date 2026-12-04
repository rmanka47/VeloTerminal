Target amd64-unicode
!include "MUI2.nsh"
!include "Sections.nsh"
!include "build-defines.nsh"

Name "Velo Terminal"
OutFile "${OUTPUT_FILE}"
InstallDir "$LOCALAPPDATA\Programs\Velo Terminal"
RequestExecutionLevel user
SetCompressor /SOLID lzma
SetCompressorDictSize 16
ManifestDPIAware true
ShowInstDetails show
ShowUninstDetails show
BrandingText "Velo Terminal"
VIProductVersion "${NUMERIC_VERSION}"
VIAddVersionKey /LANG=1033 "ProductName" "Velo Terminal"
VIAddVersionKey /LANG=1033 "ProductVersion" "${APP_VERSION}"
VIAddVersionKey /LANG=1033 "FileDescription" "Velo Terminal Setup"
VIAddVersionKey /LANG=1033 "FileVersion" "${APP_VERSION}"
VIAddVersionKey /LANG=1033 "LegalCopyright" "Based on Fincept Terminal, © 2025–2026 Fincept Corporation. AGPL-3.0-or-later."
!define MUI_ICON "${APP_ICON}"
!define MUI_UNICON "${APP_ICON}"
!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\VeloTerminal"
!define UNINSTALL_EXE "Uninstall-Velo-Terminal.exe"

!insertmacro MUI_PAGE_LICENSE "${LICENSE_FILE}"
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

!macro RequireAppClosed
  IfFileExists "$INSTDIR\VeloTerminal.exe" 0 app_closed
  ClearErrors
  FileOpen $0 "$INSTDIR\VeloTerminal.exe" a
  IfErrors app_in_use
  FileClose $0
  Goto app_closed
  app_in_use:
    MessageBox MB_ICONSTOP|MB_OK "Close Velo Terminal, then run this program again." /SD IDOK
    SetErrorLevel 1
    Abort
  app_closed:
!macroend

Section "Velo Terminal (required)" SEC_APP
  SectionIn RO
  !insertmacro RequireAppClosed

  ; Use the previous manifest to remove obsolete payload files during an upgrade.
  ReadRegStr $0 HKCU "${UNINSTALL_KEY}" "VeloInstaller"
  ReadRegStr $1 HKCU "${UNINSTALL_KEY}" "InstallLocation"
  StrCmp $0 "NSIS" 0 install_files
  StrCmp $1 "$INSTDIR" 0 install_files
  IfFileExists "$INSTDIR\${UNINSTALL_EXE}" 0 install_files
  ClearErrors
  ExecWait '"$INSTDIR\${UNINSTALL_EXE}" /S _?=$INSTDIR' $2
  IfErrors upgrade_failed
  StrCmp $2 0 install_files
  upgrade_failed:
    MessageBox MB_ICONSTOP|MB_OK "The previous Velo Terminal installation could not be removed. Close Velo Terminal and try again." /SD IDOK
    SetErrorLevel 1
    Abort

  install_files:
  SetOverwrite on
  !include "install-files.nsh"
  SetOutPath "$INSTDIR"
  WriteUninstaller "$INSTDIR\${UNINSTALL_EXE}"
  CreateShortcut "$SMPROGRAMS\Velo Terminal.lnk" "$INSTDIR\VeloTerminal.exe" "" "$INSTDIR\VeloTerminal.exe" 0
  WriteRegStr HKCU "${UNINSTALL_KEY}" "VeloInstaller" "NSIS"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayName" "Velo Terminal"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayVersion" "${APP_VERSION}"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\VeloTerminal.exe,0"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\${UNINSTALL_EXE}"'
  WriteRegStr HKCU "${UNINSTALL_KEY}" "QuietUninstallString" '"$INSTDIR\${UNINSTALL_EXE}" /S'
  WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoRepair" 1
  WriteRegDWORD HKCU "${UNINSTALL_KEY}" "EstimatedSize" ${SIZE_KIB}
SectionEnd

Section /o "Desktop shortcut" SEC_DESKTOP
  SetOutPath "$INSTDIR"
  CreateShortcut "$DESKTOP\Velo Terminal.lnk" "$INSTDIR\VeloTerminal.exe" "" "$INSTDIR\VeloTerminal.exe" 0
  WriteRegDWORD HKCU "${UNINSTALL_KEY}" "DesktopShortcut" 1
SectionEnd

Function .onInit
  SetShellVarContext current
  SetRegView 64
  ReadRegDWORD $0 HKCU "${UNINSTALL_KEY}" "DesktopShortcut"
  StrCmp $0 1 0 selection_done
  !insertmacro SelectSection ${SEC_DESKTOP}
  selection_done:
FunctionEnd

Function un.onInit
  SetShellVarContext current
  SetRegView 64
  ReadRegStr $0 HKCU "${UNINSTALL_KEY}" "InstallLocation"
  StrCmp $0 "$INSTDIR" registered
    MessageBox MB_ICONSTOP|MB_OK "Run the uninstaller from your registered Velo Terminal installation." /SD IDOK
    SetErrorLevel 1
    Abort
  registered:
FunctionEnd

Section "Uninstall"
  !insertmacro RequireAppClosed
  SetOutPath "$TEMP"
  !include "remove-files.nsh"
  ReadRegDWORD $0 HKCU "${UNINSTALL_KEY}" "DesktopShortcut"
  StrCmp $0 1 0 desktop_done
    Delete "$DESKTOP\Velo Terminal.lnk"
  desktop_done:
  Delete "$SMPROGRAMS\Velo Terminal.lnk"
  DeleteRegKey HKCU "${UNINSTALL_KEY}"
  Delete "$INSTDIR\${UNINSTALL_EXE}"
  RMDir "$INSTDIR"
SectionEnd

