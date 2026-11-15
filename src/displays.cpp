#include "displays.h"

std::vector<DisplayInfo> EnumerateDisplays() {
    std::vector<DisplayInfo> displays;
    UINT32 pathCount = 0, modeCount = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS) return displays;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr) != ERROR_SUCCESS)
        return displays;
    for (UINT32 i = 0; i < pathCount; ++i) {
        const auto& path = paths[i];
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
        source.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(source), path.sourceInfo.adapterId, path.sourceInfo.id};
        DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
        target.header = {DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof(target), path.targetInfo.adapterId, path.targetInfo.id};
        if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS || DisplayConfigGetDeviceInfo(&target.header) != ERROR_SUCCESS)
            continue;
        DisplayInfo info;
        info.gdiName = source.viewGdiDeviceName;
        info.devicePath = target.monitorDevicePath;
        info.friendlyName = target.monitorFriendlyDeviceName[0] ? target.monitorFriendlyDeviceName : L"이름 없는 디스플레이";
        DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO color{};
        color.header = {DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO, sizeof(color), path.targetInfo.adapterId, path.targetInfo.id};
        if (DisplayConfigGetDeviceInfo(&color.header) == ERROR_SUCCESS) info.hdrOn = color.advancedColorEnabled;
        DISPLAYCONFIG_SDR_WHITE_LEVEL white{};
        white.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL, sizeof(white), path.targetInfo.adapterId, path.targetInfo.id};
        if (DisplayConfigGetDeviceInfo(&white.header) == ERROR_SUCCESS) info.sdrWhiteNits = SdrWhiteNits(white.SDRWhiteLevel);
        const UINT32 modeIndex = path.sourceInfo.modeInfoIdx;
        if (modeIndex < modeCount && modes[modeIndex].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE) {
            const auto& m = modes[modeIndex].sourceMode;
            info.rect = {m.position.x, m.position.y, m.position.x + static_cast<LONG>(m.width), m.position.y + static_cast<LONG>(m.height)};
        }
        displays.push_back(info);
    }
    return displays;
}

std::optional<DisplayInfo> FindDisplay(const std::wstring& devicePath) {
    for (auto& display : EnumerateDisplays())
        if (display.devicePath == devicePath) return display;
    return std::nullopt;
}

std::vector<DisplayMode> EnumerateModes(const std::wstring& gdiName) {
    std::vector<DisplayMode> modes;
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    for (DWORD i = 0; EnumDisplaySettingsExW(gdiName.c_str(), i, &dm, 0); ++i)
        if (dm.dmBitsPerPel == 32) modes.push_back({dm.dmPelsWidth, dm.dmPelsHeight, dm.dmDisplayFrequency});
    return NormalizeModes(std::move(modes));
}

std::optional<DisplayMode> CurrentMode(const std::wstring& gdiName) {
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (!EnumDisplaySettingsW(gdiName.c_str(), ENUM_CURRENT_SETTINGS, &dm)) return std::nullopt;
    return DisplayMode{dm.dmPelsWidth, dm.dmPelsHeight, dm.dmDisplayFrequency};
}

bool ApplyMode(const std::wstring& gdiName, const DisplayMode& mode) {
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    dm.dmPelsWidth = mode.width;
    dm.dmPelsHeight = mode.height;
    dm.dmDisplayFrequency = mode.dmFrequency;
    dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY;
    return ChangeDisplaySettingsExW(gdiName.c_str(), &dm, nullptr, CDS_UPDATEREGISTRY, nullptr) == DISP_CHANGE_SUCCESSFUL;
}
