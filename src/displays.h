// Windows 디스플레이 정보 읽기와 주사율 적용.
#pragma once
#include <windows.h>

#include <optional>
#include <string>
#include <vector>

#include "core.h"

struct DisplayInfo {
    std::wstring devicePath;    // 재부팅해도 바뀌지 않는 모니터 경로. 설정에 저장한다
    std::wstring gdiName;       // \\.\DISPLAY1 처럼 재부팅 때 바뀔 수 있는 이름
    std::wstring friendlyName;  // EDID의 모니터 이름
    RECT rect{};
    bool hdrOn = false;
    float sdrWhiteNits = 80;  // Windows "SDR 콘텐츠 밝기". HDR 화면을 SDR로 바꿀 때 기준 흰색
};

std::vector<DisplayInfo> EnumerateDisplays();
std::optional<DisplayInfo> FindDisplay(const std::wstring& devicePath);
std::vector<DisplayMode> EnumerateModes(const std::wstring& gdiName);
std::optional<DisplayMode> CurrentMode(const std::wstring& gdiName);
bool ApplyMode(const std::wstring& gdiName, const DisplayMode& mode);

// 이 디스플레이가 동시에 겹칠 수 있는 화면 수 (dxdiag의 MPO MaxPlanes). 2 이상이면 MPO가 동작 중이다
std::optional<uint32_t> MpoMaxPlanes(const std::wstring& gdiName);
bool MpoDisabledInRegistry();                 // GraphicsDrivers\DisableOverlays = 1
std::optional<uint32_t> MpoMinFpsInRegistry();  // Dwm\OverlayMinFPS
