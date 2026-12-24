Unicode True
!include "MUI2.nsh"
!include "FileFunc.nsh"
!ifndef STUDIO_VERSION
  !error "Pass the packaged Studio wheel version as -DSTUDIO_VERSION"
!endif
Name "KerfKite Studio"
; -DFOR_CHECKS makes a Setup for the automated checks, which run on Windows Server: no check of the edition of Windows.
!ifdef FOR_CHECKS
  OutFile "KerfKite-Setup-for-checks.exe"
!else
  OutFile "KerfKite-Windows-x64-Setup.exe"
!endif
; RemoveLibraries, RemoveStep and RemoveEditor, the files build.py put in this Setup.
!if /FileExists "installed.nsh"
  !include "installed.nsh"
!endif
InstallDir "$LOCALAPPDATA\Programs\KerfKite Studio"
RequestExecutionLevel user
Icon "app.ico"
!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN "$INSTDIR\KerfKite.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Open KerfKite Studio"
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "payload\LICENSE"
; Start always gets KerfKite Studio; the desktop icon is the user's choice, ticked to begin with.
!define MUI_COMPONENTSPAGE_SMALLDESC
!define MUI_PAGE_HEADER_TEXT "Choose where KerfKite Studio appears"
!define MUI_PAGE_HEADER_SUBTEXT "It is always added to the Start menu. Untick the desktop shortcut if you do not want one."
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
; Run the exact eligibility check used by the installed launcher before touching the
; installation directory, shortcuts, registry, or an existing installation.
Function .onInit
!ifndef FOR_CHECKS
  ClearErrors
  InitPluginsDir
  IfErrors unsupported
  StrCmp $PLUGINSDIR "" unsupported
  File /oname=$PLUGINSDIR\KerfKitePlatform.exe "payload\KerfKite.exe"
  IfErrors unsupported
  ExecWait '"$PLUGINSDIR\KerfKitePlatform.exe" --check-windows' $0
  IfErrors unsupported
  StrCmp $0 0 accepted
  unsupported:
    IfSilent done
    MessageBox MB_OK|MB_ICONSTOP "KerfKite Studio requires a native x64 client edition of Windows 10 or Windows 11. Setup could not confirm this computer meets that requirement."
  done:
    SetErrorLevel 1150
    Quit
  accepted:
    ${GetParameters} $1
    ClearErrors
    ${GetOptions} "$1" "/CHECKPLATFORM" $2
    IfErrors continue
    SetErrorLevel 0
    Quit
  continue:
!endif
FunctionEnd
; Windows keeps the files of a running program: replacing some and not others would leave a broken installation. Nothing
; has been changed when this stops (32 is ERROR_SHARING_VIOLATION).
!macro StopWhileRunning un
Function ${un}StopWhileRunning
  again:
  ; Every program of an installation: an assistant keeps kerfkite-mcp.exe running without a window.
  Push "kerfkite-step.exe"
  Push "kerfkite-cam.exe"
  Push "kerfkite-web.exe"
  Push "kerfkite-mcp.exe"
  Push "kerfkite-pendant-tls.exe"
  Push "kerfkite-desktop.exe"
  Push "kerfkite-studio.exe"
  Push "KerfKiteNative.exe"
  Push "KerfKite.exe"
  StrCpy $1 9
  StrCpy $2 0
  next:
  Pop $0
  IfFileExists "$INSTDIR\$0" 0 free
  ClearErrors
  FileOpen $3 "$INSTDIR\$0" a
  IfErrors 0 close
  StrCpy $2 1
  Goto free
  close:
  FileClose $3
  free:
  IntOp $1 $1 - 1
  StrCmp $1 0 0 next
  StrCmp $2 0 done
  MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "KerfKite is running. Let its job finish, save your work and quit it, and close an assistant that uses KerfKite, then choose Retry." /SD IDCANCEL IDRETRY again
  SetErrorLevel 32
  Quit
  done:
FunctionEnd
!macroend
!insertmacro StopWhileRunning ""
!insertmacro StopWhileRunning "un."

Section "KerfKite Studio and its Start menu shortcut" SecStudio
  SectionIn RO
  Call StopWhileRunning
  SetOutPath "$INSTDIR"
  ; An installation of a release that set up a private Python runtime: its wheel and locked requirements go.
  Delete "$INSTDIR\kerfkite_studio-*.whl"
  Delete "$INSTDIR\requirements.lock"
  Delete "$INSTDIR\step.lock"
  File /r "payload\*"
  File "app.ico"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  CreateShortcut "$SMPROGRAMS\KerfKite Studio.lnk" "$INSTDIR\KerfKite.exe" "" "$INSTDIR\app.ico"
  ; A reinstall without the desktop shortcut removes the one an earlier install made.
  Delete "$DESKTOP\KerfKite Studio.lnk"
  Delete "$DESKTOP\KerfKite Desktop.lnk"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\KerfKiteStudio" "DisplayName" "KerfKite Studio"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\KerfKiteStudio" "DisplayVersion" "${STUDIO_VERSION}"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\KerfKiteStudio" "DisplayIcon" "$INSTDIR\app.ico"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\KerfKiteStudio" "UninstallString" '"$INSTDIR\Uninstall.exe"'
