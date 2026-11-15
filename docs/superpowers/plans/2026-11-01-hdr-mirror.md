# hdr-mirror 구현 계획

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 게임컴의 HDR 화면을 SDR로 변환해 캡처보드 쪽 디스플레이로 항상 내보내는, OBS 프로젝터 대체용 단일 실행 파일을 만든다.

**Architecture:** 시험 프로그램으로 캡처 API와 색감, 전체 화면 동작을 먼저 확인하고, 통과하면 본 프로그램을 만든다. 본 프로그램은 순수 로직(`core`), 윈도우 디스플레이 API(`displays`), 캡처·출력(`mirror`), 화면과 수명 관리(`picker`, `main`)로 나눈다.

**Tech Stack:** C++20, MSVC, CMake, Direct3D 11, DXGI, Windows Graphics Capture(C++/WinRT), Win32. 외부 라이브러리 없음.

**Spec:** `docs/superpowers/specs/2026-11-01-hdr-mirror-design.md`

## 시험 이후 변경 (2026-11-16, 아래 작업보다 우선)

설계 0장을 따른다. 1단계(Task 0, Task 1, 게이트)는 끝났다. 2단계 작업은 다음처럼 바뀐다.

- **Task 2:** `DisplayMode`, `NormalizeModes`, `FormatMode`는 그대로 둔다. 추가: `std::optional<DisplayMode> PickRefreshMode(const std::vector<DisplayMode>& modes, uint32_t width, uint32_t height, uint32_t targetHz)` — 같은 해상도에서 `dmFrequency`가 `targetHz` 또는 `targetHz - 1`(59.94/119.88)인 모드를 고르고, 정확히 같은 값을 우선한다. 테스트: `{2560,1440,60}`과 `{2560,1440,59}`가 있으면 60을, `{2560,1440,119}`만 있으면 119를, 해당 해상도에 없으면 `nullopt`. `Config`의 `mode`는 `uint32_t refreshHz`(60 또는 120)로 바꾼다. `LoadConfig`는 60과 120 외의 값을 거부한다.
- **Task 3:** `EnumerateModes`는 `PickRefreshMode`의 입력으로만 쓴다.
- **Task 4:** WGC 경로만 옮긴다. 세션 생성 후 `MinUpdateInterval(TimeSpan{10'000'000 / 출력Hz - 5'000})`을 설정하고, 출력 디스플레이의 주사율이 바뀌면(`WM_DISPLAYCHANGE`) 다시 설정한다. GPU 우선순위 코드는 옮기지 않는다. `missed` 계산은 설계 0장대로 고친다.
- **Task 6:** "선택 창"을 **설정 창**으로 바꾼다. 콤보 상자 3개 대신: 게임 모니터 콤보, 캡처보드 쪽 콤보, 주사율 라디오 버튼 2개(60Hz/120Hz, 해당 모드가 없으면 비활성), 자동 실행 체크 상자, 상태 줄, 적용·닫기 버튼. 상태 줄은 1초마다 갱신한다(`캡처 109 / 출력 120 · 연결됨`). 트레이 툴팁에도 같은 상태를 쓴다. 화면 작업이므로 구현 전에 frontend-design 스킬을 따른다.
- **Task 6 추가 [사용자 결정]:** 작업 표시줄에서 캡처·출력 FPS를 바로 볼 수 있어야 한다. 트레이 아이콘을 2개 둔다(캡처, 출력). 각 아이콘에 1초마다 현재 초당 프레임 숫자를 그려 넣는다(`GetSystemMetrics(SM_CXSMICON)` 크기, 굵은 글꼴). 목표 주사율의 95% 이상이면 초록, 미만이면 주황, 캡처가 끊기면 빨강 `--`. 툴팁은 `캡처 109 / 출력 120 · 연결됨`. 메뉴는 두 아이콘 어디서 우클릭해도 같다. 순수 함수 `IconColor StatusColor(uint32_t fps, uint32_t targetHz, bool connected)`를 Task 2의 `core`에 두고 테스트한다(`(115,120,true)`→초록, `(113,120,true)`→주황, `(0,120,false)`→빨강, `(57,60,true)`→초록). 아이콘이 작업 표시줄 숨김 영역에 들어가면 사용자가 Windows 설정에서 "항상 표시"로 고정해야 한다는 점을 README에 적는다.
- **Task 7:** 최종 비교는 60Hz와 120Hz 두 조건에서 한다.

