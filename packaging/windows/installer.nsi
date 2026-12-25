; SPDX-License-Identifier: GPL-2.0-or-later
; Installer for Windows, built by scripts/build-windows-installer.sh, which passes VERSION, FILES and OUTPUT.
Unicode true
!include MUI2.nsh
!include x64.nsh
!include WinVer.nsh
!include FileFunc.nsh

!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\xwpad"

Var Update ; "1" if started by xwpad-update.exe

Name "xwpad"
OutFile "${OUTPUT}"
InstallDir "$PROGRAMFILES64\xwpad"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
VIProductVersion "${VERSION}.0"
VIAddVersionKey ProductName "xwpad"
VIAddVersionKey FileDescription "xwpad installer"
VIAddVersionKey FileVersion "${VERSION}"
VIAddVersionKey LegalCopyright "xwpad contributors, GPL-2.0"

!define MUI_ICON "xwpad.ico"
!define MUI_UNICON "xwpad.ico"
!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TEXT "xwpad connects Xbox One and Xbox Series controllers through an ordinary USB Wi-Fi adapter.$\r$\n$\r$\n\
You need an adapter with a supported chip, such as RTL8812AU or RTL8814AU. You choose it after the installation. \
Windows support is experimental.$\r$\n$\r$\nClick Next to continue."
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_TEXT "Set up the adapter and pair a controller"
!define MUI_FINISHPAGE_RUN_FUNCTION StartApp
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${FILES}\LICENSE"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

; Through Explorer, so that xwpad does not inherit the administrator rights of the installer.
Function StartApp
  Exec '"$WINDIR\explorer.exe" "$INSTDIR\xwpad-app.exe"'
FunctionEnd

!macro CloseRunning
  ; xwpad.exe closes by itself and frees the adapter, the windows have nothing to save.
  FindWindow $0 "xwpad"
  ${If} $0 <> 0
    SendMessage $0 ${WM_CLOSE} 0 0 /TIMEOUT=5000
    Sleep 2000
  ${EndIf}
  ; Also ends an xwpad.exe in the session of another user, which FindWindow does not see.
  nsExec::Exec 'taskkill /F /IM xwpad-update.exe /IM xwpad-app.exe /IM xwpad-dev.exe /IM xwpad.exe'
  Pop $0
  Sleep 500
!macroend

Function .onInit
  ${IfNot} ${RunningX64}
  ${OrIfNot} ${AtLeastWin10}
    MessageBox MB_ICONSTOP "xwpad needs a 64-bit version of Windows 10 or 11." /SD IDOK
    Abort
  ${EndIf}
  SetRegView 64
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/UPDATE" $1
  ${IfNot} ${Errors}
    StrCpy $Update 1
  ${EndIf}
  ; An update goes where xwpad is already installed. DisplayIcon is also there in version 0.1.0.
  ${If} $INSTDIR == "$PROGRAMFILES64\xwpad" ; not changed with /D=
    ReadRegStr $0 HKLM "${UNINSTALL_KEY}" "DisplayIcon"
    ${If} ${FileExists} "$0"
      ${GetParent} "$0" $INSTDIR
    ${EndIf}
  ${EndIf}
FunctionEnd

Function un.onInit
  SetRegView 64
FunctionEnd

Section
  SetShellVarContext all
  SetOutPath "$INSTDIR"
  StrCpy $R0 0
  copy:
  !insertmacro CloseRunning
  ClearErrors
  File "${FILES}\*.*"
  ; Without a window, NSIS skips files that are in use and carries on, which would leave a mixture of two versions.
  ${If} ${Silent}
  ${AndIf} ${Errors}
    IntOp $R0 $R0 + 1
    ${If} $R0 < 5
      Sleep 2000
      Goto copy
    ${EndIf}
    ${If} $Update == 1
      MessageBox MB_ICONSTOP "xwpad could not be updated completely, because another program uses its files. Restart the computer and try again."
    ${EndIf}
    SetErrorLevel 2
    Abort
  ${EndIf}

  ; ViGEmBus provides the virtual gamepads. Other programs use it too, so an existing one is kept.
  ReadRegStr $0 HKLM "SYSTEM\CurrentControlSet\Services\ViGEmBus" "ImagePath"
  ${If} $0 == ""
    DetailPrint "Installing the gamepad driver ViGEmBus..."
    SetOutPath "$PLUGINSDIR"
    File "${VIGEM}"
    ExecWait '"$PLUGINSDIR\${VIGEM_NAME}" /exenoui /qn /norestart' $0
    ${If} $0 == 3010 ; success, restart required
      SetRebootFlag true
    ${ElseIf} $0 <> 0
      MessageBox MB_ICONEXCLAMATION "The gamepad driver ViGEmBus could not be installed (code $0). Without it, games do not see the controllers." /SD IDOK
    ${EndIf}
    SetOutPath "$INSTDIR"
  ${EndIf}

  CreateShortcut "$SMPROGRAMS\xwpad.lnk" "$INSTDIR\xwpad-app.exe" "" "$INSTDIR\xwpad.exe" 0
  WriteUninstaller "$INSTDIR\uninstall.exe"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayName" "xwpad"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\xwpad.exe"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "Publisher" "xwpad contributors"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "URLInfoAbout" "https://github.com/LimitlessGreen/xwpad"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKLM "${UNINSTALL_KEY}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegDWORD HKLM "${UNINSTALL_KEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINSTALL_KEY}" "NoRepair" 1

  ${If} $Update == 1 ; xwpad was closed for the update
    Call StartApp
  ${EndIf}
SectionEnd

Section Uninstall
  SetShellVarContext all
  !insertmacro CloseRunning
  restore:
  DetailPrint "Restoring the Wi-Fi driver..."
  nsExec::ExecToLog '"$INSTDIR\xwpad.exe" adapter release'
  Pop $0
  ${If} $0 != 0
    ; Without xwpad.exe, the driver could only be changed by hand.
    MessageBox MB_ABORTRETRYIGNORE|MB_ICONEXCLAMATION "The Wi-Fi driver of the adapter could not be restored. Unplug the adapter, plug it in again and retry.$\r$\n$\r$\nIf you ignore this, xwpad is removed and you have to change the driver in Device Manager." /SD IDABORT IDRETRY restore IDIGNORE remove
    SetErrorLevel 1
    Abort
  ${EndIf}
  remove:
  DeleteRegValue HKCU "Software\Microsoft\Windows\CurrentVersion\Run" "xwpad"
  DeleteRegKey HKCU "Software\xwpad"
  SetShellVarContext current
  RMDir /r "$LOCALAPPDATA\xwpad"
  SetShellVarContext all
  Delete "$SMPROGRAMS\xwpad.lnk"
  Delete "$INSTDIR\xwpad.exe"
  Delete "$INSTDIR\xwpad-app.exe"
  Delete "$INSTDIR\xwpad-dev.exe"
  Delete "$INSTDIR\xwpad-update.exe"
  RMDir /r "$INSTDIR\update" ; the installer of the last update
  Delete "$INSTDIR\libusb-1.0.dll"
  Delete "$INSTDIR\LICENSE"
  Delete "$INSTDIR\THIRD_PARTY.md"
  Delete "$INSTDIR\ViGEmBus-LICENSE.txt"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"
  DeleteRegKey HKLM "${UNINSTALL_KEY}"
  ; The names in %ProgramData%\xwpad and ViGEmBus, which other programs may use, are kept.
SectionEnd
