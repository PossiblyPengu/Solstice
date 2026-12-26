Unicode True

!ifndef VERSION
  !define VERSION "0.1.0"
!endif

!include "MUI2.nsh"

!define MUI_ICON "app\build\icon.ico"
!define MUI_UNICON "app\build\icon.ico"
!define MUI_ABORTWARNING

Name "Solstice"
OutFile "${OUTFILE}"
InstallDir "$LOCALAPPDATA\Programs\solstice"
RequestExecutionLevel user
BrandingText "Solstice"

!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Section "Solstice" SecMain
  SetOutPath "$INSTDIR"
  File /r "native\dist\windows\*"

  CreateShortcut "$DESKTOP\Solstice.lnk" "$INSTDIR\solstice.exe"
  CreateDirectory "$SMPROGRAMS\Solstice"
  CreateShortcut "$SMPROGRAMS\Solstice\Solstice.lnk" "$INSTDIR\solstice.exe"
  CreateShortcut "$SMPROGRAMS\Solstice\Uninstall Solstice.lnk" "$INSTDIR\Uninstall Solstice.exe"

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
SectionEnd

Section "Uninstall"
  ReadRegStr $R0 HKLM "SYSTEM\CurrentControlSet\Services\SolsticeHost" "ImagePath"
  StrCmp $R0 "" no_host
    ExecShellWait "runas" "$SYSDIR\cmd.exe" '/c "net stop SolsticeHost & sc delete SolsticeHost & ping -n 3 127.0.0.1 >nul & rmdir /s /q "$PROGRAMFILES64\Solstice Host" & netsh advfirewall firewall delete rule name="Solstice Host (TCP)" & netsh advfirewall firewall delete rule name="Solstice Host (UDP)""' SW_HIDE
  no_host:

  Delete "$DESKTOP\Solstice.lnk"
  Delete "$SMPROGRAMS\Solstice\Solstice.lnk"
  Delete "$SMPROGRAMS\Solstice\Uninstall Solstice.lnk"
  RMDir "$SMPROGRAMS\Solstice"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Solstice"
  DeleteRegValue HKCU "Software\Microsoft\Windows\CurrentVersion\Run" "Solstice"

  RMDir /r "$INSTDIR"
SectionEnd
