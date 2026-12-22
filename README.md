# Video Player

작고 빠른 Windows 동영상 플레이어입니다. C++ Win32 네이티브 앱에 mpv 엔진(libmpv)을 얹어,
MP4·MKV·AVI·MOV·WebM·HEVC 등 거의 모든 동영상을 코덱 설치 없이 재생합니다.

## 다운로드

[Releases](../../releases)에서 받으세요.

- **VideoPlayer-Setup.exe** — 설치 버전 (바로가기·연결 프로그램 등록 포함)
- **VideoPlayer-portable.zip** — 무설치 버전 (압축 풀고 `VideoPlayer.exe` 실행, `libmpv-2.dll`은 같은 폴더에 두세요)

## 기능

- 모든 형식 재생, 하드웨어 가속(`hwdec=auto-safe`)
- **명암 조절**: 밝기·대비·감마 슬라이더 (하단 바의 "명암" 버튼)
- **속도 조절**: 0.25~3.0배 (하단 바의 속도 표시 클릭, `[` `]` 키, Ctrl+휠)
- **귀퉁이 이동**: "귀퉁이" 버튼을 누르면 창이 모니터 1/4 크기(가로·세로 각 1/2)로 줄면서
  좌상 → 우상 → 우하 → 좌하 순으로 이동합니다 (단축키 `C`)
- **상태바 자동 숨김**: 마우스를 움직이면 나타나고 약 2.5초 후 사라집니다 (커서도 함께 숨김)
- **우클릭 파일 목록**: 마우스 오른쪽 버튼을 누르면 현재 파일이 있는 폴더의 동영상 목록이
  나타나고, 클릭하면 바로 재생합니다 (재생 중이 아닐 때는 `D:\downloads` 목록, 단축키 `L`)
- 파일 열기(Ctrl+O, 기본 폴더 `D:\downloads`), 드래그&드롭, 같은 폴더 이전/다음 파일,
  끝나면 다음 파일 자동 재생
- 탐색 바, 볼륨/음소거, 전체화면

## 단축키

| 키 | 동작 |
|---|---|
| Space | 재생 / 일시정지 |
| ← / → | 5초 뒤로 / 앞으로 (Ctrl: 30초) |
| ↑ / ↓ | 볼륨 조절 |
| M | 음소거 |
| [ / ] | 속도 내리기 / 올리기 |
| C | 귀퉁이로 이동 (순환) |
| F / 더블클릭 | 전체화면 |
| PgUp / PgDn | 이전 / 다음 파일 |
| Ctrl+O | 파일 열기 (기본 폴더 D:\\downloads) |
| 우클릭 / L | 파일 목록 열기·닫기 |
| Esc | 패널 닫기 / 전체화면 해제 |
| 휠 | 볼륨 (Ctrl+휠: 속도) |

## 빌드

GitHub Actions가 `main` 푸시마다 자동 빌드합니다 (`.github/workflows/build.yml`).
CI에서 libmpv(shinchiro 빌드)를 받아 MSVC로 컴파일하고 NSIS 설치 파일을 만듭니다.
libmpv DLL은 레포에 포함하지 않습니다.

로컬 빌드(Visual Studio 필요):

```bat
cl /O2 /std:c++17 /utf-8 /EHsc src\main.cpp /Fe:VideoPlayer.exe /link /SUBSYSTEM:WINDOWS
```

실행하려면 `libmpv-2.dll`이 exe와 같은 폴더에 있어야 합니다.
