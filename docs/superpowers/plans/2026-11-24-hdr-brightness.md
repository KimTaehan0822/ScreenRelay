# HDR 출력 밝기와 톤 매핑 구현 계획

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 설정 창에 HDR 출력 밝기 슬라이더(퍼센트와 니트 표시)와 하이라이트 톤 매핑 체크박스를 추가한다.

**Architecture:** 계산은 `core`의 순수 함수로 만들고 시험한다. 같은 식을 출력 셰이더에 옮긴다. 설정 창이 값을 바꾸면 `Mirror`의 원자 변수로 렌더 스레드에 넘기고 즉시 `config.ini`에 저장한다.

**Tech Stack:** C++20, Win32 공용 컨트롤(트랙바), D3D11 HLSL, 기존 assert 시험(`tests/test_core.cpp`).

**Spec:** `docs/superpowers/specs/2026-11-24-hdr-brightness-design.md`

## Global Constraints

- 밝기 50%~200%, 5% 단위, 기본 100%. 100%·톤 매핑 끔은 지금 출력과 똑같아야 한다.
- 톤 매핑 무릎 `ks = 0.75`, 최대 밝기를 못 읽으면 1000니트, `P <= 1`이면 곡선 없이 자른다.
- 표시 문구: `100% (기준 흰색 480니트)`, 체크박스 `하이라이트 부드럽게 (톤 매핑)`, 라벨 `HDR 출력 밝기`.
- 게임 모니터 HDR이 꺼져 있으면 두 컨트롤 비활성, 출력 영향 없음.
- 화면에 보이는 글은 모두 한국어. 새 파일 없이 기존 파일만 고친다(문서 제외).

## Review Focus

- 예전 `config.ini`(새 키 없음): 오류 없이 기본값으로 읽혀야 한다 → Task 1 시험.
- `brightness=abc`, `brightness=7`, `tonemap=5`: 기본값으로 대체, 설정 전체가 버려지면 안 된다 → Task 1 시험.
- 주사율 확인(15초) 중 슬라이더 이동: 확인 대상 설정(`g_pendingConfig`)에도 같은 값이 들어가야 유지 뒤 되돌아가지 않는다 → Task 3에서 처리.
- SDR 흰색을 못 읽음(0): 니트 표시가 0이나 무한대가 되면 안 된다 → `SdrWhiteNits(0) == 80` 기존 동작에 기대며 Task 1 시험에 `EffectiveWhiteNits(80, 50) == 160` 추가.
- 게임 모니터 HDR이 꺼짐: 슬라이더를 움직여도 출력이 바뀌지 않아야 한다 → Task 2에서 `hdr == false`면 배율 1, 곡선 없음.

---

### Task 1: 계산 함수와 설정 저장

**Files:**
- Modify: `src/core.h`, `src/core.cpp`
- Test: `tests/test_core.cpp`

**Interfaces:**
- Produces:
  - `struct Config`에 `uint32_t brightnessPct = 100; bool toneMap = false;`
  - `uint32_t EffectiveWhiteNits(float sdrWhiteNits, uint32_t brightnessPct)` — `round(sdrWhiteNits * 100 / brightnessPct)`
  - `std::wstring BrightnessText(uint32_t brightnessPct, uint32_t whiteNits)` — `L"100% (기준 흰색 480니트)"`
  - `float ToneMapMax(float m, float peak)` — 설계의 곡선. `peak <= 1`이거나 `m <= 0.75`면 `min(m, 1)`이 아니라 `m` 그대로 돌려준다(자르기는 셰이더 출력이 한다).

- [ ] **Step 1: 실패하는 시험 쓰기** (`TestBrightness`, `TestToneMap`, `TestConfig`에 추가)

