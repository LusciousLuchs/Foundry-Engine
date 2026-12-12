; Flight Deck Windows installer (NSIS 3). Built by packaging/build_windows.sh:
;   makensis -DVERSION=1.0.0 -DSRCDIR=../dist/FlightDeck -DOUTFILE=../dist/FlightDeck-1.0.0-Setup.exe packaging/installer.nsi
Unicode true
Target amd64-unicode           ; a 64-bit installer: no 32-bit runtime needed (Proton, Wine)
!include "MUI2.nsh"
!include "x64.nsh"

!ifndef VERSION
  !define VERSION "1.0.0"
!endif
!ifndef SRCDIR
  !define SRCDIR "..\dist\FlightDeck"
!endif
!ifndef OUTFILE
  !define OUTFILE "..\dist\FlightDeck-${VERSION}-Setup.exe"
!endif
!define APPNAME "Flight Deck"
!define UNINSTKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\FlightDeck"

Name "${APPNAME}"
OutFile "${OUTFILE}"
InstallDir "$PROGRAMFILES64\${APPNAME}"
InstallDirRegKey HKLM "Software\FlightDeck" "InstallDir"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
BrandingText "${APPNAME} ${VERSION}"
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${APPNAME}"
VIAddVersionKey "FileDescription" "${APPNAME} installer"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" ""

!define MUI_ICON "flightdeck.ico"
!define MUI_UNICON "flightdeck.ico"
!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TITLE "Flight Deck ${VERSION}"
!define MUI_WELCOMEPAGE_TEXT "WW2 Pacific carrier flight sim: the F4U Corsair and SBD Dauntless off a US carrier, the A6M Zero and B5N Kate off a Japanese one.$\r$\n$\r$\nThis will install Flight Deck on your computer."
!define MUI_FINISHPAGE_RUN "$INSTDIR\FlightDeck.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Fly now"
!define MUI_FINISHPAGE_SHOWREADME "$INSTDIR\PLAYING.txt"
!define MUI_FINISHPAGE_SHOWREADME_TEXT "Show controls and tips"
!define MUI_FINISHPAGE_SHOWREADME_NOTCHECKED

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "Flight Deck needs 64-bit Windows."
    Abort
  ${EndIf}
  SetRegView 64
FunctionEnd

Section "Flight Deck (required)" SecGame
  SectionIn RO
  SetOutPath "$INSTDIR"
  File "${SRCDIR}\FlightDeck.exe"
  File "${SRCDIR}\*.dll"
  File "${SRCDIR}\PLAYING.txt"
  File "/oname=FlightDeck.ico" "flightdeck.ico"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  WriteRegStr HKLM "Software\FlightDeck" "InstallDir" "$INSTDIR"
  WriteRegStr HKLM "${UNINSTKEY}" "DisplayName" "${APPNAME}"
  WriteRegStr HKLM "${UNINSTKEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "${UNINSTKEY}" "Publisher" "${APPNAME}"
  WriteRegStr HKLM "${UNINSTKEY}" "DisplayIcon" "$INSTDIR\FlightDeck.ico"
  WriteRegStr HKLM "${UNINSTKEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${UNINSTKEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKLM "${UNINSTKEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegDWORD HKLM "${UNINSTKEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINSTKEY}" "NoRepair" 1
SectionEnd

Section "Start menu shortcuts" SecStart
  SetShellVarContext all
  CreateDirectory "$SMPROGRAMS\${APPNAME}"
  CreateShortcut "$SMPROGRAMS\${APPNAME}\${APPNAME}.lnk" "$INSTDIR\FlightDeck.exe" "" "$INSTDIR\FlightDeck.ico"
  CreateShortcut "$SMPROGRAMS\${APPNAME}\${APPNAME} (Vulkan).lnk" "$INSTDIR\FlightDeck.exe" "--rendering-driver vulkan" "$INSTDIR\FlightDeck.ico"
  CreateShortcut "$SMPROGRAMS\${APPNAME}\Controls and tips.lnk" "$INSTDIR\PLAYING.txt"
  CreateShortcut "$SMPROGRAMS\${APPNAME}\Uninstall ${APPNAME}.lnk" "$INSTDIR\Uninstall.exe"
SectionEnd

Section "Desktop shortcut" SecDesk
  SetShellVarContext all
  CreateShortcut "$DESKTOP\${APPNAME}.lnk" "$INSTDIR\FlightDeck.exe" "" "$INSTDIR\FlightDeck.ico"
SectionEnd

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SecGame} "The game."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecStart} "Start menu entries, including one that starts the game with Vulkan instead of Direct3D 12."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecDesk} "A desktop shortcut."
!insertmacro MUI_FUNCTION_DESCRIPTION_END

Function un.onInit
  SetRegView 64
FunctionEnd

Section "Uninstall"
  SetShellVarContext all
  Delete "$DESKTOP\${APPNAME}.lnk"
  RMDir /r "$SMPROGRAMS\${APPNAME}"
  Delete "$INSTDIR\FlightDeck.exe"
  Delete "$INSTDIR\*.dll"
  Delete "$INSTDIR\PLAYING.txt"
  Delete "$INSTDIR\FlightDeck.ico"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  DeleteRegKey HKLM "${UNINSTKEY}"
  DeleteRegKey HKLM "Software\FlightDeck"
SectionEnd
