# hdr-mirror

게임컴의 HDR 화면을 SDR로 바꿔 캡처보드 쪽 디스플레이로 내보내는, OBS 프로젝터 대체 프로그램입니다. 현재 시험 단계입니다.

## 빌드

Visual Studio 2022 Build Tools(C++), Windows SDK, CMake가 필요합니다.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

문서: [설계](docs/superpowers/specs/2026-11-01-hdr-mirror-design.md), [구현 계획](docs/superpowers/plans/2026-11-01-hdr-mirror.md)
