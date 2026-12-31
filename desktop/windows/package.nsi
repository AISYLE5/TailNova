Unicode true
RequestExecutionLevel admin
Name "TailNova"
OutFile "${OUTPUT}"
SetCompressor /SOLID lzma
ManifestDPIAware true
ManifestSupportedOS Win10
AllowSkipFiles off
ShowInstDetails nevershow
ShowUninstDetails nevershow
BrandingText " "
!include "MUI2.nsh"
!include "nsDialogs.nsh"
!include "x64.nsh"
!include "LogicLib.nsh"
!ifndef TARGET_ARCH
  !define TARGET_ARCH "amd64"
!endif
!if "${TARGET_ARCH}" == "arm64"
  !define ExpectedMachine 43620 ; IMAGE_FILE_MACHINE_ARM64
  !define ArchLabel "ARM64"
!else if "${TARGET_ARCH}" == "amd64"
  !define ExpectedMachine 34404 ; IMAGE_FILE_MACHINE_AMD64
  !define ArchLabel "x64"
!else
  !error "Unsupported TailNova Windows architecture"
!endif

Var PinChoice
Var PinBox
Var DesktopChoice
Var DesktopBox
Var FinishShown
Var OpenChoice
Var StartOwned
Var Failure
!define UninstallKey "Software\Microsoft\Windows\CurrentVersion\Uninstall\TailNova"
!define MUI_ICON "tailnova.ico"
!define MUI_UNICON "tailnova.ico"
!define MUI_BGCOLOR "FFFFFF"
!define MUI_TEXTCOLOR "252525"
!define MUI_CUSTOMFUNCTION_ABORT FinishAbort
!define MUI_CUSTOMFUNCTION_GUIINIT InitPlainHeader
!define MUI_CUSTOMFUNCTION_UNGUIINIT un.InitPlainHeader
Page custom SetupPage SetupLeave
!define MUI_PAGE_HEADER_TEXT "$(ProgressTitle)"
!define MUI_PAGE_HEADER_SUBTEXT "$(BuildInfo)"
!define MUI_PAGE_CUSTOMFUNCTION_SHOW ProgressPageShow
!define MUI_PAGE_CUSTOMFUNCTION_LEAVE ProgressPageLeave
!define MUI_INSTFILESPAGE_PROGRESSBAR smooth
!define MUI_INSTFILESPAGE_ABORTHEADER_TEXT "$(InstallFailureTitle)"
!define MUI_INSTFILESPAGE_ABORTHEADER_SUBTEXT "$(FailureSubtitle)"
!insertmacro MUI_PAGE_INSTFILES
!ifdef MUI_INSTFILESPAGE_ABORTHEADER_TEXT
  !undef MUI_INSTFILESPAGE_ABORTHEADER_TEXT
  !undef MUI_INSTFILESPAGE_ABORTHEADER_SUBTEXT
!endif
Page custom FinishPage FinishOpen
!insertmacro MUI_UNPAGE_CONFIRM
!define MUI_PAGE_CUSTOMFUNCTION_LEAVE un.ProgressPageLeave
!define MUI_INSTFILESPAGE_ABORTHEADER_TEXT "$(UninstallFailureTitle)"
!define MUI_INSTFILESPAGE_ABORTHEADER_SUBTEXT "$(FailureSubtitle)"
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "SimpChinese"
SetFont /LANG=1033 "Segoe UI" 9
SetFont /LANG=2052 "Microsoft YaHei UI" 9
!include "installer-strings.nsh"

VIProductVersion "${VERSION}.0"
VIAddVersionKey /LANG=1033 "ProductName" "TailNova"
VIAddVersionKey /LANG=1033 "FileDescription" "TailNova for Windows"
VIAddVersionKey /LANG=1033 "FileVersion" "${VERSION}"
VIAddVersionKey /LANG=1033 "LegalCopyright" "TailNova contributors"

; Failure remains on the wizard's current page. Keep the real transaction's
; abort/exit semantics and make diagnostics selectable instead of modal.
!macro TNFailurePanel
  SetAutoClose false
  SetErrorLevel 1
  Abort
!macroend