SectionEnd
; KerfKite Desktop, the native editor, with its Qt libraries as separate files (LGPL 3), a component of its own. A
; reinstall without it removes it. It is offered for a project under Open with; .json itself stays as it was.
!define EDITOR_KEY "Software\Classes\Applications\kerfkite-desktop.exe"
!if /FileExists "desktop\kerfkite-desktop.exe"
Section "KerfKite Desktop (native editor)" SecEditor
  ; Another version's Qt goes first: two in one folder do not work.
  Delete "$INSTDIR\Qt6*.dll"
  RMDir /r "$INSTDIR\plugins"
  SetOutPath "$INSTDIR"
  File /r "desktop\*"
  CreateShortcut "$SMPROGRAMS\KerfKite Desktop.lnk" "$INSTDIR\kerfkite-desktop.exe"
  WriteRegStr HKCU "${EDITOR_KEY}" "FriendlyAppName" "KerfKite Desktop"
  WriteRegStr HKCU "${EDITOR_KEY}\SupportedTypes" ".json" ""
  WriteRegStr HKCU "${EDITOR_KEY}\shell\open\command" "" '"$INSTDIR\kerfkite-desktop.exe" "%1"'
SectionEnd
!endif
Section "Desktop shortcut" SecDesktop
  CreateShortcut "$DESKTOP\KerfKite Studio.lnk" "$INSTDIR\KerfKite.exe" "" "$INSTDIR\app.ico"
!if /FileExists "desktop\kerfkite-desktop.exe"
  SectionGetFlags ${SecEditor} $0
  IntOp $0 $0 & ${SF_SELECTED}
  StrCmp $0 ${SF_SELECTED} 0 +2
  CreateShortcut "$DESKTOP\KerfKite Desktop.lnk" "$INSTDIR\kerfkite-desktop.exe"
!endif
SectionEnd
!macro ForgetEditor
!ifmacrodef RemoveEditor
  !insertmacro RemoveEditor
!endif
  Delete "$SMPROGRAMS\KerfKite Desktop.lnk"
  Delete "$DESKTOP\KerfKite Desktop.lnk"
  DeleteRegKey HKCU "${EDITOR_KEY}"
!macroend
!if /FileExists "desktop\kerfkite-desktop.exe"
Section "-Remove KerfKite Desktop when not chosen"
  SectionGetFlags ${SecEditor} $0
  IntOp $0 $0 & ${SF_SELECTED}
  StrCmp $0 ${SF_SELECTED} keep
  !insertmacro ForgetEditor
  keep:
SectionEnd
!endif
; STEP exchange is the Open CASCADE add-on and its libraries (LGPL 2.1), a component of its own. A reinstall without
; it removes it.
!if /FileExists "step\kerfkite-step.exe"
Section "STEP import and export (Open CASCADE)" SecStep
  SetOutPath "$INSTDIR"
  File /r "step\*"
SectionEnd
Section "-Remove STEP when not chosen"
  SectionGetFlags ${SecStep} $0
  IntOp $0 $0 & ${SF_SELECTED}
  StrCmp $0 ${SF_SELECTED} keep
!ifmacrodef RemoveStep
  !insertmacro RemoveStep
!endif
  Delete "$INSTDIR\kerfkite-step.exe"
  Delete "$INSTDIR\TK*.dll"
  RMDir /r "$INSTDIR\open-cascade"
  keep:
SectionEnd
!endif
!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SecStudio} "The workshop for your account, with KerfKite Studio in the Start menu."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecDesktop} "A KerfKite Studio icon on your desktop. Double-click it to start the workshop."
!if /FileExists "desktop\kerfkite-desktop.exe"
  !insertmacro MUI_DESCRIPTION_TEXT ${SecEditor} "The editor as a program of its own, without a browser. It uses Qt (LGPL 3), kept as separate files."
!endif
!if /FileExists "step\kerfkite-step.exe"
  !insertmacro MUI_DESCRIPTION_TEXT ${SecStep} "Read and write STEP files of parts and surfaces, with Open CASCADE Technology (LGPL 2.1), kept as separate files."
!endif
!insertmacro MUI_FUNCTION_DESCRIPTION_END
Section "Uninstall"
  Call un.StopWhileRunning
  !insertmacro ForgetEditor
!ifmacrodef RemoveLibraries
  !insertmacro RemoveLibraries
!endif
!ifmacrodef RemoveStep
  !insertmacro RemoveStep
!endif
  Delete "$SMPROGRAMS\KerfKite Studio.lnk"
  Delete "$DESKTOP\KerfKite Studio.lnk"
  Delete "$INSTDIR\KerfKite.exe"
  Delete "$INSTDIR\KerfKiteNative.exe"
  Delete "$INSTDIR\Microsoft.Web.WebView2.Core.dll"
  Delete "$INSTDIR\Microsoft.Web.WebView2.WinForms.dll"
  Delete "$INSTDIR\WebView2Loader.dll"
  Delete "$INSTDIR\WebView2-LICENSE.txt"
  Delete "$INSTDIR\WebView2-NOTICE.txt"
  Delete "$INSTDIR\app.ico"
  Delete "$INSTDIR\requirements.lock"
  Delete "$INSTDIR\step.lock"
  Delete "$INSTDIR\kerfkite_studio-*.whl"
  Delete "$INSTDIR\kerfkite-studio.exe"
  Delete "$INSTDIR\kerfkite-web.exe"
  Delete "$INSTDIR\kerfkite-mcp.exe"
  Delete "$INSTDIR\kerfkite-pendant-tls.exe"
  Delete "$INSTDIR\kerfkite-cam.exe"
  Delete "$INSTDIR\builtin_templates.kkart"
  Delete "$INSTDIR\kerfkite-step.exe"
  Delete "$INSTDIR\TK*.dll"
  RMDir /r "$INSTDIR\static"
  RMDir /r "$INSTDIR\open-cascade"
  Delete "$INSTDIR\LICENSE"
  RMDir /r "$INSTDIR\runtime-notices"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\KerfKiteStudio"
SectionEnd
