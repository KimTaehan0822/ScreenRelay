# ScreenRelay

게임 화면을 캡처보드 쪽 디스플레이로 그대로 내보내는 화면 미러링 프로그램입니다. HDR 화면은 SDR로 바꿔서 보냅니다. OBS 프로젝터를 대신해 가볍고 끊김 없이 출력합니다.

## 사용법

1. `ScreenRelay.exe`를 게임컴의 원하는 폴더에 두고 실행합니다. 설치는 필요 없습니다.
2. 처음 실행하면 설정 창이 열립니다. 캡처할 게임 모니터, 내보낼 캡처보드 쪽 디스플레이, 출력 주사율(60Hz 또는 120Hz)을 고르고 **적용**을 누릅니다.
3. 주사율이 바뀌면 15초 안에 **유지**를 누릅니다. 누르지 않으면 이전 주사율로 돌아갑니다.
4. 이후에는 Windows에 로그인할 때 자동으로 실행되고, 저장된 설정으로 바로 화면을 보냅니다.

## 작업 표시줄 FPS 아이콘

작업 표시줄 오른쪽에 숫자 아이콘 2개가 생깁니다.

| 아이콘 | 뜻 |
|---|---|
| 색 배경에 흰 숫자 | 초당 캡처 수 |
| 어두운 배경에 색 숫자 | 초당 출력 수 |

초록은 목표 주사율의 95% 이상, 주황은 그 미만, 빨강 `--`는 연결이 끊긴 상태입니다. 아이콘에 마우스를 올리면 자세한 상태가, 왼쪽 클릭하면 설정 창이, 오른쪽 클릭하면 메뉴가 나옵니다.

Windows 11은 새 아이콘을 숨김 영역(^)에 넣습니다. 늘 보이게 하려면 **설정 → 개인 설정 → 작업 표시줄 → 기타 시스템 트레이 아이콘**에서 `ScreenRelay` 두 개를 켭니다.

## 알아 둘 점

- 관리자 권한이 필요 없습니다.
- 절전, 잠금, 해상도 변경, 캡처보드 연결 끊김 뒤에도 스스로 다시 연결합니다.
- 설정과 기록은 `%APPDATA%\ScreenRelay`에 있습니다. `stats.log`에 1분마다 캡처·출력 속도가 남습니다.
- 게임 모니터와 캡처보드 쪽 디스플레이는 같은 그래픽카드에 연결되어 있어야 합니다.

## 빌드

Visual Studio 2022 Build Tools(C++), Windows SDK, CMake가 필요합니다.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release
```

문서: [설계](docs/superpowers/specs/2026-11-01-hdr-mirror-design.md), [구현 계획](docs/superpowers/plans/2026-11-01-hdr-mirror.md), [시험 결과](docs/superpowers/spike-results.md)
