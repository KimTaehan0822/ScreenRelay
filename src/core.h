// 하드웨어 없이 테스트할 수 있는 로직: 모드 고르기, 화면 맞춤, 설정 파일, 상태 색.
#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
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
// 밝기 %를 적용했을 때 출력의 흰색이 되는 HDR 니트
uint32_t EffectiveWhiteNits(float sdrWhiteNits, uint32_t brightnessPct);
std::wstring BrightnessText(uint32_t brightnessPct, uint32_t whiteNits);  // "100% (기준 흰색 480니트)"
// 톤 매핑 곡선. m = max(r,g,b) (1.0 = 출력 흰색), peak = 원본 최대 밝기(같은 단위). 0.75까지는 그대로, peak에서 1.0
float ToneMapMax(float m, float peak);

// 새 버전 알림: "v1.2.3" 같은 깃허브 태그가 지금 버전보다 새 것인지 (앞 세 자리, 빠진 자리는 0)
bool IsNewerVersion(std::string_view latestTag, std::string_view current);
// 깃허브 releases/latest 응답에서 tag_name 값을 꺼낸다
std::optional<std::string> ParseTagName(std::string_view json);

// 설정 창의 MPO 상태 두 줄. planes = 디스플레이가 동시에 겹칠 수 있는 화면 수(dxdiag의 MPO MaxPlanes), 모르면 nullopt
// regDisabled = DisableOverlays=1, minFps = Dwm의 OverlayMinFPS 값 (없으면 nullopt)
std::wstring MpoText(std::optional<uint32_t> sourcePlanes, std::optional<uint32_t> outputPlanes, bool regDisabled,
                     std::optional<uint32_t> minFps);

struct Config {
    std::wstring sourcePath, outputPath;
    uint32_t refreshHz = 0;  // 60 또는 120
    uint32_t brightnessPct = 100;  // HDR 출력 밝기 50~200, 5 단위. 100은 Windows SDR 콘텐츠 밝기 그대로
    bool toneMap = false;          // HDR 하이라이트를 자르지 않고 부드럽게 눌러 넣기
    bool gpuPriority = false;      // 실험적: 출력 디바이스의 GPU 스레드 우선순위를 최고(7)로
};
std::optional<Config> LoadConfig(const std::filesystem::path& path);
bool SaveConfig(const std::filesystem::path& path, const Config& config);
bool IsValidSelection(const std::wstring& sourcePath, const std::wstring& outputPath);
bool NeedsReapply(const DisplayMode& saved, const DisplayMode& current);

enum class IconColor { Green, Orange, Red };
IconColor StatusColor(uint32_t fps, uint32_t targetHz, bool connected);
std::wstring StatusText(uint32_t captureFps, uint32_t outputFps, bool connected);
std::wstring AutostartCommand(const std::wstring& exePath);