## Global Constraints

- Windows 11 25H2 게임컴에서 실행한다. 관리자 권한을 요구하지 않는다.
- 정적 런타임(`/MT`)으로 빌드한 실행 파일 하나로 배포한다. 외부 라이브러리와 설치 프로그램은 쓰지 않는다.
- DPI 인식 수준은 Per-Monitor V2로 매니페스트에 선언한다.
- 게임에 코드를 주입하지 않는다.
- 출력 창은 포커스를 가져가지 않고, 클릭을 받아서 버리며, Alt+Tab에 나타나지 않는다.
- 설정과 로그는 `%APPDATA%\hdr-mirror\`에 저장한다.
- 사용자에게 보이는 문구는 한국어로 쓴다.
- 빌드는 송출컴, 실행 확인은 게임컴에서 한다. 게임컴 확인은 사용자가 수행하고 결과를 알려 준다. 사용자 확인이 없으면 해당 항목을 완료로 표시하지 않는다.

## Review Focus

1. 부팅 시 저장된 출력 디스플레이가 없음(송출컴 꺼짐): 오류 창이나 선택 창 없이 대기하다가 나타나면 시작한다. → Task 5
2. 설정 파일이 손상되었거나 일부 값이 없음: 충돌 없이 선택 창을 다시 띄운다. → Task 2
3. 캡처 모니터와 출력 디스플레이를 같게 고름: 확인 버튼을 막는다. 같으면 자기 화면을 캡처하게 된다. → Task 2, Task 6
4. 게임이 해상도를 바꿔 캡처 크기가 달라짐: 비율을 유지해 계속 출력한다. → Task 4
5. 저장된 모드를 적용할 수 없음(`ChangeDisplaySettingsEx` 실패): 재시도를 반복하지 않고 현재 모드로 계속 출력하며 로그에 남긴다. → Task 5

---

## 1단계: 시험과 판정

### Task 0: 빌드 환경과 저장소

**Files:**
- Create: `.gitignore`, `CMakeLists.txt`, `README.md`

- [ ] **Step 1: 사용자에게 설치 승인을 받는다.** 대상은 Visual Studio 2022 Build Tools(수 GB), Windows 11 SDK, CMake, FFmpeg이다. FFmpeg은 드랍 측정에만 쓴다.

- [ ] **Step 2: 승인된 도구를 설치한다**

```powershell
winget install --id Microsoft.VisualStudio.2022.BuildTools --override "--passive --wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
winget install --id Kitware.CMake
winget install --id Gyan.FFmpeg
```

Expected: 새 터미널에서 `cmake --version`, `ffmpeg -version`이 출력되고, 개발자 환경에서 `cl`이 실행된다. `--includeRecommended`에 Windows 11 SDK가 없으면 해당 SDK 구성 요소를 추가한다.

- [ ] **Step 3: `git init`을 실행하고 `.gitignore`(`build/`), 정적 런타임을 지정한 최소 `CMakeLists.txt`, 빌드 방법을 적은 `README.md`를 만든다.**

- [ ] **Step 4: 커밋한다**

```bash
git add .gitignore CMakeLists.txt README.md docs
git commit -m "chore: add project skeleton, design and plan"
```

### Task 1: 시험 프로그램

**Files:**
- Create: `spike/spike.cpp`, `spike/spike.manifest`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Produces: 실행 형식 `spike.exe --capture wgc|dda --source <n> --output <n>`. 인자가 없으면 번호가 붙은 디스플레이 목록을 출력한다. Task 4는 이 코드에서 채택된 API 부분만 옮긴다.

이 프로그램은 버리는 코드다. 테스트, 복구, 설정 저장, 선택 창을 넣지 않는다.

- [ ] **Step 1: 디스플레이 목록과 출력 창을 구현한다.** 전역 제약의 창 스타일(`WS_POPUP`, `WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE`, `WM_MOUSEACTIVATE`에 `MA_NOACTIVATE` 반환)을 쓴다.

- [ ] **Step 2: 출력 스레드를 구현한다.** 플립 방식, 대기 가능 스왑체인, `SetMaximumFrameLatency(1)`, `THREAD_PRIORITY_HIGHEST`를 쓴다. 대기 객체가 신호되면 최신 프레임을 비율 유지로 그리고 `Present(1, 0)`을 호출한다.

- [ ] **Step 3: WGC 캡처를 구현한다.** `DirectXPixelFormat::B8G8R8A8UIntNormalized`로 요청하고, `IsCursorCaptureEnabled(true)`, `GraphicsCaptureAccess::RequestAccessAsync(Borderless)` 후 `IsBorderRequired(false)`를 쓴다.

- [ ] **Step 4: DDA 캡처를 구현한다.** `IDXGIOutput1::DuplicateOutput`을 쓴다. 시험 단계에서는 커서를 그리지 않는다.

- [ ] **Step 5: 1초마다 콘솔과 `spike.log`에 기록한다.** 형식은 `captured=<n> presented=<n> missed=<n>`이다. `missed`는 `GetFrameStatistics`의 `PresentRefreshCount` 증가량에서 `PresentCount` 증가량을 뺀 값이다.

- [ ] **Step 6: 빌드한다**

Run: `cmake -S . -B build -G "Visual Studio 17 2022" -A x64; cmake --build build --config Release --target spike`
Expected: `build\Release\spike.exe` 생성, 오류 없음.

- [ ] **Step 7: 커밋한다**

```bash
git add spike CMakeLists.txt
git commit -m "feat: add capture spike with WGC and DDA paths"
```

### Task 2-게이트: 게임컴 판정 (사용자 수행)

코드를 쓰지 않는다. 판정이 끝날 때까지 2단계를 시작하지 않는다.

- [ ] **Step 1: 기준 측정.** 지금의 OBS 프로젝터 구성으로, 매 프레임 움직이는 화면(testufo.com 등)을 게임 모니터에 띄우고 송출컴 OBS에서 60초 녹화한다. 같은 장면의 색감 스크린샷을 함께 저장한다. 게임컴 작업 관리자의 OBS CPU와 메모리도 적어 둔다.

- [ ] **Step 2: 시험 측정.** `spike.exe`를 WGC, DDA로 각각 실행해 Step 1을 반복한다.

- [ ] **Step 3: 드랍을 숫자로 비교한다.** 녹화 파일마다 송출컴에서 실행한다. 같은 방법을 양쪽에 쓰므로 OBS 프로젝터와 직접 비교할 수 있다.

Run: `ffmpeg -i <녹화파일> -vf mpdecimate -f null - 2>&1 | Select-String "frame=" | Select-Object -Last 1`
Expected: 출력 프레임 수가 전체 프레임 수에 가까울수록 겹친 프레임이 적다.

- [ ] **Step 4: 게임별로 확인한다.** 테두리 없는 창, DirectX 11 전체 화면, DirectX 12 전체 화면 게임에서 다음을 표로 기록한다: 화면이 나오는지, 게임 포커스 유지, 평균 FPS와 1% Low, 안티치트 경고 여부.

- [ ] **Step 5: 판정한다.**

| 결과 | 다음 행동 |
|---|---|
| 한 API가 모든 항목을 통과 | 그 API를 채택하고 2단계로 간다 |
| 색감만 차이가 큼 | 설계의 대체 방식(FP16 + 셰이더)을 Task 4에 추가하고 2단계로 간다 |
| 전체 화면이 일부 게임에서 안 나옴 | **멈추고 사용자와 다시 결정한다** |
| 드랍이 OBS와 같거나 많음 | **멈추고 원인을 조사한다.** 먼저 송출컴 OBS FPS와 출력 주사율이 일치하는지 본다 |

- [ ] **Step 6: 판정 결과를 `docs/superpowers/spike-results.md`에 쓰고 커밋한다**

```bash
git add docs/superpowers/spike-results.md
git commit -m "docs: record spike results and capture API decision"
```

## 2단계: 본 프로그램

### Task 2: 순수 로직

**Files:**
- Create: `src/core.h`, `src/core.cpp`, `tests/test_core.cpp`
- Modify: `CMakeLists.txt` (`core` 라이브러리, `test_core` 대상, `enable_testing`)

**Interfaces:**
- Produces:
  - `struct DisplayMode { uint32_t width, height, dmFrequency; };` (`==` 지원)
  - `std::vector<DisplayMode> NormalizeModes(std::vector<DisplayMode>)`: 중복 제거, 해상도와 주사율 내림차순
  - `std::wstring FormatMode(const DisplayMode&)`
  - `struct RectF { float x, y, w, h; };`, `RectF ComputeLetterbox(uint32_t srcW, uint32_t srcH, uint32_t dstW, uint32_t dstH)`
  - `struct Config { std::wstring sourcePath, outputPath; DisplayMode mode; };`
  - `std::optional<Config> LoadConfig(const std::filesystem::path&)`, `bool SaveConfig(const std::filesystem::path&, const Config&)`
  - `bool IsValidSelection(const std::wstring& sourcePath, const std::wstring& outputPath)`
  - `bool NeedsReapply(const DisplayMode& saved, const DisplayMode& current)`

- [ ] **Step 1: 실패하는 테스트를 작성한다**

```cpp
// 윈도우는 59.94Hz를 정수 59로 보고한다
assert(FormatMode({2560,1440,59}) == L"2560×1440 @ 59.94Hz");
assert(FormatMode({2560,1440,60}) == L"2560×1440 @ 60Hz");
assert(FormatMode({1920,1080,119}) == L"1920×1080 @ 119.88Hz");

