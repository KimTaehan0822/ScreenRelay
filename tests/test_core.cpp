#undef NDEBUG  // Release 빌드에서도 assert가 동작하게 한다
#include <cassert>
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

int main() {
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