; MUI's leave callback runs after the installation thread finishes. A child
; created from the section itself would die with that worker thread.
!macro TNShowFailure
  ${If} $Failure != ""
    System::Store S
    ShowWindow $mui.InstFilesPage.Text ${SW_HIDE}
    ShowWindow $mui.InstFilesPage.ProgressBar ${SW_HIDE}
    ShowWindow $mui.InstFilesPage.Log ${SW_HIDE}
    ShowWindow $mui.InstFilesPage.ShowLogButton ${SW_HIDE}
    System::Call '*(i,i,i,i)p.r0'
    System::Call 'user32::GetClientRect(p $mui.InstFilesPage,p r0)i'
    System::Call '*$0(i,i,i.r4,i.r5)'
    System::Free $0
    ; Six font-relative pixels of padding, scaled for the wizard monitor.
    System::Call 'user32::GetDpiForWindow(p $mui.InstFilesPage)i.r3'
    IntOp $3 $3 * 6
    IntOp $3 $3 / 96
    IntOp $2 $3 * 2
    IntOp $4 $4 - $2
    IntOp $5 $5 - $2
    StrCpy $6 $Failure
    ; Read-only multiline EDIT, native scroll and Ctrl+C.
    System::Call 'user32::CreateWindowExW(i 0x200,w "EDIT",w r6,i 0x50210944,i r3,i r3,i r4,i r5,p $mui.InstFilesPage,p 0,p 0,p 0)p.r8'
    ${If} $8 != 0
      SendMessage $mui.Header.SubText ${WM_GETFONT} 0 0 $7
      SendMessage $8 ${WM_SETFONT} $7 1
      SendMessage $8 0x00B1 0 0 ; EM_SETSEL
    ${Else}
      ; If a native control could not be allocated, keep diagnostics reachable.
      DetailPrint "$Failure"
      SetDetailsView show
      ShowWindow $mui.InstFilesPage.Log ${SW_SHOW}
    ${EndIf}
    ShowWindow $mui.Button.Back ${SW_HIDE}
    ShowWindow $mui.Button.Next ${SW_HIDE}
    EnableWindow $mui.Button.Cancel 1
    SendMessage $mui.Button.Cancel ${WM_SETTEXT} 0 "STR:$(CloseLabel)"
    System::Store L
  ${EndIf}
!macroend

; nsExec captures helper output. Known failures have localized, actionable
; messages; unexpected operating-system errors retain their diagnostic text.
!macro CORE action
  InitPluginsDir
  File "/oname=$PLUGINSDIR\core-service.ps1" "core-service.ps1"
  File "/oname=$PLUGINSDIR\cli-path.ps1" "cli-path.ps1"
  File "/oname=$PLUGINSDIR\install-clients.ps1" "install-clients.ps1"
  File "/oname=$PLUGINSDIR\install-windows.ps1" "install-windows.ps1"
  File "/oname=$PLUGINSDIR\install-transaction.ps1" "install-transaction.ps1"
  File "/oname=$PLUGINSDIR\registry-cleanup.ps1" "registry-cleanup.ps1"
  ${DisableX64FSRedirection}
  nsExec::ExecToStack '"$SYSDIR\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "$PLUGINSDIR\core-service.ps1" ${action} -Payload "$PLUGINSDIR\payload"'
  ${EnableX64FSRedirection}
  Pop $0
  Pop $1
  ${If} $0 != 0
    StrCpy $Failure "$(ErrService)$\r$\n$\r$\n$1"
    ${If} $0 == 20
      StrCpy $Failure "$(ErrOther)"
    ${ElseIf} $0 == 21
      StrCpy $Failure "$(ErrTray)"
    ${ElseIf} $0 == 22
      StrCpy $Failure "$(ErrArch)"
    ${ElseIf} $0 == 23
      StrCpy $Failure "$(ErrMissing)"
    ${ElseIf} $0 == 24
      StrCpy $Failure "$(ErrBusy)"
    ${EndIf}
    !insertmacro TNFailurePanel
  ${EndIf}
!macroend

