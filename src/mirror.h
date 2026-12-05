// 게임 모니터를 WGC로 캡처해 캡처보드 쪽 디스플레이에 전체 화면으로 내보낸다.
#pragma once
#include <windows.h>

#include <atomic>
#include <filesystem>
#include <memory>

#include "displays.h"

void SetAppLogPath(const std::filesystem::path& path);
void AppLog(const char* format, ...);

class Mirror {
public:
    Mirror();
    ~Mirror();
    // UI 스레드에서 부른다. 출력 창을 만들기 때문이다
    bool Start(const DisplayInfo& source, const DisplayInfo& output);
    void Stop();
    bool IsRunning() const;
    bool IsLost() const;
    uint32_t CaptureFps() const;  // 직전 1초 동안의 값
    uint32_t OutputFps() const;
    uint32_t OutputHz() const;
    void SetSdrWhiteNits(float nits);  // HDR 원본을 SDR로 바꿀 때 기준 흰색
    void SetBrightness(uint32_t pct);  // HDR 출력 밝기 %. 어느 스레드에서든 부를 수 있다
    void SetToneMap(bool on);
    void SetGpuPriority(bool on);  // 실험적. UI 스레드에서 부른다

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
