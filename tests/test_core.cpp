#undef NDEBUG  // Release 빌드에서도 assert가 동작하게 한다
#include <cassert>
#include <cmath>
#include <cstdio>
#include <fstream>

#include "../src/core.h"

namespace fs = std::filesystem;

static fs::path TempDir() {
    auto dir = fs::temp_directory_path() / "ScreenRelay-test";
    fs::create_directories(dir);
    return dir;
}

static fs::path WriteFile(const char* name, const char* text) {
    auto path = TempDir() / name;
    std::ofstream(path, std::ios::binary) << text;
    return path;
}

static void TestModes() {
    assert(FormatMode({2560, 1440, 59}) == L"2560×1440 @ 59.94Hz");  // Windows는 59.94Hz를 59로 보고한다
    assert(FormatMode({2560, 1440, 60}) == L"2560×1440 @ 60Hz");
    assert(FormatMode({1920, 1080, 119}) == L"1920×1080 @ 119.88Hz");

    auto m = NormalizeModes({{1920, 1080, 60}, {2560, 1440, 60}, {2560, 1440, 60}, {2560, 1440, 59}});
    assert(m.size() == 3 && m[0] == (DisplayMode{2560, 1440, 60}) && m[1] == (DisplayMode{2560, 1440, 59}));
    assert(NormalizeModes({}).empty());

    std::vector<DisplayMode> modes{{2560, 1440, 59}, {2560, 1440, 60}, {2560, 1440, 119}, {1920, 1080, 120}};
    assert(PickRefreshMode(modes, 2560, 1440, 60) == (DisplayMode{2560, 1440, 60}));
    assert(PickRefreshMode(modes, 2560, 1440, 120) == (DisplayMode{2560, 1440, 119}));
    assert(!PickRefreshMode(modes, 1920, 1080, 60));  // 그 해상도에 60Hz가 없다
    assert(!PickRefreshMode({}, 2560, 1440, 60));
}

static void TestLetterbox() {
    auto same = ComputeLetterbox(2560, 1440, 2560, 1440);
    assert(same.x == 0 && same.y == 0 && same.w == 2560 && same.h == 1440);
    auto wide = ComputeLetterbox(3440, 1440, 1920, 1080);  // 게임이 해상도를 바꾼 경우
    assert(wide.x == 0 && wide.w == 1920 && wide.y > 0 && wide.y + wide.h <= 1080);
    auto none = ComputeLetterbox(0, 0, 1920, 1080);  // 아직 크기를 모름
    assert(none.w == 0 && none.h == 0);
}

static void TestConfig() {
    Config c{L"\\\\?\\DISPLAY#A", L"\\\\?\\DISPLAY#한글", 120};
    auto path = TempDir() / "config.ini";
    assert(SaveConfig(path, c));
    auto r = LoadConfig(path);
    assert(r && r->sourcePath == c.sourcePath && r->outputPath == c.outputPath && r->refreshHz == 120);

    assert(!LoadConfig(TempDir() / "missing.ini"));
    assert(!LoadConfig(WriteFile("broken.ini", "손상된 내용\n")));
    assert(!LoadConfig(WriteFile("partial.ini", "source=a\n")));  // 값 누락
    assert(!LoadConfig(WriteFile("nan.ini", "source=a\noutput=b\nrefresh=abc\n")));
    assert(!LoadConfig(WriteFile("hz.ini", "source=a\noutput=b\nrefresh=75\n")));  // 60과 120만 허용

    Config hdr{L"a", L"b", 120, 150, true};
    assert(SaveConfig(path, hdr));
    auto saved = LoadConfig(path);
    assert(saved && saved->brightnessPct == 150 && saved->toneMap);
    auto old = LoadConfig(WriteFile("old.ini", "source=a\noutput=b\nrefresh=60\n"));  // 밝기 설정이 없던 예전 파일
    assert(old && old->brightnessPct == 100 && !old->toneMap);
    auto bad = LoadConfig(WriteFile("bad.ini", "source=a\noutput=b\nrefresh=60\nbrightness=7\ntonemap=5\n"));
    assert(bad && bad->brightnessPct == 100 && !bad->toneMap);  // 잘못된 값은 기본값, 설정 전체는 살린다
    auto odd = LoadConfig(WriteFile("odd.ini", "source=a\noutput=b\nrefresh=60\nbrightness=abc\n"));
    assert(odd && odd->brightnessPct == 100);
    auto step = LoadConfig(WriteFile("step.ini", "source=a\noutput=b\nrefresh=60\nbrightness=103\n"));
    assert(step && step->brightnessPct == 100);  // 5% 단위만

    Config gpu{L"a", L"b", 60, 100, false, true};
    assert(SaveConfig(path, gpu));
    auto gpuSaved = LoadConfig(path);
    assert(gpuSaved && gpuSaved->gpuPriority);
    assert(old && !old->gpuPriority);  // 예전 파일은 꺼짐
    auto gpuBad = LoadConfig(WriteFile("gpubad.ini", "source=a\noutput=b\nrefresh=60\ngpupriority=2\n"));
    assert(gpuBad && !gpuBad->gpuPriority);
}

static void TestBrightness() {
    assert(EffectiveWhiteNits(480, 100) == 480 && EffectiveWhiteNits(480, 200) == 240 && EffectiveWhiteNits(480, 50) == 960);
    assert(EffectiveWhiteNits(80, 50) == 160);
    assert(BrightnessText(100, 480) == L"100% (기준 흰색 480니트)");
}