Function .onInit
  SetAutoClose true
  StrCpy $Failure ""
  ${GetNativeMachineArchitecture} $1
  ${If} $1 != ${ExpectedMachine}
    ; Resolve localized architecture text on SetupPage, after NSIS applies
    ; the selected language. The early flag also prevents path/SCM access.
    StrCpy $Failure 1
    SetErrorLevel 1
    ${If} ${Silent}
      Abort
    ${EndIf}
    Return
  ${EndIf}
  SetRegView 64
  SetShellVarContext all
  StrCpy $INSTDIR "$PROGRAMFILES64\TailNova"
  StrCpy $FinishShown 0
  StrCpy $OpenChoice 0
  StrCpy $StartOwned 0
  StrCpy $PinChoice 0
  StrCpy $DesktopChoice 0
  ; New installs start with no shortcuts. Restore only a recorded user choice.
  ClearErrors
  ReadRegDWORD $0 HKLM "${UninstallKey}" "StartShortcut"
  ${If} ${Errors}
    ; Pre-opt-in installers created a Start link automatically. This is not
    ; consent. Only consider its removal at the known registered install path;
    ; the helper separately validates the exact link target and arguments.
    ReadRegStr $0 HKLM "${UninstallKey}" "InstallLocation"
    ${If} $0 == "$PROGRAMFILES64\TailNova"
      StrCpy $StartOwned 1
    ${EndIf}
  ${ElseIf} $0 == 1
    StrCpy $StartOwned 1
    StrCpy $PinChoice 1
  ${EndIf}
  ClearErrors
  ReadRegDWORD $0 HKLM "${UninstallKey}" "DesktopShortcut"
  ${IfNot} ${Errors}
    StrCpy $DesktopChoice $0
  ${EndIf}
  ClearErrors
FunctionEnd

; Keep native wizard buttons usable with a keyboard, screen reader or high-contrast
; theme. In ordinary mode clip only our own Back/Next/Cancel buttons to a capsule.
!macro TNRoundWizardControl id
  GetDlgItem $0 $HWNDPARENT ${id}
  ${If} $0 != 0
    System::Call '*(i,i,i,i)p.r1'
    System::Call 'user32::GetClientRect(p r0,p r1)i.r4'
    System::Call '*$1(i,i,i.r2,i.r3)'
    System::Free $1
    ${If} $4 != 0
    ${AndIf} $2 > 1
    ${AndIf} $3 > 1
      IntOp $2 $2 + 1
      IntOp $3 $3 + 1
      System::Call 'gdi32::CreateRoundRectRgn(i 0,i 0,i r2,i r3,i r3,i r3)p.r1'
      ${If} $1 != 0
        System::Call 'user32::SetWindowRgn(p r0,p r1,i 1)i.r4'
        ${If} $4 == 0
          System::Call 'gdi32::DeleteObject(p r1)'
        ${EndIf}
      ${EndIf}
    ${EndIf}
  ${EndIf}
!macroend

!macro TNWizardFinish
  System::Store S
  ; NSIS UI runs in a 32-bit process: HIGHCONTRASTW has size 12.
  System::Call '*(i 12,i 0,p 0)p.r1'
  System::Call 'user32::SystemParametersInfoW(i 0x42,i 12,p r1,i 0)i.r0'
  System::Call '*$1(i,i.r2,p)'
  System::Free $1
  IntOp $2 $2 & 1
  ${If} $0 != 0
  ${AndIf} $2 == 0
    !insertmacro TNRoundWizardControl 1
    !insertmacro TNRoundWizardControl 2
    !insertmacro TNRoundWizardControl 3
  ${Else}
    ; Override MUI's fixed white header in high contrast. Empty colors mean
    ; native defaults; dialog text and native checkbox/button colors are also
    ; supplied by Windows.
    SetCtlColors $mui.Header.Text "" ""
    SetCtlColors $mui.Header.SubText "" ""
    SetCtlColors $mui.Header.Background "" ""
  ${EndIf}
  System::Store L
!macroend

; Use native text and system colors. No rail, header bitmap or stock illustration.
Function ProgressPageLeave
  !insertmacro TNShowFailure
FunctionEnd
; Shorten the installer page and shift the native footer by the same
; font-relative distance. Leave the uninstaller's confirmation page alone.
!macro MoveFooter control
  System::Call 'user32::GetWindowRect(p ${control},p r0)'
  System::Call 'user32::MapWindowPoints(p 0,p $HWNDPARENT,p r0,i 2)'
  System::Call '*$0(i.r1,i.r2,i,i)'
  IntOp $2 $2 - $5
  System::Call 'user32::SetWindowPos(p ${control},p 0,i r1,i r2,i 0,i 0,i 0x15)'
