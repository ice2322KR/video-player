# 간단재생기 (Video Player) 0.2.1

작고 빠른 Windows 동영상·음악 플레이어입니다. C++ Win32 네이티브 앱에 mpv 엔진(libmpv)을 얹어,
MP4·MKV·AVI·MOV·WebM·HEVC 등 동영상과 MP3·M4A·AAC·FLAC·WAV·OGG·OPUS·WMA 음악을 코덱 설치 없이 재생합니다.

## 다운로드

- 학교 사이트: https://sm-teacher.vercel.app/files/VideoPlayer-Setup.exe
- [Releases](../../releases)의 **VideoPlayer-Setup.exe**(설치)와 **VideoPlayer-portable.zip**(무설치)

## 이번 버전

- 0.2.1: 0.2.0 설치 파일의 끝 4바이트(NSIS 무결성 검사값)가 잘못 기록되어 "Installer integrity check has failed"가 나던 문제를 고쳤습니다. 설치 파일을 만든 뒤 이 검사값을 다시 확인합니다.

- 음악 파일 재생. 음악만 있는 파일은 검은 화면 대신 앨범 아트(없으면 기본 그림)와 제목·아티스트·앨범을 보여 줍니다.
- macOS 스타일 창: 왼쪽 위 빨강·노랑·초록 원형 버튼, 둥근 밝은 컨트롤 바, 원형 재생/일시정지 버튼.
- 파일 하나를 열면 같은 폴더의 동영상·음악을 탐색기 이름 순서로 재생목록에 넣습니다. 여러 파일을 한꺼번에 놓으면 이전처럼 첫 파일만 엽니다.
- 상태바는 재생 중 약 1.5초 동안 입력이 없으면 숨고, 마우스를 실제로 움직이거나 키를 누르면 다시 나타납니다. 일시정지, 바에 마우스를 올린 동안, 메뉴·목록이 열린 동안에는 숨지 않습니다.
- **P**: 현재 동영상 프레임만 PNG로 저장합니다. 창 테두리, 제목 표시줄, 컨트롤 바, 검은 여백은 넣지 않습니다. 저장 위치는 `%USERPROFILE%\Pictures\간단재생기 캡처\`, 파일 이름은 `영상이름_HH-MM-SS.mmm.png`이며 같은 이름이 있으면 덮어쓰지 않습니다. 음악 파일에서는 "동영상에서만 캡처할 수 있어요"라고 안내합니다.
- 온라인 업데이트: 시작할 때 백그라운드에서 하루 한 번 `https://sm-teacher.vercel.app/files/VideoPlayer-latest.json`을 확인합니다. 재생을 막지 않고, 오프라인이면 조용히 넘어갑니다. 새 버전이 있으면 "새 버전 vX 있음" 창에서 지금 업데이트하거나 나중에 할 수 있습니다. 설치 파일은 SHA-256을 확인한 뒤 조용히 설치하고 플레이어를 다시 실행합니다. 창 시스템 메뉴(Alt+Space)의 **업데이트 확인**은 하루 제한 없이 바로 확인합니다.

## 단축키

| 키 | 동작 |
|---|---|
| Space | 재생 / 일시정지 (멈춘 위치를 유지) |
| ← / → | 5초 뒤로 / 앞으로 (Ctrl: 30초) |
| ↑ / ↓ | 볼륨 조절 |
| PgUp / PgDn | 이전 / 다음 파일 |
| C / X | 속도 올리기 / 내리기 |
| Z | 속도 1배로 되돌리기 |
| [ / ] | 속도 내리기 / 올리기 |
| P | 현재 동영상 프레임 캡처 |
| M | 음소거 |
| F / 더블클릭 | 전체화면 |
| Ctrl+O | 파일 열기 |
| 우클릭 / L | 파일 목록 열기·닫기 |
| Esc | 목록·패널 닫기, 전체화면 종료, 귀퉁이 크기 복원 |
| 휠 | 볼륨 (Ctrl+휠: 속도) |

귀퉁이 이동은 하단 바의 **귀퉁이** 버튼으로 합니다. 예전에는 `C` 키였습니다.

## 빌드

GitHub Actions가 `main` 푸시마다 자동 빌드합니다.

```bat
cl /O2 /MT /std:c++17 /utf-8 /EHsc src\main.cpp dist\app.res /Fe:dist\VideoPlayer.exe /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib shell32.lib comdlg32.lib opengl32.lib dwmapi.lib shlwapi.lib ole32.lib gdiplus.lib msimg32.lib uuid.lib winhttp.lib bcrypt.lib
```

실행하려면 `libmpv-2.dll`이 exe와 같은 폴더에 있어야 합니다.
