Unicode true
!include "MUI2.nsh"
!include "x64.nsh"
!include "LogicLib.nsh"

Name "reco"
OutFile "..\..\build\reco-${VERSION}-windows-x86_64-setup.exe"
InstallDir "$PROGRAMFILES64\reco"
RequestExecutionLevel admin

!define UNINSTALL "Software\Microsoft\Windows\CurrentVersion\Uninstall\reco"

!define MUI_ICON "..\icons\reco.ico"
!define MUI_UNICON "..\icons\reco.ico"
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "..\notices\windows-page.rtf"
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_FUNCTION start_reco
!insertmacro MUI_PAGE_FINISH
!define MUI_UNCONFIRMPAGE_TEXT_TOP "reco is removed together with all its keys, settings and pairings. No warranty, no liability."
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
    nsExec::ExecToLog '"$SYSDIR\taskkill.exe" /f /im reco-gui.exe'
    nsExec::ExecToLog '"$SYSDIR\sc.exe" stop reco'
    Sleep 2000
    SetOutPath "$INSTDIR"
    File "..\..\build\windows\reco.exe"
    File "..\..\build\windows\reco-gui.exe"
    File "..\..\build\windows\wintun.dll"
    File "..\..\build\windows\wintun-license.txt"
    File "..\..\LICENSE"
    File /oname=THIRD-PARTY.txt "..\notices\windows.txt"
    WriteUninstaller "$INSTDIR\uninstall.exe"

    nsExec::ExecToLog '"$INSTDIR\reco.exe" service-install'
    Pop $0
    ${If} $0 != 0
        MessageBox MB_ICONSTOP "The reco service could not be started." /SD IDOK
        Abort
    ${EndIf}

    SetShellVarContext all
    CreateShortcut "$SMPROGRAMS\reco.lnk" "$INSTDIR\reco-gui.exe"
    WriteRegStr HKLM "${UNINSTALL}" "DisplayName" "reco"
    WriteRegStr HKLM "${UNINSTALL}" "DisplayIcon" "$INSTDIR\reco-gui.exe"
    WriteRegStr HKLM "${UNINSTALL}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKLM "${UNINSTALL}" "UninstallString" '"$INSTDIR\uninstall.exe"'
SectionEnd

Section "Let the other computer reach this one through the tunnel" SecFirewall
    nsExec::ExecToLog '"$SYSDIR\netsh.exe" advfirewall firewall delete rule name="reco tunnel"'
    nsExec::ExecToLog '"$SYSDIR\netsh.exe" advfirewall firewall add rule name="reco tunnel" dir=in action=allow localip=10.77.0.1,10.77.0.2 remoteip=10.77.0.1,10.77.0.2'
SectionEnd

Section /o "Give access to other devices in the network of this computer (host)" SecShare
    nsExec::ExecToLog '"$INSTDIR\reco.exe" share on'
    Pop $0
    ${If} $0 != 0
        MessageBox MB_ICONEXCLAMATION "Sharing could not be turned on, see reco share." /SD IDOK
    ${EndIf}
SectionEnd

Section "Uninstall"
    SetRegView 64
    nsExec::ExecToLog '"$SYSDIR\taskkill.exe" /f /im reco-gui.exe'
    nsExec::ExecToLog '"$INSTDIR\reco.exe" share off'
    nsExec::ExecToLog '"$INSTDIR\reco.exe" service-remove'
    nsExec::ExecToLog '"$SYSDIR\netsh.exe" advfirewall firewall delete rule name="reco tunnel"'
    SetShellVarContext all
    Delete "$SMPROGRAMS\reco.lnk"
    Delete "$INSTDIR\reco.exe"
    Delete "$INSTDIR\reco-gui.exe"
    Delete "$INSTDIR\wintun.dll"
    Delete "$INSTDIR\wintun-license.txt"
    Delete "$INSTDIR\LICENSE"
    Delete "$INSTDIR\THIRD-PARTY.txt"
    Delete "$INSTDIR\sharing"
    Delete "$INSTDIR\uninstall.exe"
    RMDir "$INSTDIR"
    DeleteRegKey HKLM "${UNINSTALL}"
    DeleteRegKey HKLM "Software\reco"
    ; the autostart entry of every user who is signed in
    DeleteRegValue HKCU "Software\Microsoft\Windows\CurrentVersion\Run" "reco"
    StrCpy $0 0
    ${Do}
        EnumRegKey $1 HKU "" $0
        ${If} $1 == ""
            ${ExitDo}
        ${EndIf}
        DeleteRegValue HKU "$1\Software\Microsoft\Windows\CurrentVersion\Run" "reco"
        IntOp $0 $0 + 1
    ${Loop}
    RMDir /r "$APPDATA\reco"
    FindFirst $0 $1 "$PROFILE\..\*"
    ${DoWhile} $1 != ""
        StrCpy $2 "$PROFILE\..\$1\.config\reco-gui"
        Delete "$2\host\networks"
        Delete "$2\client\networks"
        Delete "$2\lock"
        Delete "$2\show"
        Delete "$2\open-host"
        Delete "$2\last-host"
        RMDir "$2\client-2"
        RMDir "$2\client-3"
        RMDir "$2\client-4"
        RMDir "$2\client-5"
        RMDir "$2\client-6"
        RMDir "$2\client-7"
        RMDir "$2\client-8"
        RMDir "$2\host"
        RMDir "$2\client"
        RMDir "$2"
        FindNext $0 $1
    ${Loop}
    FindClose $0
SectionEnd