auto m = NormalizeModes({{1920,1080,60},{2560,1440,60},{2560,1440,60},{2560,1440,59}});
assert(m.size() == 3 && m[0] == DisplayMode{2560,1440,60} && m[1] == DisplayMode{2560,1440,59});
assert(NormalizeModes({}).empty());

auto same = ComputeLetterbox(2560,1440,2560,1440);
assert(same.x == 0 && same.y == 0 && same.w == 2560 && same.h == 1440);
auto wide = ComputeLetterbox(3440,1440,1920,1080); // 게임 해상도 변경
assert(wide.x == 0 && wide.w == 1920 && wide.y > 0 && wide.y + wide.h <= 1080);
auto none = ComputeLetterbox(0,0,1920,1080);       // 크기를 아직 모름
assert(none.w == 0 && none.h == 0);

Config c{L"\\\\?\\DISPLAY#A", L"\\\\?\\DISPLAY#한글", {2560,1440,60}};
assert(SaveConfig(tmp, c));
auto r = LoadConfig(tmp);
assert(r && r->sourcePath == c.sourcePath && r->outputPath == c.outputPath && r->mode == c.mode);

assert(!LoadConfig(missingPath));
assert(!LoadConfig(writeFile(L"손상된 내용\n")));
assert(!LoadConfig(writeFile(L"source=a\n")));              // 값 누락
assert(!LoadConfig(writeFile(L"width=abc\n")));             // 숫자 아님

