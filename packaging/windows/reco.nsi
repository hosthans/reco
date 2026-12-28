Unicode true
!include "MUI2.nsh"
!include "x64.nsh"

Name "reco"
OutFile "..\..\build\reco-${VERSION}-windows-x86_64-setup.exe"
InstallDir "$PROGRAMFILES64\reco"
RequestExecutionLevel admin

!define UNINSTALL "Software\Microsoft\Windows\CurrentVersion\Uninstall\reco"
!define POWERSHELL '"$SYSDIR\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass'

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_FUNCTION start_reco
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "German"

Function .onInit
    ${IfNot} ${RunningX64}
        MessageBox MB_ICONSTOP "reco needs 64-bit Windows."
        Abort
    ${EndIf}
    SetRegView 64
FunctionEnd

; the window must not run as administrator, explorer starts it as the user
Function start_reco
    Exec '"$WINDIR\explorer.exe" "$INSTDIR\reco-gui.exe"'
FunctionEnd

Section "reco" SecMain
    SectionIn RO
    SetRegView 64
    ; a running service keeps its program open
    nsExec::ExecToLog '"$SYSDIR\sc.exe" stop reco'
    Sleep 2000
    SetOutPath "$INSTDIR"
    File "..\..\build\windows\reco.exe"
    File "..\..\build\windows\reco-gui.exe"
    File "..\..\build\windows\wintun.dll"
    File "..\..\build\windows\wintun-license.txt"
    File "..\..\build\windows\reco-share.ps1"
    File "..\..\build\windows\reco-share.cmd"
    File "..\..\build\windows\path.ps1"
    WriteUninstaller "$INSTDIR\uninstall.exe"

    nsExec::ExecToLog '"$INSTDIR\reco.exe" service-install'
    Pop $0
    ${If} $0 != 0
        MessageBox MB_ICONSTOP "The reco service could not be started." /SD IDOK
        Abort
    ${EndIf}
    nsExec::ExecToLog `${POWERSHELL} -File "$INSTDIR\path.ps1" add`

    SetShellVarContext all
    CreateShortcut "$SMPROGRAMS\reco.lnk" "$INSTDIR\reco-gui.exe"
    WriteRegStr HKLM "${UNINSTALL}" "DisplayName" "reco"
    WriteRegStr HKLM "${UNINSTALL}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKLM "${UNINSTALL}" "UninstallString" '"$INSTDIR\uninstall.exe"'
SectionEnd

Section "Let the other computer reach this one through the tunnel" SecFirewall
    nsExec::ExecToLog '"$SYSDIR\netsh.exe" advfirewall firewall delete rule name="reco tunnel"'
    nsExec::ExecToLog '"$SYSDIR\netsh.exe" advfirewall firewall add rule name="reco tunnel" dir=in action=allow localip=10.77.0.1,10.77.0.2 remoteip=10.77.0.1,10.77.0.2'
SectionEnd

Section /o "Give access to other devices in the network of this computer (host)" SecShare
    nsExec::ExecToLog `${POWERSHELL} -File "$INSTDIR\reco-share.ps1" on`
    Pop $0
    ${If} $0 != 0
        MessageBox MB_ICONEXCLAMATION "Sharing could not be turned on, see reco-share." /SD IDOK
    ${EndIf}
SectionEnd

Section "Uninstall"
    SetRegView 64
    nsExec::ExecToLog `${POWERSHELL} -File "$INSTDIR\reco-share.ps1" off`
    nsExec::ExecToLog '"$INSTDIR\reco.exe" service-remove'
    nsExec::ExecToLog '"$SYSDIR\netsh.exe" advfirewall firewall delete rule name="reco tunnel"'
    nsExec::ExecToLog `${POWERSHELL} -File "$INSTDIR\path.ps1" remove`
    SetShellVarContext all
    Delete "$SMPROGRAMS\reco.lnk"
    Delete "$INSTDIR\reco.exe"
    Delete "$INSTDIR\reco-gui.exe"
    Delete "$INSTDIR\wintun.dll"
    Delete "$INSTDIR\wintun-license.txt"
    Delete "$INSTDIR\reco-share.ps1"
    Delete "$INSTDIR\reco-share.cmd"
    Delete "$INSTDIR\path.ps1"
    Delete "$INSTDIR\sharing"
    Delete "$INSTDIR\uninstall.exe"
    RMDir "$INSTDIR"
    DeleteRegKey HKLM "${UNINSTALL}"
    DeleteRegKey HKLM "Software\reco"
    ; keys stay in %ProgramData%\reco, as on the other systems
SectionEnd
