#include "core.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

std::vector<DisplayMode> NormalizeModes(std::vector<DisplayMode> modes) {
    auto key = [](const DisplayMode& m) { return std::tuple(m.width, m.height, m.dmFrequency); };
    std::sort(modes.begin(), modes.end(), [&](const auto& a, const auto& b) { return key(a) > key(b); });
    modes.erase(std::unique(modes.begin(), modes.end()), modes.end());
    return modes;
}

std::wstring FormatMode(const DisplayMode& mode) {
    wchar_t text[64];
    const uint32_t next = mode.dmFrequency + 1;
    // Windows는 NTSC 계열 주사율(60/1.001 등)을 내림한 정수로 보고한다
    if (next == 24 || next == 30 || next == 60 || next == 120 || next == 144 || next == 240)
        swprintf_s(text, L"%u×%u @ %.2fHz", mode.width, mode.height, next / 1.001);
    else
        swprintf_s(text, L"%u×%u @ %uHz", mode.width, mode.height, mode.dmFrequency);
    return text;
}

std::optional<DisplayMode> PickRefreshMode(const std::vector<DisplayMode>& modes, uint32_t width, uint32_t height, uint32_t targetHz) {
    for (uint32_t hz : {targetHz, targetHz - 1}) {
        for (const auto& m : modes)
            if (m.width == width && m.height == height && m.dmFrequency == hz) return m;
    }
    return std::nullopt;
}

RectF ComputeLetterbox(uint32_t srcW, uint32_t srcH, uint32_t dstW, uint32_t dstH) {
    if (!srcW || !srcH || !dstW || !dstH) return {};
    RectF r;
    // 넓은 쪽을 정확히 맞춰 소수점 오차로 1픽셀 틈이 생기지 않게 한다
    if (static_cast<uint64_t>(srcW) * dstH >= static_cast<uint64_t>(srcH) * dstW) {
        r.w = static_cast<float>(dstW);
        r.h = static_cast<float>(srcH) * dstW / srcW;
    } else {
        r.h = static_cast<float>(dstH);
        r.w = static_cast<float>(srcW) * dstH / srcH;
    }
    r.x = (dstW - r.w) / 2;
    r.y = (dstH - r.h) / 2;
    return r;
}

static std::string ToUtf8(const std::wstring& text) {
    int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), out.data(), size, nullptr, nullptr);
    return out;
}

static std::wstring FromUtf8(const std::string& text) {
    int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(size, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), out.data(), size);
    return out;
}

std::optional<Config> LoadConfig(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return std::nullopt;
    Config config;
    bool hasRefresh = false;
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq), value = line.substr(eq + 1);
        if (key == "source") config.sourcePath = FromUtf8(value);
        else if (key == "output") config.outputPath = FromUtf8(value);
        else if (key == "refresh") {
            auto [end, ec] = std::from_chars(value.data(), value.data() + value.size(), config.refreshHz);
            hasRefresh = ec == std::errc() && end == value.data() + value.size();
        } else if (key == "brightness") {
            // 밝기와 톤 매핑은 나중에 생긴 설정이라, 없거나 이상하면 기본값을 쓰고 나머지 설정은 살린다
            uint32_t pct = 0;
            auto [end, ec] = std::from_chars(value.data(), value.data() + value.size(), pct);
            if (ec == std::errc() && end == value.data() + value.size() && pct >= 50 && pct <= 200 && pct % 5 == 0) config.brightnessPct = pct;
        } else if (key == "tonemap") {
            if (value == "0" || value == "1") config.toneMap = value == "1";
        } else if (key == "gpupriority") {
            if (value == "0" || value == "1") config.gpuPriority = value == "1";
        }
    }
    if (config.sourcePath.empty() || config.outputPath.empty() || !hasRefresh) return std::nullopt;
    if (config.refreshHz != 60 && config.refreshHz != 120) return std::nullopt;
    return config;
}

bool SaveConfig(const std::filesystem::path& path, const Config& config) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    auto temp = path;
    temp += L".tmp";
    {
        std::ofstream file(temp, std::ios::binary | std::ios::trunc);
        file << "source=" << ToUtf8(config.sourcePath) << "\noutput=" << ToUtf8(config.outputPath) << "\nrefresh=" << config.refreshHz << "\nbrightness=" << config.brightnessPct
             << "\ntonemap=" << (config.toneMap ? 1 : 0) << "\ngpupriority=" << (config.gpuPriority ? 1 : 0) << "\n";
        if (!file.flush()) return false;
    }
    // 임시 파일을 통째로 바꿔서, 쓰는 도중 전원이 꺼져도 설정 파일이 깨지지 않게 한다
    return MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

bool IsValidSelection(const std::wstring& sourcePath, const std::wstring& outputPath) {
    return !sourcePath.empty() && !outputPath.empty() && sourcePath != outputPath;
}

