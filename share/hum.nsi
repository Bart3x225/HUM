; Per-user installer: no administrator rights, nothing outside the profile.
Unicode true
!include MUI2.nsh
!include LogicLib.nsh
!include x64.nsh
!include WinVer.nsh
!include FileFunc.nsh

Name "HUM"
OutFile "${OUTPUT}"
InstallDir "$LOCALAPPDATA\Programs\HUM"
RequestExecutionLevel user
SetCompressor /SOLID lzma
VIProductVersion "${VERSION}.0"
VIAddVersionKey ProductName "HUM"
VIAddVersionKey FileDescription "HUM installer"
VIAddVersionKey FileVersion "${VERSION}"
VIAddVersionKey LegalCopyright "MIT License"

!define MUI_ICON "hum.ico"
!define MUI_UNICON "hum.ico"
!define UNKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\HUM"
!define MUI_FINISHPAGE_RUN "$INSTDIR\hum.exe"
!define MUI_FINISHPAGE_RUN_PARAMETERS "start"
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "Polish"
!insertmacro MUI_LANGUAGE "Danish"

LangString OldWindows ${LANG_ENGLISH} "HUM needs 64-bit Windows 10 or 11."
LangString OldWindows ${LANG_POLISH} "HUM wymaga 64-bitowego Windows 10 lub 11."
LangString OldWindows ${LANG_DANISH} "HUM kræver 64-bit Windows 10 eller 11."
LangString Busy ${LANG_ENGLISH} "HUM is still running. Quit it from the tray and try again."
LangString Busy ${LANG_POLISH} "HUM nadal działa. Zamknij go z zasobnika i spróbuj ponownie."
LangString Busy ${LANG_DANISH} "HUM kører stadig. Afslut den fra systembakken, og prøv igen."

Function .onInit
  ${IfNot} ${RunningX64}
  ${OrIfNot} ${AtLeastWin10}
    MessageBox MB_ICONSTOP "$(OldWindows)" /SD IDOK
    Abort
  ${EndIf}
FunctionEnd

; Ask a running HUM to quit, then wait until its file can be replaced.
!macro CloseHum un
Function ${un}CloseHum
  ${If} ${FileExists} "$INSTDIR\hum.exe"
    ExecWait '"$INSTDIR\hum.exe" quit'
    StrCpy $1 0
    ${Do}
      ClearErrors
      FileOpen $0 "$INSTDIR\hum.exe" a
      ${IfNot} ${Errors}
        FileClose $0
        ${ExitDo}
      ${EndIf}
      IntOp $1 $1 + 1
      ${If} $1 > 25
        MessageBox MB_ICONSTOP "$(Busy)" /SD IDOK
        Abort
      ${EndIf}
      Sleep 200
    ${Loop}
  ${EndIf}
FunctionEnd
!macroend
!insertmacro CloseHum ""
!insertmacro CloseHum "un."

; Only folders this installer created. Settings live elsewhere.
!macro RemoveFiles
  RMDir /r "$INSTDIR\qml"
  RMDir /r "$INSTDIR\plugins"
  RMDir /r "$INSTDIR\fonts"
  RMDir /r "$INSTDIR\licenses"
  Delete "$INSTDIR\*.dll"
  Delete "$INSTDIR\hum.exe"
  Delete "$INSTDIR\qt.conf"
!macroend

Section
  Call CloseHum
  !insertmacro RemoveFiles
  SetOutPath "$INSTDIR"
  File /r "${FILES}\*.*"
  WriteUninstaller "$INSTDIR\uninstall.exe"
  CreateShortcut "$SMPROGRAMS\HUM.lnk" "$INSTDIR\hum.exe" "toggle"
  WriteRegStr HKCU "${UNKEY}" "DisplayName" "HUM"
  WriteRegStr HKCU "${UNKEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNKEY}" "DisplayIcon" "$INSTDIR\hum.exe"
  WriteRegStr HKCU "${UNKEY}" "Publisher" "Bart"
  WriteRegStr HKCU "${UNKEY}" "URLInfoAbout" "https://github.com/Bart3x225/HUM"
  WriteRegStr HKCU "${UNKEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNKEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKCU "${UNKEY}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegDWORD HKCU "${UNKEY}" "EstimatedSize" ${SIZE}
  WriteRegDWORD HKCU "${UNKEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNKEY}" "NoRepair" 1
  ; HUM started this installer to update itself, so bring it back.
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/UPDATE" $1
  ${IfNot} ${Errors}
    Exec '"$INSTDIR\hum.exe" start'
  ${EndIf}
SectionEnd

Section "Uninstall"
  Call un.CloseHum
  !insertmacro RemoveFiles
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\HUM.lnk"
  DeleteRegValue HKCU "Software\Microsoft\Windows\CurrentVersion\Run" "HUM"
  DeleteRegKey HKCU "${UNKEY}"
SectionEnd
