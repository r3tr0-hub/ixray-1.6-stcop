Unicode true
RequestExecutionLevel user
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "x64.nsh"
Name "IX-Ray SDK CoP x64 · ZEP"
OutFile "IXRay_SDK_ZEP_Setup_x64.exe"
InstallDir "$LOCALAPPDATA\IX-Ray\SDK-ZEP-Standalone"
BrandingText "IX-Ray SDK · ZEP"
SetCompressor lzma
ShowInstDetails show
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "terms.txt"
!define MUI_PAGE_CUSTOMFUNCTION_LEAVE CheckDestination
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_LANGUAGE "Russian"

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "Для этой сборки нужна 64-разрядная Windows."
    Abort
  ${EndIf}
FunctionEnd

Function CheckDestination
  ; Prevent overwriting any SDK, user-built binaries, or project resources.
  FindFirst $0 $1 "$INSTDIR\*"
  StrCmp $0 "" Empty
  Next:
    StrCmp $1 "" Close
    StrCmp $1 "." Continue
    StrCmp $1 ".." Continue
    FindClose $0
    MessageBox MB_OK|MB_ICONEXCLAMATION "Выбери пустую папку для установки SDK." /SD IDOK
    Abort
  Continue:
    FindNext $0 $1
    Goto Next
  Close:
    FindClose $0
  Empty:
FunctionEnd

Section
  ; Silent installs also need the destination check.
  Call CheckDestination
  SetOutPath "$INSTDIR"
  ClearErrors
  File /r "payload\*"
  IfErrors FilesFailed
  CreateDirectory "$INSTDIR\rawdata\levels"
  CreateDirectory "$INSTDIR\gamedata\levels"
  IfErrors FilesFailed
  ClearErrors
  SetShellVarContext current
  CreateDirectory "$SMPROGRAMS\IX-Ray SDK ZEP Standalone"
  ; CreateShortcut records the current output path as the working directory.
  SetOutPath "$INSTDIR"
  CreateShortcut "$SMPROGRAMS\IX-Ray SDK ZEP Standalone\Level Editor.lnk" "$INSTDIR\bin\LevelEditor.exe"
  CreateShortcut "$SMPROGRAMS\IX-Ray SDK ZEP Standalone\Level Editor - Placement Timings.lnk" "$INSTDIR\bin\LevelEditor.exe" "-le_add_timings"
  CreateShortcut "$SMPROGRAMS\IX-Ray SDK ZEP Standalone\Level Builder.lnk" "$INSTDIR\utilities\bin\xrLevelBuilder.exe" "-fsltx fs.ltx"
  CreateShortcut "$INSTDIR\Level Editor.lnk" "$INSTDIR\bin\LevelEditor.exe"
  CreateShortcut "$INSTDIR\Level Builder.lnk" "$INSTDIR\utilities\bin\xrLevelBuilder.exe" "-fsltx fs.ltx"
  IfErrors LinksFailed
  Goto Finish
  FilesFailed:
    SetErrorLevel 1
    Abort "Не удалось записать файлы комплекта."
  LinksFailed:
    SetErrorLevel 2
    Abort "Файлы распакованы, но создать ярлыки не удалось."
  Finish:
SectionEnd
