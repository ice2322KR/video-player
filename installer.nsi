Unicode True
!include "MUI2.nsh"

Name "간단재생기 0.2.2"
OutFile "dist\VideoPlayer-Setup.exe"
InstallDir "$PROGRAMFILES64\VideoPlayer"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
BrandingText "간단재생기 v0.2.2 · 상명고 장인균 제작"

!define MUI_ABORTWARNING
!define MUI_ICON "assets\icon.ico"
!define MUI_UNICON "assets\icon.ico"
!define MUI_LICENSEPAGE_TEXT_TOP "아래 안내를 읽어 주세요. 내용에 동의하면 아래 항목에 체크한 뒤 [다음]을 누르세요."
!define MUI_LICENSEPAGE_TEXT_BOTTOM " "
!define MUI_LICENSEPAGE_CHECKBOX
!define MUI_LICENSEPAGE_CHECKBOX_TEXT "동의합니다"
!define MUI_DIRECTORYPAGE_TEXT_TOP "간단재생기를 설치할 폴더를 확인하세요. 기본 설치 경로는 C:\Program Files\VideoPlayer 이며, 원하는 경우 변경할 수 있습니다."

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "consent-ko.txt"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "Korean"

Section "Video Player" SecMain
  SetOutPath "$INSTDIR"
  File "dist\VideoPlayer.exe"
  File "dist\libmpv-2.dll"
  File "/oname=기능안내.png" "docs\feature-guide.png"
  CreateShortcut "$DESKTOP\Video Player.lnk" "$INSTDIR\VideoPlayer.exe"
  CreateDirectory "$SMPROGRAMS\Video Player"
  CreateShortcut "$SMPROGRAMS\Video Player\Video Player.lnk" "$INSTDIR\VideoPlayer.exe"
  CreateShortcut "$SMPROGRAMS\Video Player\제거.lnk" "$INSTDIR\Uninstall.exe"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\VideoPlayer" "DisplayName" "간단재생기"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\VideoPlayer" "UninstallString" "$\"$INSTDIR\Uninstall.exe$\""
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\VideoPlayer" "DisplayVersion" "0.2.2"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\VideoPlayer" "Publisher" "ice2322KR"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\VideoPlayer" "DisplayIcon" "$INSTDIR\VideoPlayer.exe"
  ; 연결 프로그램 등록 (열기 메뉴에 표시)
  WriteRegStr HKCR "VideoPlayer.Video" "" "동영상 파일"
  WriteRegStr HKCR "VideoPlayer.Video\shell\open\command" "" "$\"$INSTDIR\VideoPlayer.exe$\" $\"%1$\""
  WriteRegStr HKCR "Applications\VideoPlayer.exe\shell\open\command" "" "$\"$INSTDIR\VideoPlayer.exe$\" $\"%1$\""
  WriteRegStr HKCR ".mp4\OpenWithProgids" "VideoPlayer.Video" ""
  WriteRegStr HKCR ".mkv\OpenWithProgids" "VideoPlayer.Video" ""
  WriteRegStr HKCR ".avi\OpenWithProgids" "VideoPlayer.Video" ""
  WriteRegStr HKCR ".mov\OpenWithProgids" "VideoPlayer.Video" ""
  WriteRegStr HKCR ".webm\OpenWithProgids" "VideoPlayer.Video" ""
  WriteRegStr HKCR ".wmv\OpenWithProgids" "VideoPlayer.Video" ""
  WriteRegStr HKCR ".mp3\OpenWithProgids" "VideoPlayer.Video" ""
  WriteRegStr HKCR ".m4a\OpenWithProgids" "VideoPlayer.Video" ""
  WriteRegStr HKCR ".aac\OpenWithProgids" "VideoPlayer.Video" ""
  WriteRegStr HKCR ".flac\OpenWithProgids" "VideoPlayer.Video" ""
  WriteRegStr HKCR ".wav\OpenWithProgids" "VideoPlayer.Video" ""
  WriteRegStr HKCR ".ogg\OpenWithProgids" "VideoPlayer.Video" ""
  WriteRegStr HKCR ".opus\OpenWithProgids" "VideoPlayer.Video" ""
  WriteRegStr HKCR ".wma\OpenWithProgids" "VideoPlayer.Video" ""
SectionEnd

Section "Uninstall"
  Delete "$INSTDIR\VideoPlayer.exe"
  Delete "$INSTDIR\libmpv-2.dll"
  Delete "$INSTDIR\Uninstall.exe"
  Delete "$INSTDIR\기능안내.png"
  RMDir "$INSTDIR"
  Delete "$DESKTOP\Video Player.lnk"
  RMDir /r "$SMPROGRAMS\Video Player"
  DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\VideoPlayer"
  DeleteRegKey HKCR "VideoPlayer.Video"
  DeleteRegKey HKCR "Applications\VideoPlayer.exe"
  DeleteRegValue HKCR ".mp4\OpenWithProgids" "VideoPlayer.Video"
  DeleteRegValue HKCR ".mkv\OpenWithProgids" "VideoPlayer.Video"
  DeleteRegValue HKCR ".avi\OpenWithProgids" "VideoPlayer.Video"
  DeleteRegValue HKCR ".mov\OpenWithProgids" "VideoPlayer.Video"
  DeleteRegValue HKCR ".webm\OpenWithProgids" "VideoPlayer.Video"
  DeleteRegValue HKCR ".wmv\OpenWithProgids" "VideoPlayer.Video"
  DeleteRegValue HKCR ".mp3\OpenWithProgids" "VideoPlayer.Video"
  DeleteRegValue HKCR ".m4a\OpenWithProgids" "VideoPlayer.Video"
  DeleteRegValue HKCR ".aac\OpenWithProgids" "VideoPlayer.Video"
  DeleteRegValue HKCR ".flac\OpenWithProgids" "VideoPlayer.Video"
  DeleteRegValue HKCR ".wav\OpenWithProgids" "VideoPlayer.Video"
  DeleteRegValue HKCR ".ogg\OpenWithProgids" "VideoPlayer.Video"
  DeleteRegValue HKCR ".opus\OpenWithProgids" "VideoPlayer.Video"
  DeleteRegValue HKCR ".wma\OpenWithProgids" "VideoPlayer.Video"
SectionEnd
