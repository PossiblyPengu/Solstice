Unicode True

!ifndef VERSION
  !define VERSION "0.1.0"
!endif

!include "MUI2.nsh"
!include "FileFunc.nsh"

!define MUI_ICON "resources\solstice.ico"
!define MUI_UNICON "resources\solstice.ico"
!define MUI_ABORTWARNING

Name "Solstice"
OutFile "${OUTFILE}"
InstallDir "$LOCALAPPDATA\Programs\solstice"
InstallDirRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Solstice" "InstallLocation"
RequestExecutionLevel user
BrandingText "Solstice"

Var RESTART

Function .onInit
  ${GetParameters} $R0
  ClearErrors
  ${GetOptions} $R0 "/R" $R1
  IfErrors no_restart_flag
  StrCpy $RESTART "1"
  no_restart_flag:
FunctionEnd

!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Section "Solstice" SecMain
  ; An update starts this installer while Solstice is still closing. Its Qt
  ; DLLs stay locked until the process has gone, and writing over a locked one
  ; leaves a mix of versions, so wait for Solstice to exit first.
  IfFileExists "$INSTDIR\solstice.exe" 0 solstice_gone
    nsExec::ExecToLog 'powershell.exe -NoProfile -NonInteractive -Command "Wait-Process -Name solstice -Timeout 25 -ErrorAction SilentlyContinue"'
  solstice_gone:
  SetOutPath "$INSTDIR"
  File /r "dist\windows\*"

  CreateShortcut "$DESKTOP\Solstice.lnk" "$INSTDIR\solstice.exe"
  CreateShortcut "$SMPROGRAMS\Solstice.lnk" "$INSTDIR\solstice.exe"

  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Solstice" "DisplayName" "Solstice"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Solstice" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Solstice" "Publisher" "PossiblyPengu"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Solstice" "DisplayIcon" "$INSTDIR\solstice.exe"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Solstice" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Solstice" "UninstallString" '"$INSTDIR\Uninstall Solstice.exe"'
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Solstice" "QuietUninstallString" '"$INSTDIR\Uninstall Solstice.exe" /S'
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Solstice" "NoModify" 1
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Solstice" "NoRepair" 1
  WriteUninstaller "$INSTDIR\Uninstall Solstice.exe"

  System::Call 'Shell32::SHChangeNotify(i 0x8000000, i 0, i 0, i 0)'

  ; An update asks for the app back once its files are in place.
  StrCmp $RESTART "1" 0 no_restart
    Exec '"$INSTDIR\solstice.exe"'
  no_restart:
SectionEnd

Section "Uninstall"
  ReadRegStr $R0 HKLM "SYSTEM\CurrentControlSet\Services\SolsticeHost" "ImagePath"
  StrCmp $R0 "" no_host
    ExecShellWait "runas" "$SYSDIR\cmd.exe" '/c "net stop SolsticeHost & sc delete SolsticeHost & ping -n 3 127.0.0.1 >nul & rmdir /s /q "$PROGRAMFILES64\Solstice Host" & netsh advfirewall firewall delete rule name="Solstice Host (TCP)" & netsh advfirewall firewall delete rule name="Solstice Host (UDP)""' SW_HIDE
  no_host:

  Delete "$DESKTOP\Solstice.lnk"
  Delete "$SMPROGRAMS\Solstice.lnk"
  Delete "$SMPROGRAMS\Solstice\Solstice.lnk"
  Delete "$SMPROGRAMS\Solstice\Uninstall Solstice.lnk"
  RMDir "$SMPROGRAMS\Solstice"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Solstice"
  DeleteRegValue HKCU "Software\Microsoft\Windows\CurrentVersion\Run" "Solstice"

  RMDir /r "$INSTDIR"
SectionEnd