static void TestToneMap() {
    assert(ToneMapMax(0.5f, 2.0f) == 0.5f);                  // 무릎 아래는 그대로
    assert(std::abs(ToneMapMax(2.0f, 2.0f) - 1.0f) < 1e-5f);  // 최대에서 정확히 1
    assert(ToneMapMax(1.5f, 1.0f) == 1.5f);                   // P <= 1이면 곡선 없음
    float prev = 0;
    for (float m = 0; m <= 2.0f; m += 0.01f) {
        const float y = ToneMapMax(m, 2.0f);
        assert(y >= prev && y <= 1.0f + 1e-5f);  // 단조 증가, 1을 넘지 않음
        prev = y;
    }
    assert(std::abs((ToneMapMax(0.7501f, 2.0f) - ToneMapMax(0.75f, 2.0f)) / 0.0001f - 1.0f) < 0.01f);  // 무릎에서 기울기 1
}

static void TestSelection() {
    assert(!IsValidSelection(L"a", L"a"));  // 같으면 자기 화면을 캡처하게 된다
    assert(!IsValidSelection(L"", L"b"));
    assert(IsValidSelection(L"a", L"b"));
    assert(!NeedsReapply({2560, 1440, 60}, {2560, 1440, 60}));
    assert(NeedsReapply({2560, 1440, 120}, {2560, 1440, 60}));
}

static void TestStatusColor() {
    assert(StatusColor(115, 120, true) == IconColor::Green);  // 95% 이상
    assert(StatusColor(113, 120, true) == IconColor::Orange);
    assert(StatusColor(57, 60, true) == IconColor::Green);
    assert(StatusColor(0, 120, false) == IconColor::Red);
}

static void TestAutostartCommand() {
    // 경로에 공백이 있어도 실행되도록 따옴표로 감싼다
    assert(AutostartCommand(L"C:\\Program Files\\hdr mirror.exe") == L"\"C:\\Program Files\\hdr mirror.exe\"");
}

static void TestStatusText() {
    assert(StatusText(109, 120, true) == L"캡처 109 / 출력 120 · 연결됨");
    assert(StatusText(0, 0, false) == L"연결 끊김 · 디스플레이를 기다리는 중");
}

static void TestSdrWhite() {
    // Windows는 1000을 80니트로 보고한다. 값을 못 읽으면(0) 기본 80니트로 본다
    assert(SdrWhiteNits(1000) == 80.f);
    assert(SdrWhiteNits(2500) == 200.f);
    assert(SdrWhiteNits(0) == 80.f);
}

static void TestUpdateCheck() {
    assert(IsNewerVersion("v0.3.0", "0.2.0"));
    assert(IsNewerVersion("v0.2.1", "0.2.0"));
    assert(IsNewerVersion("v1.0", "0.9.9"));    // 빠진 자리는 0
    assert(!IsNewerVersion("v0.2.0", "0.2.0"));
    assert(!IsNewerVersion("v0.1.9", "0.2.0"));
    assert(IsNewerVersion("v0.10.0", "0.9.0"));  // 글자가 아니라 자리별 숫자로 비교 (10 > 9)
    assert(!IsNewerVersion("latest", "0.2.0"));  // 숫자로 시작하지 않으면 무시
    assert(ParseTagName(R"({"url":"x","tag_name":"v0.3.0","name":"ScreenRelay v0.3.0"})") == "v0.3.0");
    assert(ParseTagName(R"({"tag_name": "v1.2.3"})") == "v1.2.3");  // 콜론 뒤 공백
    assert(!ParseTagName(R"({"message":"Not Found"})"));
}

static void TestMpoText() {
    // 겹칠 수 있는 화면이 2개 이상인 디스플레이가 하나라도 있으면 MPO가 켜진 것이다
    assert(MpoText(4, 1, false, std::nullopt) ==
           L"MPO: 켜짐 (겹칠 수 있는 화면 수: 게임 모니터 4, 캡처보드 쪽 1)\n레지스트리: MPO 끄기 없음, 최소 프레임 값 없음");
    assert(MpoText(1, 1, true, 0) ==
           L"MPO: 꺼짐 (겹칠 수 있는 화면 수: 게임 모니터 1, 캡처보드 쪽 1)\n레지스트리: MPO 끄기 있음, 최소 프레임 0");
    // 레지스트리로 껐는데 아직 켜져 있으면 재부팅 전이다
    assert(MpoText(4, 2, true, std::nullopt) ==
           L"MPO: 켜짐 (겹칠 수 있는 화면 수: 게임 모니터 4, 캡처보드 쪽 2)\n레지스트리: MPO 끄기 있음 (재부팅해야 꺼집니다), 최소 프레임 값 없음");
    assert(MpoText(std::nullopt, 1, false, 30) ==
           L"MPO: 알 수 없음 (겹칠 수 있는 화면 수: 게임 모니터 ?, 캡처보드 쪽 1)\n레지스트리: MPO 끄기 없음, 최소 프레임 30");
}

int main() {
    TestMpoText();
    TestUpdateCheck();
    TestBrightness();
    TestToneMap();
    TestSdrWhite();
    TestAutostartCommand();
    TestStatusText();
    TestModes();
    TestLetterbox();
    TestConfig();
    TestSelection();
    TestStatusColor();
    std::puts("test_core ok");
    return 0;
}