```cpp
assert(EffectiveWhiteNits(480, 100) == 480 && EffectiveWhiteNits(480, 200) == 240 && EffectiveWhiteNits(480, 50) == 960);
assert(EffectiveWhiteNits(80, 50) == 160);
assert(BrightnessText(100, 480) == L"100% (기준 흰색 480니트)");
assert(ToneMapMax(0.5f, 2.0f) == 0.5f);                    // 무릎 아래는 그대로
assert(std::abs(ToneMapMax(2.0f, 2.0f) - 1.0f) < 1e-5f);    // 최대에서 정확히 1
assert(ToneMapMax(1.5f, 1.0f) == 1.5f);                     // P <= 1이면 곡선 없음
float prev = 0; for (float m = 0; m <= 2.0f; m += 0.01f) { float y = ToneMapMax(m, 2.0f); assert(y >= prev && y <= 1.0f + 1e-5f); prev = y; }
assert(std::abs((ToneMapMax(0.7501f, 2.0f) - ToneMapMax(0.75f, 2.0f)) / 0.0001f - 1.0f) < 0.01f);  // 무릎에서 기울기 1
// 설정: 새 키 저장·읽기, 옛 파일, 잘못된 값
Config c{L"a", L"b", 120, 150, true}; SaveConfig(path, c); auto r = LoadConfig(path);
assert(r && r->brightnessPct == 150 && r->toneMap);
auto old = LoadConfig(WriteFile("old.ini", "source=a\noutput=b\nrefresh=60\n"));
assert(old && old->brightnessPct == 100 && !old->toneMap);
auto bad = LoadConfig(WriteFile("bad.ini", "source=a\noutput=b\nrefresh=60\nbrightness=7\ntonemap=5\n"));
assert(bad && bad->brightnessPct == 100 && !bad->toneMap);
auto odd = LoadConfig(WriteFile("odd.ini", "source=a\noutput=b\nrefresh=60\nbrightness=abc\n"));
assert(odd && odd->brightnessPct == 100);
```

- [ ] **Step 2: 빌드해서 실패 확인** — `cmake --build build --config Release --target test_core` → 링크 오류(함수 없음)

- [ ] **Step 3: 구현** — `LoadConfig`는 `brightness`가 50~200이고 5의 배수일 때만, `tonemap`은 `0`/`1`일 때만 받는다. `SaveConfig`는 `brightness=`, `tonemap=` 두 줄을 더 쓴다. `ToneMapMax`는 설계의 식(`ks = 0.75`, `t`, `a`, `y`)을 그대로 쓴다.

- [ ] **Step 4: 시험 통과 확인** — `ctest --test-dir build -C Release` → `100% tests passed`

- [ ] **Step 5: 커밋** — `feat: brightness and tone-map settings in core`

### Task 2: 출력 셰이더와 Mirror

**Files:**
- Modify: `src/mirror.h`, `src/mirror.cpp`

**Interfaces:**
- Consumes: Task 1의 `ToneMapMax` 식(셰이더에 같은 식으로 옮긴다).
- Produces: `void Mirror::SetBrightness(uint32_t pct)`, `void Mirror::SetToneMap(bool on)` (원자 변수, 어느 스레드에서든 호출 가능).

- [ ] **Step 1: 구현**
  - `Impl`에 `std::atomic<uint32_t> brightnessPct{100}; std::atomic<bool> toneMap{false}; float maxNits = 1000;`
  - `Start`에서 원본 출력의 `IDXGIOutput6::GetDesc1().MaxLuminance`를 읽어 `maxNits`에 넣는다(실패하거나 0이면 1000). 로그 `started ...` 줄에 `maxNits=%.0f`를 더한다.
  - 상수 버퍼를 `float scale, peak, toneMap, pad`(16바이트)로 바꾼다. `hdr`이면 `scale = 80 / sdrWhite × pct / 100`, `peak = maxNits × scale / 80`, 아니면 `scale = 1`, `toneMap = 0`.
  - 셰이더: `c = sample.rgb * scale; if (toneMap > 0.5 && peak > 1) { m = max(c.r, max(c.g, c.b)); if (m > 0.75) c *= ToneMapMax(m, peak) / m; }`. `ToneMapMax`는 HLSL 함수로 Task 1과 같은 식.
  - 이 파일들은 시험 대상이 아니라 Task 1의 시험이 식을 지킨다.
