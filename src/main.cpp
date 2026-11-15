#include <windows.h>

#include <fcntl.h>
#include <io.h>

#include <cstdio>

#include "displays.h"

static void PrintDisplays() {
    // 창 프로그램이라 콘솔이 없다. 출력이 파일·파이프로 넘어왔으면 그대로 쓰고, 아니면 부모 콘솔에 붙는다
    if (GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_UNKNOWN) {
        if (!AttachConsole(ATTACH_PARENT_PROCESS)) return;
        FILE* out = nullptr;
        _wfreopen_s(&out, L"CONOUT$", L"w", stdout);
    }
    SetConsoleOutputCP(CP_UTF8);
    _setmode(_fileno(stdout), _O_U8TEXT);
    for (const auto& d : EnumerateDisplays()) {
        auto mode = CurrentMode(d.gdiName);
        wprintf(L"%s  %s  HDR=%d  %s\n  path=%s\n", d.gdiName.c_str(), d.friendlyName.c_str(), d.hdrOn,
                mode ? FormatMode(*mode).c_str() : L"?", d.devicePath.c_str());
        for (uint32_t hz : {60u, 120u}) {
            auto pick = mode ? PickRefreshMode(EnumerateModes(d.gdiName), mode->width, mode->height, hz) : std::nullopt;
            wprintf(L"  %uHz 선택 시: %s\n", hz, pick ? FormatMode(*pick).c_str() : L"없음");
        }
    }
    fflush(stdout);
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR commandLine, int) {
    if (wcsstr(commandLine, L"--list-displays")) {
        PrintDisplays();
        return 0;
    }
    return 0;
}