assert(!IsValidSelection(L"a", L"a"));
assert(!IsValidSelection(L"", L"b"));
assert(IsValidSelection(L"a", L"b"));

assert(!NeedsReapply({2560,1440,60},{2560,1440,60}));
assert(NeedsReapply({2560,1440,60},{1920,1080,60}));
```

`tmp`, `missingPath`, `writeFile`은 테스트 파일의 임시 폴더 도우미로 만든다. `NDEBUG`에서도 검사하도록 `#undef NDEBUG`를 파일 맨 위에 둔다.

- [ ] **Step 2: 실패를 확인한다**

Run: `cmake --build build --config Release --target test_core`
Expected: 함수 미정의로 빌드 실패.

- [ ] **Step 3: `src/core.cpp`를 구현한다.** 소수 주사율은 59, 119, 143, 239 → 정수 + 1을 1.001로 나눈 값으로 표시한다. 설정은 UTF-8 `key=value` 텍스트로, 임시 파일에 쓴 뒤 `MoveFileExW(MOVEFILE_REPLACE_EXISTING)`로 교체한다. 전원이 끊겨도 파일이 깨지지 않게 하기 위해서다.

- [ ] **Step 4: 통과를 확인한다**

Run: `ctest --test-dir build -C Release --output-on-failure`
Expected: `100% tests passed`