!macroend

Function InitPlainHeader
  System::Store S
  System::Call '*(i 0,i 0,i 0,i 40)p.r0'
  System::Call 'user32::MapDialogRect(p $HWNDPARENT,p r0)'
  System::Call '*$0(i,i,i,i.r5)'
  GetDlgItem $4 $HWNDPARENT 1018
  System::Call 'user32::GetClientRect(p r4,p r0)'
  System::Call '*$0(i,i,i.r1,i.r2)'
  IntOp $2 $2 - $5
  System::Call 'user32::SetWindowPos(p r4,p 0,i 0,i 0,i r1,i r2,i 0x16)'
  !insertmacro MoveFooter $mui.Button.Back
  !insertmacro MoveFooter $mui.Button.Next
  !insertmacro MoveFooter $mui.Button.Cancel
  !insertmacro MoveFooter $mui.Line.Standard
  !insertmacro MoveFooter $mui.Line.FullWindow
  !insertmacro MoveFooter $mui.Branding.Text
  !insertmacro MoveFooter $mui.Branding.Background
  System::Call 'user32::GetWindowRect(p $HWNDPARENT,p r0)'
  System::Call '*$0(i.r1,i.r2,i.r3,i.r4)'
  System::Free $0
  IntOp $3 $3 - $1
  IntOp $4 $4 - $2
  IntOp $4 $4 - $5
  IntOp $5 $5 / 2
  IntOp $2 $2 + $5
  System::Call 'user32::SetWindowPos(p $HWNDPARENT,p 0,i r1,i r2,i r3,i r4,i 0x14)'
  System::Store L
  ShowWindow $mui.Header.Image ${SW_HIDE}
  System::Call 'dwmapi::DwmSetWindowAttribute(p $HWNDPARENT,i 33,*i 2,i 4)'
  !insertmacro TNWizardFinish
FunctionEnd
Function un.InitPlainHeader
  ShowWindow $mui.Header.Image ${SW_HIDE}
  System::Call 'dwmapi::DwmSetWindowAttribute(p $HWNDPARENT,i 33,*i 2,i 4)'
  !insertmacro TNWizardFinish
FunctionEnd
Function un.ProgressPageLeave
  !insertmacro TNShowFailure
FunctionEnd

!macro PlainPage
  nsDialogs::Create 1018
  Pop $0
  ${If} $0 == error
    Abort
  ${EndIf}
!macroend

!macro SectionLabel y caption
  ${NSD_CreateLabel} 0u ${y} 100% 12u "${caption}"
  Pop $0
  SendMessage $0 ${WM_SETFONT} $mui.Header.Text.Font 1
!macroend

; All page positions use font-relative dialog units. The same left edge and
; vertical rhythm carry through setup; no artwork or custom-drawn controls.
Function SetupPage
  ${If} $Failure != ""
    StrCpy $Failure "$(ErrArch)"
    !insertmacro MUI_HEADER_TEXT "$(InstallFailureTitle)" "$(BuildInfo)"
    !insertmacro PlainPage
    !insertmacro SectionLabel 14u "$(FailureSubtitle)"
    ${NSD_CreateLabel} 0u 32u 100% 60u "$Failure"
    Pop $0
    ShowWindow $mui.Button.Back ${SW_HIDE}
    ShowWindow $mui.Button.Next ${SW_HIDE}
    SendMessage $mui.Button.Cancel ${WM_SETTEXT} 0 "STR:$(CloseLabel)"
    nsDialogs::Show
    Return
  ${EndIf}
  !insertmacro MUI_HEADER_TEXT "$(SetupTitle)" "$(BuildInfo)"
  !insertmacro PlainPage
  ${NSD_CreateLabel} 0u 2u 100% 18u "$(SetupIntro)"
  Pop $0
  !insertmacro SectionLabel 22u "$(LocationLabel)"
  ${NSD_CreateLabel} 0u 35u 100% 14u "$INSTDIR"
  Pop $0
  !insertmacro SectionLabel 52u "$(LinkTitle)"
  ${NSD_CreateCheckbox} 0u 65u 100% 15u "$(PinLabel)"
  Pop $PinBox
  ${NSD_SetState} $PinBox $PinChoice
  ${NSD_CreateCheckbox} 0u 81u 100% 15u "$(DesktopLabel)"
  Pop $DesktopBox
  ${NSD_SetState} $DesktopBox $DesktopChoice
  SendMessage $mui.Button.Next ${WM_SETTEXT} 0 "STR:$(InstallLabel)"
  nsDialogs::Show
