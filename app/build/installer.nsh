; An update keeps the shortcuts that are there, and Windows keeps the picture it
; remembers for them. This has it look again, so a new icon shows at once.
!macro customInstall
  System::Call 'Shell32::SHChangeNotify(i 0x8000000, i 0, i 0, i 0)'
!macroend

; The host engine is a Windows service outside the app's own folder (see
; src/main/service.js), so removing Solstice has to remove that too. An update
; runs the old version's uninstaller as well, and must leave it alone.
!macro customUnInstall
  ${ifNot} ${isUpdated}
    ReadRegStr $R0 HKLM "SYSTEM\CurrentControlSet\Services\SolsticeHost" "ImagePath"
    ${if} $R0 != ""
      removeHost:
      ClearErrors
      ExecShellWait "runas" "$SYSDIR\cmd.exe" '/c "net stop SolsticeHost & sc delete SolsticeHost & ping -n 3 127.0.0.1 >nul & rmdir /s /q "$PROGRAMFILES64\Solstice Host" & netsh advfirewall firewall delete rule name="Solstice Host (TCP)" & netsh advfirewall firewall delete rule name="Solstice Host (UDP)""' SW_HIDE
      ${if} ${Errors}
        MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "Removing the host engine needs your permission. Without it, the engine stays on this PC." /SD IDCANCEL IDRETRY removeHost
      ${endIf}
    ${endIf}
  ${endIf}
!macroend