- [ ] **Step 5: 커밋한다**

```bash
git add src/core.h src/core.cpp tests CMakeLists.txt
git commit -m "feat: add mode, letterbox and config logic"
```

### Task 3: 디스플레이 API

**Files:**
- Create: `src/displays.h`, `src/displays.cpp`, `src/main.cpp`, `src/app.manifest`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Consumes: `DisplayMode`, `NormalizeModes`, `FormatMode`
- Produces:
  - `struct DisplayInfo { std::wstring devicePath, gdiName, friendlyName; RECT rect; bool hdrOn; };`
  - `std::vector<DisplayInfo> EnumerateDisplays()`: `QueryDisplayConfig`, `DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME`의 `monitorDevicePath`, `GET_ADVANCED_COLOR_INFO` 사용
  - `std::optional<DisplayInfo> FindDisplay(const std::wstring& devicePath)`
  - `std::vector<DisplayMode> EnumerateModes(const std::wstring& gdiName)`: `EnumDisplaySettingsExW`, 32비트만
  - `std::optional<DisplayMode> CurrentMode(const std::wstring& gdiName)`
  - `bool ApplyMode(const std::wstring& gdiName, const DisplayMode&)`: `ChangeDisplaySettingsExW(CDS_UPDATEREGISTRY)`

- [ ] **Step 1: 위 함수를 구현하고, `main.cpp`에 `--list-displays` 옵션을 넣어 디스플레이와 모드를 출력한다.**

- [ ] **Step 2: 빌드한다**

Run: `cmake --build build --config Release --target hdr-mirror`
Expected: 오류 없음.

- [ ] **Step 3: 게임컴에서 확인한다 (사용자).** `hdr-mirror.exe --list-displays`를 재부팅 전후로 실행한다.
Expected: 두 디스플레이의 `devicePath`가 재부팅 전후로 같고, 게임 모니터가 `hdrOn=1`이며, GC575에 1440p 60Hz가 나온다.

- [ ] **Step 4: 커밋한다**

```bash
git add src CMakeLists.txt
git commit -m "feat: enumerate displays, modes and HDR state"
```

### Task 4: 미러 엔진

**Files:**
- Create: `src/mirror.h`, `src/mirror.cpp`
- Modify: `src/main.cpp`, `CMakeLists.txt`

**Interfaces:**
- Consumes: `DisplayInfo`, `ComputeLetterbox`, 시험 프로그램의 채택 API 코드
- Produces:
  - `class Mirror { public: enum class Status { Running, Lost }; bool Start(const DisplayInfo& source, const DisplayInfo& output); void Stop(); Status GetStatus() const; };`

- [ ] **Step 1: 시험 프로그램에서 채택한 캡처 경로와 출력 스레드를 옮긴다.** 탈락한 API는 옮기지 않는다. DDA가 채택되면 `DXGI_OUTDUPL_POINTER_*`로 커서 합성을 추가한다.

- [ ] **Step 2: 프레임 크기가 바뀌면 `ComputeLetterbox`로 뷰포트를 다시 계산한다.** WGC라면 프레임 풀도 다시 만든다. 크기가 같으면 스케일링 없이 복사한다.