FunctionEnd

Function SetupLeave
  ${If} $Failure != ""
    Abort
  ${EndIf}
  ${NSD_GetState} $PinBox $PinChoice
  ${NSD_GetState} $DesktopBox $DesktopChoice
FunctionEnd

Function FinishPage
  !insertmacro MUI_HEADER_TEXT "$(ReadyTitle)" "$(BuildInfo)"
  !insertmacro PlainPage
  !insertmacro SectionLabel 29u "$(ReadyHeading)"
  ${NSD_CreateLabel} 0u 45u 100% 34u "$(ReadyBody)"
  Pop $0
  StrCpy $FinishShown 1
  ShowWindow $mui.Button.Back ${SW_HIDE}
  ShowWindow $mui.Button.Next ${SW_SHOW}
  SendMessage $mui.Button.Next ${WM_SETTEXT} 0 "STR:$(OpenLabel)"
  EnableWindow $mui.Button.Cancel 1
  System::Call 'user32::GetSystemMenu(p $HWNDPARENT,i 0)p.r0'
  System::Call 'user32::EnableMenuItem(p r0,i 0xF060,i 0)'
  SendMessage $mui.Button.Cancel ${WM_SETTEXT} 0 "STR:$(CloseLabel)"
  nsDialogs::Show
FunctionEnd

!macro TNSHORTCUT action folder
  InitPluginsDir
  File "/oname=$PLUGINSDIR\start-shortcuts.ps1" "start-shortcuts.ps1"
  ${DisableX64FSRedirection}
  nsExec::ExecToStack '"$SYSDIR\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "$PLUGINSDIR\start-shortcuts.ps1" ${action} "${folder}" "$INSTDIR"'
  ${EnableX64FSRedirection}
  Pop $0
  Pop $1
!macroend

; The primary button explicitly requests Open; merely arriving here never does.
Function FinishOpen
  StrCpy $OpenChoice 1
FunctionEnd

Function FinishActions
  IfSilent done
  ${If} $FinishShown != 1
    Return
  ${EndIf}
  ; Consume once. A silent repair or dismissal never implicitly opens the GUI.
  StrCpy $FinishShown 0
  ${If} $OpenChoice == 1
    Exec '"$INSTDIR\TailNova.exe" --setup-open'
  ${EndIf}
  done:
FunctionEnd

Function .onInstSuccess
  Call FinishActions
FunctionEnd

Function FinishAbort
  ${If} $Failure != ""
    SetErrorLevel 1
    Return
  ${EndIf}
  ${If} $FinishShown == 1
    StrCpy $OpenChoice 0
    Call FinishActions
    SetErrorLevel 0
    Return
  ${EndIf}
FunctionEnd

Function ProgressPageShow
  ; Unlike nsDialogs, the native progress page keeps its template height.
  System::Store S
  GetDlgItem $4 $HWNDPARENT 1018
  System::Call '*(i,i,i,i)p.r0'
  System::Call 'user32::GetClientRect(p r4,p r0)'
  System::Call '*$0(i,i,i.r1,i.r2)'
  System::Free $0
  System::Call 'user32::SetWindowPos(p $mui.InstFilesPage,p 0,i 0,i 0,i r1,i r2,i 0x16)'
  System::Store L
  ShowWindow $mui.Button.Back ${SW_HIDE}
  ShowWindow $mui.Button.Next ${SW_HIDE}
FunctionEnd

; Keep the active operation visible while its helper scripts are unpacked.
!macro Progress operation
  SetDetailsPrint textonly
  DetailPrint "$(${operation})"
  SetDetailsPrint listonly
!macroend

