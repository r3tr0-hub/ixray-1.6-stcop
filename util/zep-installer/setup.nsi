Unicode true
RequestExecutionLevel user
!include "MUI2.nsh"
!include "nsDialogs.nsh"
!include "LogicLib.nsh"
!include "x64.nsh"
Name "IX-Ray SDK CoP x64 · ZEP"
OutFile "IXRay_SDK_ZEP_Setup_x64.exe"
InstallDir "$LOCALAPPDATA\IX-Ray\SDK-ZEP"
BrandingText "IX-Ray SDK · ZEP"
SetCompressor lzma
ShowInstDetails show
Var Project
Var Field
Var Browser
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "terms.txt"
!define MUI_PAGE_CUSTOMFUNCTION_LEAVE CheckDestination
!insertmacro MUI_PAGE_DIRECTORY
Page custom ProjectPage ProjectLeave
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_LANGUAGE "Russian"

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "Для этой сборки нужна 64-разрядная Windows."
    Abort
  ${EndIf}
  StrCpy $Project ""
  IfFileExists "D:\ixray\sdk-develop\fs.ltx" 0 +2
    StrCpy $Project "D:\ixray\sdk-develop"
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
    MessageBox MB_OK|MB_ICONEXCLAMATION "Выбери пустую папку для установки. Рабочую папку Затона можно указать на следующем шаге." /SD IDOK
    Abort
  Continue:
    FindNext $0 $1
    Goto Next
  Close:
    FindClose $0
  Empty:
FunctionEnd

Function ProjectPage
  !insertmacro MUI_HEADER_TEXT "Данные проекта" "Укажи рабочий SDK, в котором уже открывается твоя локация."
  nsDialogs::Create 1018
  Pop $0
  ${If} $0 == error
    Abort
  ${EndIf}
  ${NSD_CreateLabel} 0 0 100% 32u "Выбери папку с fs.ltx. Новые редакторы и компилятор будут запускаться с данными этой папки. Установщик запишет свои файлы в отдельный каталог."
  Pop $0
  ${NSD_CreateDirRequest} 0 43u 77% 13u "$Project"
  Pop $Field
  ${NSD_CreateBrowseButton} 79% 42u 21% 15u "Обзор…"
  Pop $Browser
  ${NSD_OnClick} $Browser Browse
  ${NSD_CreateLabel} 0 76u 100% 36u "Для новой установки поле можно оставить пустым. Тогда ярлыки используют папку новой поставки. Для работы со сценой понадобятся распакованные ресурсы CoP и исходные объекты проекта."
  Pop $0
  nsDialogs::Show
FunctionEnd

Function Browse
  Pop $0
  nsDialogs::SelectFolderDialog "Рабочая папка SDK с fs.ltx" "$Project"
  Pop $0
  StrCmp $0 error Done
  ${NSD_SetText} $Field "$0"
  Done:
FunctionEnd

Function ProjectLeave
  ${NSD_GetText} $Field $Project
  StrCmp $Project "" Ok
  IfFileExists "$Project\fs.ltx" Ok
  MessageBox MB_ICONEXCLAMATION "В выбранной папке не найден fs.ltx."
  Abort
  Ok:
FunctionEnd

Section
  ; The custom page is skipped for silent installation.
  Call CheckDestination
  SetOutPath "$INSTDIR"
  ClearErrors
  File /r "payload\*"
  IfErrors FilesFailed
  StrCmp $Project "" 0 +2
    StrCpy $Project "$INSTDIR"
  ClearErrors
  SetShellVarContext current
  CreateDirectory "$SMPROGRAMS\IX-Ray SDK ZEP"
  SetOutPath "$Project"
  CreateShortcut "$SMPROGRAMS\IX-Ray SDK ZEP\Level Editor.lnk" "$INSTDIR\bin\LevelEditor.exe"
  CreateShortcut "$SMPROGRAMS\IX-Ray SDK ZEP\Level Editor - замеры расстановки.lnk" "$INSTDIR\bin\LevelEditor.exe" "-le_add_timings"
  CreateShortcut "$SMPROGRAMS\IX-Ray SDK ZEP\Level Builder.lnk" "$INSTDIR\utilities\bin\xrLevelBuilder.exe" "-fsltx fs.ltx"
  CreateShortcut "$INSTDIR\Level Editor.lnk" "$INSTDIR\bin\LevelEditor.exe"
  CreateShortcut "$INSTDIR\Level Builder.lnk" "$INSTDIR\utilities\bin\xrLevelBuilder.exe" "-fsltx fs.ltx"
  IfErrors LinksFailed
  SetOutPath "$INSTDIR"
  Goto Finish
  FilesFailed:
    SetErrorLevel 1
    Abort "Не удалось записать файлы комплекта."
  LinksFailed:
    SetErrorLevel 2
    Abort "Файлы распакованы, но создать ярлыки не удалось."
  Finish:
SectionEnd
