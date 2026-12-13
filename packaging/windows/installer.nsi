; PolyBrick Windows installer (NSIS 3). Built by packaging/package.sh:
;   makensis -DVERSION=0.1.0 -DSTAGE=<folder holding PolyBrick\> -DOUTFILE=<setup.exe> installer.nsi
; Installs for the current user only (no administrator prompt) into %LOCALAPPDATA%\Programs\PolyBrick, so the
; in-game updater can replace the game's files. Player files (settings, Documents\PolyBrick) are never removed.

Target amd64-unicode   ; the game is 64-bit only
SetCompressor /SOLID lzma
RequestExecutionLevel user

!include "MUI2.nsh"
!include "FileFunc.nsh"

!define APP "PolyBrick"
!define COMPANY "OAB Foundry"
!define UNINST_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\PolyBrick"

Name "${APP}"
OutFile "${OUTFILE}"
InstallDir "$LOCALAPPDATA\Programs\${APP}"
InstallDirRegKey HKCU "Software\${COMPANY}\${APP}" "InstallDir"
BrandingText "${APP} ${VERSION}"

VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${APP}"
VIAddVersionKey "CompanyName" "${COMPANY}"
VIAddVersionKey "FileDescription" "${APP} installer"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "(c) OAB Foundry"

!define MUI_ICON "${STAGE}/polybrick.ico"
!define MUI_UNICON "${STAGE}/polybrick.ico"
!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TITLE "Install ${APP} ${VERSION}"
!define MUI_WELCOMEPAGE_TEXT "${APP}: Build. Explore. Engineer.$\r$\n$\r$\nThis is an early test build of the building editor.$\r$\n$\r$\nIt needs a graphics card with Vulkan 1.3 and up-to-date drivers."
!define MUI_FINISHPAGE_RUN "$INSTDIR\polybrick.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Start ${APP}"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Section "!${APP}" SecGame
  SectionIn RO
  ; Close a running copy first, so its files can be replaced.
  nsExec::Exec 'taskkill /IM polybrick.exe /F'
  SetOutPath "$INSTDIR"
  ; Game data is replaced whole: a part file an older version had must not linger.
  RMDir /r "$INSTDIR\data"
  RMDir /r "$INSTDIR\art"
  File /r "${STAGE}/PolyBrick/*.*"
  File "/oname=polybrick.ico" "${STAGE}/polybrick.ico"
  WriteUninstaller "$INSTDIR\uninstall.exe"

  CreateDirectory "$SMPROGRAMS\${APP}"
  CreateShortcut "$SMPROGRAMS\${APP}\${APP}.lnk" "$INSTDIR\polybrick.exe" "" "$INSTDIR\polybrick.ico"
  CreateShortcut "$SMPROGRAMS\${APP}\Uninstall ${APP}.lnk" "$INSTDIR\uninstall.exe"

  WriteRegStr HKCU "Software\${COMPANY}\${APP}" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayName" "${APP}"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNINST_KEY}" "Publisher" "${COMPANY}"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\polybrick.ico"
  WriteRegStr HKCU "${UNINST_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINST_KEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKCU "${UNINST_KEY}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegDWORD HKCU "${UNINST_KEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINST_KEY}" "NoRepair" 1
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  WriteRegDWORD HKCU "${UNINST_KEY}" "EstimatedSize" "$0"
SectionEnd

Section "Desktop shortcut" SecDesktop
  CreateShortcut "$DESKTOP\${APP}.lnk" "$INSTDIR\polybrick.exe" "" "$INSTDIR\polybrick.ico"
SectionEnd

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SecGame} "The game."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecDesktop} "A ${APP} icon on the desktop."
!insertmacro MUI_FUNCTION_DESCRIPTION_END

Section "Uninstall"
  nsExec::Exec 'taskkill /IM polybrick.exe /F'
  Delete "$DESKTOP\${APP}.lnk"
  RMDir /r "$SMPROGRAMS\${APP}"
  RMDir /r "$INSTDIR"
  DeleteRegKey HKCU "${UNINST_KEY}"
  DeleteRegKey HKCU "Software\${COMPANY}\${APP}"
  ; Settings (%APPDATA%\PolyBrick) and builds (Documents\PolyBrick) are the player's: they stay.
SectionEnd