Section "TailNova"
  SetRegView 64
  SetShellVarContext all
  StrCpy $INSTDIR "$PROGRAMFILES64\TailNova"
  ; Extracting or cancelling here cannot touch the live installation/service.
  InitPluginsDir
  SetOutPath "$PLUGINSDIR\payload"
  File "/oname=TailNova.exe" "${GUI}"
  SetOutPath "$PLUGINSDIR\payload\bin"
  File "/oname=tailnova.exe" "${UPDATER}"
  SetOutPath "$PLUGINSDIR\payload\core"
  File "${SEED}\tailscale.exe"
  File "${SEED}\tailscaled.exe"
  File "${SEED}\wintun.dll"
  File "${SEED}\LICENSE"
  File "${SEED}\THIRD-PARTY.md"
  File "${SEED}\WINTUN-LICENSE.txt"
  File "${SEED}\seed.json"
  ClearErrors
  WriteUninstaller "$PLUGINSDIR\payload\Uninstall.exe"
  ${If} ${Errors}
    StrCpy $Failure "$(ErrPayload)"
    !insertmacro TNFailurePanel
  ${EndIf}
  !insertmacro Progress ProgressSettings
  !insertmacro CORE Install
  !insertmacro Progress ProgressRegistry
  WriteRegStr HKLM "${UninstallKey}" "DisplayName" "TailNova"
  WriteRegStr HKLM "${UninstallKey}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "${UninstallKey}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKLM "${UninstallKey}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${UninstallKey}" "DisplayIcon" "$INSTDIR\TailNova.exe,0"
  !insertmacro Progress ProgressCli
  !insertmacro CORE AddCli
  SendMessage ${HWND_BROADCAST} ${WM_SETTINGCHANGE} 0 "STR:Environment" /TIMEOUT=2500
  !insertmacro Progress ProgressFinish
  ${If} $PinChoice == 1
    !insertmacro TNSHORTCUT Add "$SMPROGRAMS"
    ${If} $0 == 0
      StrCpy $StartOwned 1
      ; Pinning is best-effort and requires the interactive user's consent.
      ; Repairing silently may restore the chosen link, but never requests a pin.
      IfSilent skip_pin
      ExecWait '"$INSTDIR\TailNova.exe" --setup-pin' $0
      skip_pin:
    ${Else}
      StrCpy $StartOwned 0
    ${EndIf}
  ${ElseIf} $StartOwned == 1
    !insertmacro TNSHORTCUT Remove "$SMPROGRAMS"
    StrCpy $StartOwned 0
  ${EndIf}
  WriteRegDWORD HKLM "${UninstallKey}" "StartShortcut" $StartOwned
  ReadRegDWORD $0 HKLM "${UninstallKey}" "DesktopShortcut"
  ${If} $DesktopChoice == 1
    ${If} ${FileExists} "$DESKTOP\TailNova.lnk"
    ${AndIf} $0 != 1
      ; Never overwrite an unrelated shortcut.
      StrCpy $DesktopChoice 0
    ${Else}
      ; A user may have redirected our old .lnk since the last installation.
      ; A historical checkbox alone is not proof that we still own the file.
      !insertmacro TNSHORTCUT Add "$DESKTOP"
      ${If} $0 != 0
        StrCpy $DesktopChoice 0
      ${EndIf}
    ${EndIf}
  ${ElseIf} $0 == 1
    !insertmacro TNSHORTCUT Remove "$DESKTOP"
  ${EndIf}
  WriteRegDWORD HKLM "${UninstallKey}" "DesktopShortcut" $DesktopChoice
SectionEnd

Section "Uninstall"
  SetRegView 64
  SetShellVarContext all
  StrCpy $INSTDIR "$PROGRAMFILES64\TailNova"
  !insertmacro CORE Remove
  ReadRegDWORD $0 HKLM "${UninstallKey}" "DesktopShortcut"
  ${If} $0 == 1
    !insertmacro TNSHORTCUT Remove "$DESKTOP"
  ${EndIf}
  !insertmacro CORE CleanRegistration
  !insertmacro CORE RemoveCli
  SendMessage ${HWND_BROADCAST} ${WM_SETTINGCHANGE} 0 "STR:Environment" /TIMEOUT=2500
  ReadRegDWORD $0 HKLM "${UninstallKey}" "StartShortcut"
  ${If} $0 == 1
    !insertmacro TNSHORTCUT Remove "$SMPROGRAMS"
  ${EndIf}
  Delete "$INSTDIR\.core-update.lock"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  DeleteRegKey HKLM "${UninstallKey}"
SectionEnd