- [ ] **Step 3: 캡처나 장치 오류를 `Status::Lost`로 알린다.** `DXGI_ERROR_ACCESS_LOST`, `DXGI_ERROR_DEVICE_REMOVED`, `DXGI_ERROR_DEVICE_RESET`, WGC `Closed` 이벤트가 대상이다. 예외로 프로세스를 끝내지 않는다. 캡처만 끊긴 동안 출력 창은 마지막 프레임을 유지한다.

- [ ] **Step 4: 60초마다 `%APPDATA%\hdr-mirror\stats.log`에 한 줄을 추가한다.** 형식은 `captured=<n> presented=<n> missed=<n>`이다. 1MB를 넘으면 시작할 때 비운다.

- [ ] **Step 5: `--source <path> --output <path>`로 임시 실행해 게임컴에서 확인한다 (사용자).**
Expected: 게임 중 해상도를 바꿔도 비율이 유지된 채 계속 나오고, 출력 창을 클릭해도 게임이 포커스를 잃지 않는다.

- [ ] **Step 6: 커밋한다**

```bash
git add src CMakeLists.txt
git commit -m "feat: add mirror engine with paced output and stats log"
```

### Task 5: 항상 실행과 자동 복구

**Files:**
- Modify: `src/main.cpp`

**Interfaces:**
- Consumes: `LoadConfig`, `FindDisplay`, `CurrentMode`, `NeedsReapply`, `ApplyMode`, `Mirror`
- Produces: 숨은 메시지 창과 `void RecoverTick()`. `SetTimer` 2000ms와 아래 이벤트에서 호출한다.

- [ ] **Step 1: `Local\hdr-mirror-single` 뮤텍스로 중복 실행을 막는다.**

- [ ] **Step 2: `RecoverTick`을 구현한다.** 설정이 없으면 아무것도 하지 않는다. 디스플레이를 찾지 못하면 조용히 대기한다. 모드가 다르면 `ApplyMode`를 호출하되, 같은 대상에 실패하면 디스플레이가 바뀔 때까지 재시도하지 않고 `stats.log`에 한 번만 남긴다. 미러가 멈췄거나 `Lost`이면 `Stop` 후 `Start`한다.

- [ ] **Step 3: 복구 이벤트를 연결한다.** `WM_DISPLAYCHANGE`, `WM_POWERBROADCAST`의 `PBT_APMRESUMEAUTOMATIC`, `WTSRegisterSessionNotification`의 `WTS_SESSION_UNLOCK`이다.

- [ ] **Step 4: 게임컴에서 확인한다 (사용자).**
Expected: 다음 각각의 뒤에 프로그램을 다시 켜지 않아도 화면이 돌아온다.
  - 절전 복귀
  - 잠금 후 해제
  - UAC 창
  - 전체 화면 전환
  - 캡처보드 케이블 분리 후 재연결
  - 송출컴 끈 상태로 게임컴 부팅 후 송출컴 켜기
  - 그래픽 드라이버 재설정(`Win+Ctrl+Shift+B`)

- [ ] **Step 5: 커밋한다**

```bash
git add src/main.cpp
git commit -m "feat: reconnect automatically after display and capture loss"
```

### Task 6: 선택 창, 트레이, 자동 실행

**Files:**
- Create: `src/picker.h`, `src/picker.cpp`, `src/autostart.h`, `src/autostart.cpp`, `src/app.rc`
- Modify: `src/main.cpp`, `CMakeLists.txt`, `tests/test_core.cpp`

**Interfaces:**
- Consumes: `EnumerateDisplays`, `EnumerateModes`, `FormatMode`, `IsValidSelection`, `ApplyMode`, `SaveConfig`
- Produces:
  - `std::optional<Config> ShowPicker(HWND owner, const std::optional<Config>& current)`
  - `bool IsAutostartEnabled()`, `bool SetAutostart(bool enable)`: `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`의 `hdr-mirror` 값에 따옴표로 감싼 실행 파일 경로를 쓴다
  - `std::wstring AutostartCommand(const std::wstring& exePath)`

- [ ] **Step 1: 실패하는 테스트를 추가한다.** 경로에 공백이 있어도 실행되도록 고정한다. 함수는 실제 레지스트리와 분리한다.

