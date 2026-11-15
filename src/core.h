// 하드웨어 없이 테스트할 수 있는 로직: 모드 고르기, 화면 맞춤, 설정 파일, 상태 색.
#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

struct DisplayMode {
    uint32_t width = 0, height = 0, dmFrequency = 0;  // dmFrequency는 Windows 값 그대로 (59 = 59.94Hz)
    bool operator==(const DisplayMode&) const = default;
};

std::vector<DisplayMode> NormalizeModes(std::vector<DisplayMode> modes);
std::wstring FormatMode(const DisplayMode& mode);
// 같은 해상도에서 targetHz(또는 targetHz-1, 예: 59.94)를 고른다. 정확히 같은 값을 우선한다
std::optional<DisplayMode> PickRefreshMode(const std::vector<DisplayMode>& modes, uint32_t width, uint32_t height, uint32_t targetHz);

struct RectF {
    float x = 0, y = 0, w = 0, h = 0;
};
RectF ComputeLetterbox(uint32_t srcW, uint32_t srcH, uint32_t dstW, uint32_t dstH);

// DISPLAYCONFIG_SDR_WHITE_LEVEL 값을 니트로 바꾼다 (Windows "SDR 콘텐츠 밝기")
float SdrWhiteNits(unsigned long level);

struct Config {
    std::wstring sourcePath, outputPath;
    uint32_t refreshHz = 0;  // 60 또는 120
};
std::optional<Config> LoadConfig(const std::filesystem::path& path);
bool SaveConfig(const std::filesystem::path& path, const Config& config);
bool IsValidSelection(const std::wstring& sourcePath, const std::wstring& outputPath);
bool NeedsReapply(const DisplayMode& saved, const DisplayMode& current);

enum class IconColor { Green, Orange, Red };
IconColor StatusColor(uint32_t fps, uint32_t targetHz, bool connected);
std::wstring StatusText(uint32_t captureFps, uint32_t outputFps, bool connected);
std::wstring AutostartCommand(const std::wstring& exePath);