bool NeedsReapply(const DisplayMode& saved, const DisplayMode& current) {
    return !(saved == current);
}

std::wstring StatusText(uint32_t captureFps, uint32_t outputFps, bool connected) {
    if (!connected) return L"연결 끊김 · 디스플레이를 기다리는 중";
    return L"캡처 " + std::to_wstring(captureFps) + L" / 출력 " + std::to_wstring(outputFps) + L" · 연결됨";
}

std::wstring AutostartCommand(const std::wstring& exePath) {
    return L"\"" + exePath + L"\"";
}

IconColor StatusColor(uint32_t fps, uint32_t targetHz, bool connected) {
    if (!connected) return IconColor::Red;
    return fps * 100 >= targetHz * 95 ? IconColor::Green : IconColor::Orange;
}

float SdrWhiteNits(unsigned long level) { return level ? level * 80.f / 1000.f : 80.f; }

uint32_t EffectiveWhiteNits(float sdrWhiteNits, uint32_t brightnessPct) {
    return static_cast<uint32_t>(std::lround(sdrWhiteNits * 100.0 / brightnessPct));
}

std::wstring BrightnessText(uint32_t brightnessPct, uint32_t whiteNits) {
    return std::to_wstring(brightnessPct) + L"% (기준 흰색 " + std::to_wstring(whiteNits) + L"니트)";
}

float ToneMapMax(float m, float peak) {
    constexpr float ks = 0.75f;  // 무릎: 여기까지는 원본 그대로 둔다
    if (peak <= 1.0f || m <= ks) return m;
    const float t = (std::min(m, peak) - ks) / (peak - ks);
    const float a = (peak - ks) / (1.0f - ks);  // 무릎에서 기울기 1로 이어지게 하는 값
    return ks + (1.0f - ks) * t * a / (1.0f + (a - 1.0f) * t);
}

// "v1.2.3+build"의 앞 세 숫자. 숫자로 시작하지 않으면 비어 있다
static std::optional<std::array<int, 3>> VersionParts(std::string_view version) {
    if (!version.empty() && (version[0] == 'v' || version[0] == 'V')) version.remove_prefix(1);
    std::array<int, 3> parts{};
    for (int i = 0; i < 3 && !version.empty(); ++i) {
        int value = 0;
        auto [end, ec] = std::from_chars(version.data(), version.data() + version.size(), value);
        if (ec != std::errc()) {
            if (i == 0) return std::nullopt;
            break;
        }
        parts[i] = value;
        version.remove_prefix(end - version.data());
        if (version.empty() || version[0] != '.') break;
        version.remove_prefix(1);
    }
    return parts;
}

bool IsNewerVersion(std::string_view latestTag, std::string_view current) {
    auto a = VersionParts(latestTag), b = VersionParts(current);
    return a && b && *a > *b;
}

std::optional<std::string> ParseTagName(std::string_view json) {
    // shortcut: 작은 문자열 검색으로 꺼낸다. 깃허브 응답에서 tag_name은 한 번만, 이스케이프 없이 나온다
    auto key = json.find("\"tag_name\"");
    if (key == std::string_view::npos) return std::nullopt;
    auto start = json.find('"', json.find(':', key) + 1);
    if (start == std::string_view::npos) return std::nullopt;
    auto end = json.find('"', start + 1);
    if (end == std::string_view::npos || end == start + 1) return std::nullopt;
    return std::string(json.substr(start + 1, end - start - 1));
}

std::wstring MpoText(std::optional<uint32_t> sourcePlanes, std::optional<uint32_t> outputPlanes, bool regDisabled,
                     std::optional<uint32_t> minFps) {
    auto count = [](std::optional<uint32_t> p) { return p ? std::to_wstring(*p) : std::wstring(L"?"); };
    const bool on = (sourcePlanes && *sourcePlanes > 1) || (outputPlanes && *outputPlanes > 1);
    const wchar_t* state = on ? L"켜짐" : (sourcePlanes || outputPlanes) ? L"꺼짐" : L"알 수 없음";
    if (!on && !sourcePlanes) state = L"알 수 없음";  // 게임 모니터 값을 모르면 꺼졌다고 단정하지 않는다
    return std::wstring(L"MPO: ") + state + L" (겹칠 수 있는 화면 수: 게임 모니터 " + count(sourcePlanes) + L", 캡처보드 쪽 " +
           count(outputPlanes) + L")\n레지스트리: MPO 끄기 " + (regDisabled ? (on ? L"있음 (재부팅해야 꺼집니다)" : L"있음") : L"없음") +
           L", 최소 프레임 " + (minFps ? std::to_wstring(*minFps) : std::wstring(L"값 없음"));
}