```cpp
assert(AutostartCommand(L"C:\\Program Files\\hdr mirror.exe") == L"\"C:\\Program Files\\hdr mirror.exe\"");
```

- [ ] **Step 2: 실패를 확인한다**

Run: `cmake --build build --config Release --target test_core`
Expected: 함수 미정의로 빌드 실패.

- [ ] **Step 3: 자동 실행과 `AutostartCommand`를 구현하고 테스트를 통과시킨다**

Run: `ctest --test-dir build -C Release --output-on-failure`
Expected: `100% tests passed`

- [ ] **Step 4: 선택 창을 구현한다.** Win32 대화상자에 콤보 상자 3개(캡처할 모니터, 출력할 디스플레이, 해상도·주사율)를 둔다. 기본 선택 모드는 두지 않으며, 모드를 고르기 전과 `IsValidSelection`이 거짓일 때는 확인 버튼을 끈다. 출력 디스플레이의 `hdrOn`이면 "이 디스플레이는 Windows HDR이 켜져 있습니다. 끄고 사용하는 것을 권장합니다." 문구를 표시한다. 모드 목록이 비면 "사용할 수 있는 모드가 없습니다."를 표시한다.

- [ ] **Step 5: 적용과 15초 되돌리기를 구현한다.** 이전 모드를 기억하고 `ApplyMode`를 호출한 뒤, 캡처 모니터에 "이 설정을 유지할까요? 15초 후 되돌립니다."와 남은 시간을 표시한다. 확인을 눌러야만 `SaveConfig`한다. 시간이 지나거나 취소하면 이전 모드를 다시 적용한다. 되돌리는 동안 `RecoverTick`의 재적용은 잠시 멈춘다.

- [ ] **Step 6: 트레이를 구현한다.** `Shell_NotifyIcon`, 메뉴는 "설정 변경", "자동 실행"(체크 표시), "종료"이다. 첫 설정을 저장한 뒤 자동 실행을 켠다. 설정이 없거나 `LoadConfig`가 실패하면 시작할 때 선택 창을 띄운다. 탐색기 재시작 후 아이콘이 돌아오도록 `TaskbarCreated`를 처리한다.

- [ ] **Step 7: 게임컴에서 확인한다 (사용자).**
Expected:
  - 첫 실행에 선택 창이 뜨고 기본 선택이 없다.
  - 같은 디스플레이를 고르면 확인할 수 없다.
  - 확인 후 재부팅하면 묻지 않고 같은 값으로 나온다.
  - 트레이에서 값을 바꾸고 15초 방치하면 되돌아간다.
  - 설정 파일을 망가뜨리고 켜면 선택 창이 뜬다.

- [ ] **Step 8: 커밋한다**

```bash
git add src tests CMakeLists.txt
git commit -m "feat: add mode picker, tray menu and autostart"
```

### Task 7: 최종 비교

**Files:**
- Modify: `README.md`, `docs/superpowers/spike-results.md`

- [ ] **Step 1: 깨끗하게 다시 빌드하고 테스트한다**

Run: `Remove-Item -Recurse build; cmake -S . -B build -G "Visual Studio 17 2022" -A x64; cmake --build build --config Release; ctest --test-dir build -C Release --output-on-failure`
Expected: 빌드 성공, `100% tests passed`, 실행 파일을 다른 PC에 복사해도 추가 설치 없이 실행된다.

- [ ] **Step 2: 설계 3장의 성공 기준을 Task 2-게이트와 같은 방법으로 측정한다 (사용자).** OBS 프로젝터 기준값과 나란히 기록한다. `stats.log`의 `missed`도 함께 본다.
Expected: 모든 성공 기준을 만족한다. 만족하지 못한 항목은 완료로 표시하지 않고 사용자에게 보고한다.

- [ ] **Step 3: `README.md`에 사용법과 제약을 쓰고 커밋한다**

```bash
git add README.md docs/superpowers/spike-results.md
git commit -m "docs: add usage and final comparison"
```