- [ ] **Step 2: 확인** — 전체 빌드 성공, `ctest` 통과, 셰이더를 `fxc /T ps_5_0 /E PsMain`으로 따로 컴파일해서 오류 없음.
- [ ] **Step 3: 커밋** — `feat: HDR output brightness and highlight tone mapping in the shader`

### Task 3: 설정 창

**Files:**
- Modify: `src/main.cpp`, `CMakeLists.txt`(트랙바용 `comctl32` 링크가 없으면 추가)

**Interfaces:**
- Consumes: Task 1 `Config::brightnessPct/toneMap`, `EffectiveWhiteNits`, `BrightnessText`; Task 2 `SetBrightness`, `SetToneMap`.

- [ ] **Step 1: 구현**
  - 새 ID: `ID_LABEL_BRIGHT = 212`, `ID_BRIGHT = 213`(트랙바, 범위 10~40 = 5% 단위), `ID_BRIGHT_TEXT = 214`, `ID_TONEMAP = 215`.
  - 배치: 주사율 줄 아래에 라벨 `HDR 출력 밝기`, 트랙바(폭 넓게)와 오른쪽에 `BrightnessText`, 그 아래 체크박스 `하이라이트 부드럽게 (톤 매핑)`.
  - 니트 표시는 지금 고른 게임 모니터(`ID_SOURCE`)의 `sdrWhiteNits`로 계산. 게임 모니터를 바꾸거나 HDR이 꺼져 있으면 두 컨트롤 비활성(`EnableWindow`).
  - `WM_HSCROLL`(트랙바)과 체크박스 클릭: `g_mirror`에 즉시 전달, `g_config`가 있으면 값을 고쳐 `SaveConfig`. 주사율 확인 중이면 `g_pendingConfig`에도 같은 값을 넣는다. 저장 실패 시 기존 저장 실패 문구를 상태 줄에 쓴다.
  - `ApplySettings`가 `g_pendingConfig`를 만들 때 지금 컨트롤 값(밝기, 톤 매핑)을 함께 넣는다.
  - 프로그램 시작과 `Mirror::Start` 뒤에 저장된 값으로 `SetBrightness`/`SetToneMap`을 부른다.
- [ ] **Step 2: 확인** — 빌드·시험 통과. 이 PC에서 설정 창을 열어 새 컨트롤 배치와 HDR 아님 상태의 비활성을 스크린샷으로 확인(화면 캡처만, 출력 창은 띄우지 않는다: 설정이 없으면 미러가 시작되지 않는다). 확인 뒤 프로그램 종료.
- [ ] **Step 3: 커밋** — `feat: HDR brightness slider and tone-map checkbox in settings`

### Task 4: 문서

**Files:**
- Modify: `README.md`, `README.en.md`, `README.ja.md`, `docs/manual/manual.{ko,en,ja}.html`, PDF 3개

- [ ] **Step 1:** README 3개의 HDR 항목과 사용법 2단계 목록, 영어·일본어의 화면 글자 표에 `HDR 출력 밝기`, `하이라이트 부드럽게 (톤 매핑)`을 추가. 설명서 3개의 2단계 표와 "HDR 화면이 너무 어둡거나 밝을 때" 절에 같은 내용(퍼센트·니트 뜻, 즉시 반영, 톤 매핑의 대가)을 추가.
- [ ] **Step 2:** Edge로 PDF 3개를 다시 만들고, 바뀐 페이지를 그림으로 열어 확인. 일본어판 Noto Sans KR에 없는 글자 목록 확인.
- [ ] **Step 3: 커밋** — `docs: describe HDR brightness and tone mapping`
