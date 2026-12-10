// ScreenRelay 본체: 트레이 FPS 아이콘, 설정 창, 자동 복구, 자동 실행.
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <winhttp.h>
#include <wtsapi32.h>

#include <fcntl.h>
#include <io.h>

#include <cstdio>
#include <string>
#include <thread>

#include "displays.h"
#include "mirror.h"

// 리바튜너(RTSS)는 이 export가 있는 exe에는 FPS 표시를 붙이지 않는다. 출력 화면은 방송에 나가므로 막는다.
extern "C" __declspec(dllexport) unsigned long RTSSHooksCompatibility = 0;

namespace {

constexpr UINT WM_TRAY = WM_APP + 1;
constexpr UINT WM_OPEN_SETTINGS = WM_APP + 2;
constexpr UINT WM_UPDATE_FOUND = WM_APP + 3;  // lParam: new std::wstring(태그). 받는 쪽이 지운다
constexpr UINT TIMER_UPDATE = 3;  // 하루마다 새 버전 확인
constexpr UINT TIMER_TICK = 1;     // 1초: 아이콘 갱신과 복구 확인
constexpr UINT TIMER_CONFIRM = 2;  // 1초: 주사율 변경 확인 카운트다운
constexpr UINT TRAY_CAPTURE = 1, TRAY_OUTPUT = 2;
constexpr UINT MENU_SETTINGS = 100, MENU_AUTOSTART = 101, MENU_EXIT = 102, MENU_UPDATE = 103;
constexpr int ID_SOURCE = 200, ID_OUTPUT = 201, ID_HZ60 = 202, ID_HZ120 = 203, ID_AUTOSTART = 204, ID_WARNING = 205, ID_STATUS = 206,
              ID_APPLY = 207, ID_CLOSE = 208, ID_LABEL_SOURCE = 209, ID_LABEL_OUTPUT = 210, ID_LABEL_HZ = 211,
              ID_LABEL_BRIGHT = 212, ID_BRIGHT = 213, ID_BRIGHT_TEXT = 214, ID_TONEMAP = 215,
              ID_GPU_PRIORITY = 216, ID_GPU_WARNING = 217, ID_UPDATE = 218, ID_MPO = 219,
              ID_MPO_LINK = 220, ID_MPO_HELP = 221, ID_SEPARATOR = 222;
constexpr int CONFIRM_SECONDS = 15;
const wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
const wchar_t kRunValue[] = L"ScreenRelay";

std::filesystem::path g_dataDir;
std::optional<Config> g_config;
Mirror g_mirror;
HWND g_main = nullptr, g_settings = nullptr;
UINT g_taskbarCreated = 0;
bool g_restartNeeded = false;
ULONGLONG g_retryAfter = 0;
std::wstring g_applyFailedKey;  // 같은 모드 적용 실패를 반복하지 않으려고 기억한다
HICON g_icons[2] = {};

// 설정 창 상태
std::vector<DisplayInfo> g_displays;
int g_confirmLeft = 0;
std::optional<DisplayMode> g_previousMode;
std::wstring g_confirmGdi;
Config g_pendingConfig;
HFONT g_font = nullptr;
bool g_mpoHelpOpen = false;  // MPO 설명은 길어서 평소에는 접어 둔다
const wchar_t kMpoHelp[] =
    L"MPO(멀티플레인 오버레이)는 그래픽카드가 여러 화면을 겹쳐서 바로 내보내는 Windows 기능입니다. "
    L"켜져 있으면 ScreenRelay 출력이 Windows 화면 합성을 거치지 않아 가장 매끄럽습니다.\n\n"
    L"크롬·유튜브 화면 멈춤 때문에 레지스트리로 MPO를 끄면 출력이 화면 합성을 거치면서 일부 프레임이 버려질 수 있습니다.\n\n"
    L"레지스트리를 바꾼 뒤에는 재부팅해야 실제 상태가 바뀝니다. 겹칠 수 있는 화면 수가 2 이상이면 켜진 것이고, "
    L"1이면 꺼졌거나 그 모니터가 지원하지 않는 것입니다.";

void PrintDisplays() {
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
        wprintf(L"%s  %s  HDR=%d  %s\n  path=%s\n", d.gdiName.c_str(), d.friendlyName.c_str(), d.hdrOn, mode ? FormatMode(*mode).c_str() : L"?",
                d.devicePath.c_str());
        for (uint32_t hz : {60u, 120u}) {
            auto pick = mode ? PickRefreshMode(EnumerateModes(d.gdiName), mode->width, mode->height, hz) : std::nullopt;
            wprintf(L"  %uHz 선택 시: %s\n", hz, pick ? FormatMode(*pick).c_str() : L"없음");
        }
    }
    fflush(stdout);
}

std::wstring ExePath() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    return path;
}

bool IsAutostartEnabled() {
    wchar_t value[MAX_PATH * 2];
    DWORD size = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ, nullptr, value, &size) == ERROR_SUCCESS &&
           AutostartCommand(ExePath()) == value;
}

bool SetAutostart(bool enable) {
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) return false;
    LSTATUS result;
    if (enable) {
        auto command = AutostartCommand(ExePath());
        result = RegSetValueExW(key, kRunValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()),
                                static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
    } else {
        result = RegDeleteValueW(key, kRunValue);
        if (result == ERROR_FILE_NOT_FOUND) result = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return result == ERROR_SUCCESS;
}

// ---------- 트레이 FPS 아이콘 ----------

COLORREF ColorOf(IconColor color) {
    switch (color) {
        case IconColor::Green: return RGB(16, 124, 16);
        case IconColor::Orange: return RGB(202, 80, 16);
        default: return RGB(196, 43, 28);
    }
}

// 숫자를 그려 넣은 작은 아이콘을 만든다. 캡처는 색 배경에 흰 숫자, 출력은 어두운 배경에 색 숫자로 구분한다
HICON MakeNumberIcon(const std::wstring& text, COLORREF color, bool filled) {
    const int size = GetSystemMetrics(SM_CXSMICON);
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), size, -size, 1, 32, BI_RGB};
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP color32 = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen);
    if (!dc || !color32 || !bits) {  // GDI 자원이 바닥나면 이번 갱신은 건너뛴다
        if (color32) DeleteObject(color32);
        if (dc) DeleteDC(dc);
        return nullptr;
    }
    HGDIOBJ oldBitmap = SelectObject(dc, color32);
    RECT r{0, 0, size, size};
    HBRUSH background = CreateSolidBrush(filled ? color : RGB(32, 32, 32));
    FillRect(dc, &r, background);
    DeleteObject(background);
    LOGFONTW lf{};
    lf.lfHeight = -size * 3 / 4;
    lf.lfWidth = text.size() >= 3 ? size / 4 : 0;  // 세 자리는 좁혀야 아이콘에 들어간다
    lf.lfWeight = FW_BOLD;
    lf.lfQuality = CLEARTYPE_NATURAL_QUALITY;
    wcscpy_s(lf.lfFaceName, L"Segoe UI");
    HFONT font = CreateFontIndirectW(&lf);
    HGDIOBJ oldFont = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, filled ? RGB(255, 255, 255) : color);
    DrawTextW(dc, text.c_str(), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
    SelectObject(dc, oldFont);
    DeleteObject(font);
    GdiFlush();
    auto* pixels = static_cast<DWORD*>(bits);
    for (int i = 0; i < size * size; ++i) pixels[i] |= 0xFF000000;  // GDI가 지운 알파 값을 불투명으로 채운다
    SelectObject(dc, oldBitmap);
    DeleteDC(dc);
    HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
    ICONINFO info{TRUE, 0, 0, mask, color32};
    HICON icon = CreateIconIndirect(&info);
    DeleteObject(mask);
    DeleteObject(color32);
    return icon;
}

// ---------- 새 버전 알림 ----------
// 다른 플러그인과 같은 방식: 하루에 한 번 깃허브 최신 릴리즈를 보고, 새 버전이면 트레이 메뉴·툴팁·설정 창에만 조용히 알린다.
// 게임컴 화면은 방송에 나가므로 팝업은 띄우지 않는다. 인터넷이 없거나 실패하면 아무것도 하지 않는다.
std::wstring g_updateTag;
constexpr wchar_t kReleasePage[] = L"https://github.com/KimTaehan0822/ScreenRelay/releases/latest";

std::string OwnVersion() {  // app.rc의 FILEVERSION을 읽어 "0.2.0"으로
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    DWORD handle = 0, size = GetFileVersionInfoSizeW(path, &handle);
    std::string data(size, '\0');
    VS_FIXEDFILEINFO* info = nullptr;
    UINT length = 0;
    if (!size || !GetFileVersionInfoW(path, 0, size, data.data()) || !VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info), &length))
        return {};
    return std::to_string(HIWORD(info->dwFileVersionMS)) + "." + std::to_string(LOWORD(info->dwFileVersionMS)) + "." +
           std::to_string(HIWORD(info->dwFileVersionLS));
}

std::optional<std::string> FetchLatestTag() {
    std::optional<std::string> tag;
    HINTERNET session = WinHttpOpen(L"ScreenRelay", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET connect = session ? WinHttpConnect(session, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0) : nullptr;
    HINTERNET request = connect ? WinHttpOpenRequest(connect, L"GET", L"/repos/KimTaehan0822/ScreenRelay/releases/latest", nullptr,
                                                     WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                                : nullptr;
    if (request) {
        WinHttpSetTimeouts(request, 10000, 10000, 10000, 10000);
        DWORD status = 0, statusSize = sizeof(status);
        if (WinHttpSendRequest(request, L"Accept: application/vnd.github+json\r\n", static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(request, nullptr) &&
            WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize,
                                WINHTTP_NO_HEADER_INDEX) &&
            status == 200) {
            std::string body;
            char buffer[4096];
            DWORD read = 0;
            while (body.size() < 1024 * 1024 && WinHttpReadData(request, buffer, sizeof(buffer), &read) && read > 0) body.append(buffer, read);
            tag = ParseTagName(body);
        }
        AppLog("update check status=%lu tag=%s", status, tag ? tag->c_str() : "-");
    }
    for (HINTERNET h : {request, connect, session})
        if (h) WinHttpCloseHandle(h);
    return tag;
}

void StartUpdateCheck() {
    std::thread([] {
        auto tag = FetchLatestTag();
        if (tag && IsNewerVersion(*tag, OwnVersion()))
            PostMessageW(g_main, WM_UPDATE_FOUND, 0, reinterpret_cast<LPARAM>(new std::wstring(tag->begin(), tag->end())));
    }).detach();
}

void UpdateTray(DWORD message) {
    const bool connected = g_mirror.IsRunning();
    const uint32_t hz = g_mirror.OutputHz();
    const uint32_t fps[2] = {g_mirror.CaptureFps(), g_mirror.OutputFps()};
    auto tip = L"ScreenRelay · " + StatusText(fps[0], fps[1], connected);
    if (!g_updateTag.empty()) tip += L" · 새 버전 " + g_updateTag;
    for (int i = 0; i < 2; ++i) {
        const auto color = ColorOf(StatusColor(fps[i], hz, connected));
        HICON icon = MakeNumberIcon(connected ? std::to_wstring(fps[i]) : L"--", color, i == 0);
        if (!icon) continue;  // 이전 아이콘을 그대로 둔다
        NOTIFYICONDATAW nid{sizeof(nid)};
        nid.hWnd = g_main;
        nid.uID = i == 0 ? TRAY_CAPTURE : TRAY_OUTPUT;
        nid.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE | NIF_SHOWTIP;
        nid.uCallbackMessage = WM_TRAY;
        nid.hIcon = icon;
        _snwprintf_s(nid.szTip, _TRUNCATE, L"%s %s", i == 0 ? L"캡처 FPS ·" : L"출력 FPS ·", tip.c_str());
        Shell_NotifyIconW(message, &nid);
        if (message == NIM_ADD) {
            nid.uVersion = NOTIFYICON_VERSION_4;
            Shell_NotifyIconW(NIM_SETVERSION, &nid);
        }
        if (g_icons[i]) DestroyIcon(g_icons[i]);
        g_icons[i] = icon;
    }
}

void RemoveTray() {
    for (UINT id : {TRAY_CAPTURE, TRAY_OUTPUT}) {
        NOTIFYICONDATAW nid{sizeof(nid)};
        nid.hWnd = g_main;
        nid.uID = id;
        Shell_NotifyIconW(NIM_DELETE, &nid);
    }
}

// ---------- 자동 복구 ----------

void RecoverTick() {
    if (!g_config || g_confirmLeft > 0) return;  // 설정 전이거나 주사율 변경 확인 중에는 손대지 않는다
    auto source = FindDisplay(g_config->sourcePath);
    auto output = FindDisplay(g_config->outputPath);
    if (!source || !output) {
        if (g_mirror.IsRunning() || g_mirror.IsLost()) {
            AppLog("display missing, waiting");
            g_mirror.Stop();
        }
        return;
    }
    auto current = CurrentMode(output->gdiName);
    auto wanted = current ? PickRefreshMode(EnumerateModes(output->gdiName), current->width, current->height, g_config->refreshHz) : std::nullopt;
    const auto key = output->devicePath + L"@" + std::to_wstring(g_config->refreshHz) + L"@" + std::to_wstring(current ? current->width : 0);
    if (current && wanted && NeedsReapply(*wanted, *current) && key != g_applyFailedKey) {
        const bool applied = ApplyMode(output->gdiName, *wanted);
        auto after = CurrentMode(output->gdiName);
        if (applied && after && !NeedsReapply(*wanted, *after)) {
            AppLog("reapplied %ls", FormatMode(*wanted).c_str());
            g_restartNeeded = true;
        } else {
            // 실패했거나, 성공이라면서 다른 모드로 남았다(예: 120을 받아 119로 보고). 매초 다시 바꾸면 화면이 깜박이므로 한 번만 시도한다
            if (applied) g_restartNeeded = true;
            AppLog("could not apply %ls, keeping current mode", FormatMode(*wanted).c_str());
            g_applyFailedKey = key;
        }
    }
    g_mirror.SetSdrWhiteNits(source->sdrWhiteNits);  // "SDR 콘텐츠 밝기" 슬라이더를 바꾸면 1초 안에 따라간다
    if (g_restartNeeded || !g_mirror.IsRunning()) {
        if (GetTickCount64() < g_retryAfter) return;
        // 시작 직후 끊기는 경우(Start는 성공을 돌려줌)에도 매초 창을 만들었다 지우지 않게 다음 시도를 미룬다
        if (g_mirror.IsLost()) g_retryAfter = GetTickCount64() + 5000;
        g_restartNeeded = false;
        // 다시 읽는다: 모드를 바꿨으면 디스플레이 위치·크기가 달라졌을 수 있다
        source = FindDisplay(g_config->sourcePath);
        output = FindDisplay(g_config->outputPath);
        if (!source || !output || !g_mirror.Start(*source, *output)) g_retryAfter = GetTickCount64() + 5000;
    }
}

// ---------- 설정 창 ----------

int Scale(HWND hwnd, int value) { return MulDiv(value, GetDpiForWindow(hwnd), 96); }

HWND Control(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style, int id) {
    HWND hwnd = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                GetModuleHandleW(nullptr), nullptr);
    SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    return hwnd;
}

std::wstring DisplayLabel(const DisplayInfo& d) {
    auto mode = CurrentMode(d.gdiName);
    return d.friendlyName + L" (" + (mode ? FormatMode(*mode) : std::wstring(L"?")) + (d.hdrOn ? L", HDR 켜짐)" : L")");
}

int SelectedIndex(int id) { return static_cast<int>(SendDlgItemMessageW(g_settings, id, CB_GETCURSEL, 0, 0)); }

std::optional<DisplayMode> ModeFor(const DisplayInfo& output, uint32_t hz) {
    auto current = CurrentMode(output.gdiName);
    if (!current) return std::nullopt;
    return PickRefreshMode(EnumerateModes(output.gdiName), current->width, current->height, hz);
}

void SetStatus(const std::wstring& text) { SetDlgItemTextW(g_settings, ID_STATUS, text.c_str()); }

// 출력 디스플레이를 바꾸면 고를 수 있는 주사율과 HDR 경고가 달라진다
void RefreshOutputOptions() {
    const int index = SelectedIndex(ID_OUTPUT);
    if (index < 0 || index >= static_cast<int>(g_displays.size())) return;
    const auto& output = g_displays[index];
    for (auto [id, hz] : {std::pair{ID_HZ60, 60u}, std::pair{ID_HZ120, 120u}}) {
        const bool available = ModeFor(output, hz).has_value();
        EnableWindow(GetDlgItem(g_settings, id), available);
        if (!available) CheckDlgButton(g_settings, id, BST_UNCHECKED);
    }
    if (!IsDlgButtonChecked(g_settings, ID_HZ60) && !IsDlgButtonChecked(g_settings, ID_HZ120)) {
        if (IsWindowEnabled(GetDlgItem(g_settings, ID_HZ120))) CheckDlgButton(g_settings, ID_HZ120, BST_CHECKED);
        else if (IsWindowEnabled(GetDlgItem(g_settings, ID_HZ60))) CheckDlgButton(g_settings, ID_HZ60, BST_CHECKED);
    }
    SetDlgItemTextW(g_settings, ID_WARNING,
                    output.hdrOn ? L"이 디스플레이는 Windows HDR이 켜져 있습니다. 캡처보드 쪽은 HDR을 끄고 쓰는 것을 권장합니다." : L"");
}

// 트랙바 한 칸 = 5%. 10~40칸이 50~200%다
uint32_t SliderPct() { return static_cast<uint32_t>(SendDlgItemMessageW(g_settings, ID_BRIGHT, TBM_GETPOS, 0, 0)) * 5; }
bool ToneMapChecked() { return IsDlgButtonChecked(g_settings, ID_TONEMAP) == BST_CHECKED; }
bool GpuPriorityChecked() { return IsDlgButtonChecked(g_settings, ID_GPU_PRIORITY) == BST_CHECKED; }

// 고른 게임 모니터의 SDR 흰색으로 니트를 보여 주고, HDR이 꺼져 있으면 밝기 설정을 막는다
void RefreshBrightness() {
    const int s = SelectedIndex(ID_SOURCE);
    const bool valid = s >= 0 && s < static_cast<int>(g_displays.size());
    const bool hdr = valid && g_displays[s].hdrOn;
    const float white = valid ? g_displays[s].sdrWhiteNits : 80.f;
    SetDlgItemTextW(g_settings, ID_BRIGHT_TEXT, BrightnessText(SliderPct(), EffectiveWhiteNits(white, SliderPct())).c_str());
    for (int id : {ID_BRIGHT, ID_BRIGHT_TEXT, ID_TONEMAP}) EnableWindow(GetDlgItem(g_settings, id), hdr);
}

// 밝기, 톤 매핑, GPU 우선순위는 화면 모드를 바꾸지 않아 위험이 없으므로 바꾸는 즉시 출력에 넣고 저장한다
void ApplyLiveOptions() {
    const uint32_t pct = SliderPct();
    const bool toneMap = ToneMapChecked(), gpuPriority = GpuPriorityChecked();
    g_mirror.SetBrightness(pct);
    g_mirror.SetToneMap(toneMap);
    g_mirror.SetGpuPriority(gpuPriority);
    RefreshBrightness();
    if (g_confirmLeft > 0) {  // 주사율 확인 중이면 유지할 설정에도 넣어야 유지 뒤에 되돌아가지 않는다
        g_pendingConfig.brightnessPct = pct;
        g_pendingConfig.toneMap = toneMap;
        g_pendingConfig.gpuPriority = gpuPriority;
    }
    if (!g_config) return;
    g_config->brightnessPct = pct;
    g_config->toneMap = toneMap;
    g_config->gpuPriority = gpuPriority;
    if (!SaveConfig(g_dataDir / L"config.ini", *g_config))
        SetStatus(L"설정을 저장하지 못했습니다. %APPDATA%\\ScreenRelay 폴더에 쓸 수 있는지 확인하세요.");
}

// MPO는 레지스트리를 바꿔도 재부팅해야 바뀌므로 실제로 겹칠 수 있는 화면 수와 레지스트리를 같이 보여 준다
void RefreshMpo() {
    auto planes = [](int id) {
        const int i = SelectedIndex(id);
        return i >= 0 && i < static_cast<int>(g_displays.size()) ? MpoMaxPlanes(g_displays[i].gdiName) : std::nullopt;
    };
    SetDlgItemTextW(g_settings, ID_MPO, MpoText(planes(ID_SOURCE), planes(ID_OUTPUT), MpoDisabledInRegistry(), MpoMinFpsInRegistry()).c_str());
}

void RefreshMpoLink() {
    SetDlgItemTextW(g_settings, ID_MPO_LINK, g_mpoHelpOpen ? L"<a>MPO 설명 접기</a>" : L"<a>MPO가 뭔가요? (설명 보기)</a>");
}

void RefreshUpdateButton() {
    HWND button = GetDlgItem(g_settings, ID_UPDATE);
    SetWindowTextW(button, (L"새 버전 " + g_updateTag + L" 받기").c_str());
    ShowWindow(button, g_updateTag.empty() ? SW_HIDE : SW_SHOW);
}

void FillSettings() {
    g_displays = EnumerateDisplays();
    HWND source = GetDlgItem(g_settings, ID_SOURCE), output = GetDlgItem(g_settings, ID_OUTPUT);
    SendMessageW(source, CB_RESETCONTENT, 0, 0);
    SendMessageW(output, CB_RESETCONTENT, 0, 0);
    int sourceIndex = -1, outputIndex = -1;
    for (int i = 0; i < static_cast<int>(g_displays.size()); ++i) {
        const auto label = DisplayLabel(g_displays[i]);
        SendMessageW(source, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        SendMessageW(output, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        if (g_config && g_displays[i].devicePath == g_config->sourcePath) sourceIndex = i;
        if (g_config && g_displays[i].devicePath == g_config->outputPath) outputIndex = i;
    }
    // 처음 실행이면 HDR이 켜진 디스플레이를 게임 모니터로, 나머지 하나를 출력으로 추천한다
    for (int i = 0; sourceIndex < 0 && i < static_cast<int>(g_displays.size()); ++i)
        if (g_displays[i].hdrOn) sourceIndex = i;
    if (sourceIndex < 0 && !g_displays.empty()) sourceIndex = 0;
    for (int i = 0; outputIndex < 0 && i < static_cast<int>(g_displays.size()); ++i)
        if (i != sourceIndex) outputIndex = i;
    SendMessageW(source, CB_SETCURSEL, sourceIndex, 0);
    SendMessageW(output, CB_SETCURSEL, outputIndex, 0);
    CheckDlgButton(g_settings, ID_HZ60, g_config && g_config->refreshHz == 60 ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(g_settings, ID_HZ120, g_config && g_config->refreshHz == 120 ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(g_settings, ID_AUTOSTART, !g_config || IsAutostartEnabled() ? BST_CHECKED : BST_UNCHECKED);
    SendDlgItemMessageW(g_settings, ID_BRIGHT, TBM_SETPOS, TRUE, (g_config ? g_config->brightnessPct : 100) / 5);
    CheckDlgButton(g_settings, ID_TONEMAP, g_config && g_config->toneMap ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(g_settings, ID_GPU_PRIORITY, g_config && g_config->gpuPriority ? BST_CHECKED : BST_UNCHECKED);
    RefreshOutputOptions();
    RefreshBrightness();
    RefreshMpo();
    RefreshUpdateButton();
    SetStatus(g_config ? StatusText(g_mirror.CaptureFps(), g_mirror.OutputFps(), g_mirror.IsRunning())
                       : L"게임 모니터와 캡처보드 쪽 디스플레이를 고르고 적용을 누르세요.");
}

void FinishConfirm(bool keep) {
    KillTimer(g_settings, TIMER_CONFIRM);
    g_confirmLeft = 0;
    SetDlgItemTextW(g_settings, ID_APPLY, L"적용");
    SetDlgItemTextW(g_settings, ID_CLOSE, L"닫기");
    if (keep) {
        if (!SaveConfig(g_dataDir / L"config.ini", g_pendingConfig)) {
            SetStatus(L"설정을 저장하지 못했습니다. %APPDATA%\\ScreenRelay 폴더에 쓸 수 있는지 확인하세요.");
            return;
        }
        g_config = g_pendingConfig;
        SetAutostart(IsDlgButtonChecked(g_settings, ID_AUTOSTART) == BST_CHECKED);
        g_restartNeeded = true;
        g_retryAfter = 0;
        g_applyFailedKey.clear();
        SetStatus(L"저장했습니다.");
    } else {
        if (g_previousMode) ApplyMode(g_confirmGdi, *g_previousMode);
        g_restartNeeded = true;
        SetStatus(L"이전 주사율로 되돌렸습니다.");
    }
    RecoverTick();
}

void ApplySettings() {
    const int s = SelectedIndex(ID_SOURCE), o = SelectedIndex(ID_OUTPUT);
    if (s < 0 || o < 0 || !IsValidSelection(g_displays[s].devicePath, g_displays[o].devicePath)) {
        SetStatus(L"게임 모니터와 캡처보드 쪽은 서로 다른 디스플레이를 골라야 합니다.");
        return;
    }
    const uint32_t hz = IsDlgButtonChecked(g_settings, ID_HZ120) ? 120 : IsDlgButtonChecked(g_settings, ID_HZ60) ? 60 : 0;
    // 창을 연 뒤 연결이 바뀌면 \\.\DISPLAYn 번호가 달라질 수 있다. 다른 모니터의 주사율을 바꾸지 않게 지금 다시 찾는다
    auto fresh = FindDisplay(g_displays[o].devicePath);
    if (!fresh || !FindDisplay(g_displays[s].devicePath)) {
        FillSettings();
        SetStatus(L"디스플레이 연결이 바뀌었습니다. 목록을 새로 읽었으니 다시 고르고 적용을 누르세요.");
        return;
    }
    const auto& output = *fresh;
    auto mode = hz ? ModeFor(output, hz) : std::nullopt;
    if (!mode) {
        SetStatus(L"이 디스플레이의 현재 해상도에서는 고른 주사율을 쓸 수 없습니다.");
        return;
    }
    g_pendingConfig = {g_displays[s].devicePath, output.devicePath, hz, SliderPct(), ToneMapChecked(), GpuPriorityChecked()};
    g_previousMode = CurrentMode(output.gdiName);
    g_confirmGdi = output.gdiName;
    if (!g_previousMode || !NeedsReapply(*mode, *g_previousMode)) {
        FinishConfirm(true);  // 주사율이 그대로면 확인할 필요가 없다
        return;
    }
    g_confirmLeft = CONFIRM_SECONDS;  // 이 동안 RecoverTick이 멈춘다
    g_mirror.Stop();
    if (!ApplyMode(output.gdiName, *mode)) {
        g_confirmLeft = 0;
        SetStatus(L"주사율을 바꾸지 못했습니다. Windows 디스플레이 설정에서 이 주사율을 고를 수 있는지 확인하세요.");
        g_restartNeeded = true;
        return;
    }
    auto refreshed = FindDisplay(output.devicePath);
    if (refreshed && FindDisplay(g_pendingConfig.sourcePath)) g_mirror.Start(*FindDisplay(g_pendingConfig.sourcePath), *refreshed);
    SetDlgItemTextW(g_settings, ID_APPLY, L"유지");
    SetDlgItemTextW(g_settings, ID_CLOSE, L"되돌리기");
    SetTimer(g_settings, TIMER_CONFIRM, 1000, nullptr);
    SendMessageW(g_settings, WM_TIMER, TIMER_CONFIRM, 0);
}

void LayoutSettings(HWND hwnd) {
    const int margin = Scale(hwnd, 16), width = Scale(hwnd, 420), row = Scale(hwnd, 24), gap = Scale(hwnd, 6);
    int y = margin;
    auto place = [&](int id, int x, int w, int h) { MoveWindow(GetDlgItem(hwnd, id), x, y, w, h, FALSE); };
    auto label = [&](int id) {
        place(id, margin, width, row);
        y += row;
    };
    label(ID_LABEL_SOURCE);
    place(ID_SOURCE, margin, width, Scale(hwnd, 200));
    y += row + gap * 2;
    label(ID_LABEL_OUTPUT);
    place(ID_OUTPUT, margin, width, Scale(hwnd, 200));
    y += row + gap * 2;
    label(ID_LABEL_HZ);
    place(ID_HZ60, margin, Scale(hwnd, 90), row);
    place(ID_HZ120, margin + Scale(hwnd, 100), Scale(hwnd, 90), row);
    y += row + gap * 2;
    label(ID_LABEL_BRIGHT);
    const int brightText = Scale(hwnd, 180);
    place(ID_BRIGHT, margin, width - brightText - gap, row);
    place(ID_BRIGHT_TEXT, margin + width - brightText, brightText, row);
    y += row + gap;
    place(ID_TONEMAP, margin, width, row);
    y += row + gap * 2;
    place(ID_GPU_PRIORITY, margin, width, row);
    y += row;
    place(ID_GPU_WARNING, margin + Scale(hwnd, 20), width - Scale(hwnd, 20), row);
    y += row + gap * 2;
    place(ID_AUTOSTART, margin, width, row);
    y += row + gap;
    place(ID_WARNING, margin, width, row * 2);
    y += row * 2;
    place(ID_SEPARATOR, margin, width, 2);
    y += gap * 2;
    place(ID_STATUS, margin, width, row * 2);
    y += row * 2;
    place(ID_MPO, margin, width, row * 2);
    y += row * 2;
    place(ID_MPO_LINK, margin, width, row);
    y += row;
    HWND help = GetDlgItem(hwnd, ID_MPO_HELP);
    ShowWindow(help, g_mpoHelpOpen ? SW_SHOW : SW_HIDE);
    if (g_mpoHelpOpen) {  // 글 길이에 맞춰 높이를 잰다
        RECT text{0, 0, width, 0};
        HDC dc = GetDC(hwnd);
        HGDIOBJ old = SelectObject(dc, g_font);
        DrawTextW(dc, kMpoHelp, -1, &text, DT_CALCRECT | DT_WORDBREAK);
        SelectObject(dc, old);
        ReleaseDC(hwnd, dc);
        place(ID_MPO_HELP, margin, width, text.bottom);
        y += text.bottom + gap * 2;
    }
    y += gap * 2;
    const int button = Scale(hwnd, 96);
    place(ID_CLOSE, margin + width - button, button, Scale(hwnd, 30));
    place(ID_APPLY, margin + width - button * 2 - gap, button, Scale(hwnd, 30));
    place(ID_UPDATE, margin, width - button * 2 - gap * 2, Scale(hwnd, 30));
    y += Scale(hwnd, 30) + margin;
    RECT r{0, 0, width + margin * 2, y};
    AdjustWindowRectExForDpi(&r, GetWindowLongW(hwnd, GWL_STYLE), FALSE, 0, GetDpiForWindow(hwnd));
    SetWindowPos(hwnd, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER);
}

LRESULT CALLBACK SettingsProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_COMMAND:
            switch (LOWORD(wparam)) {
                case ID_OUTPUT:
                    if (HIWORD(wparam) == CBN_SELCHANGE) RefreshOutputOptions(), RefreshMpo();
                    return 0;
                case ID_SOURCE:
                    if (HIWORD(wparam) == CBN_SELCHANGE) RefreshBrightness(), RefreshMpo();
                    return 0;
                case ID_TONEMAP:
                    if (HIWORD(wparam) == BN_CLICKED) ApplyLiveOptions();
                    return 0;
                case ID_GPU_PRIORITY:
                    if (HIWORD(wparam) != BN_CLICKED) return 0;
                    if (GpuPriorityChecked() &&
                        MessageBoxW(hwnd,
                                    L"GPU 우선순위 최고는 실험적인 기능입니다.\n\n"
                                    L"시험했을 때 오히려 성능이 떨어졌습니다. "
                                    L"그래픽카드 사용률이 100%일 때만 도움이 될 수 있습니다.\n\n"
                                    L"켠 뒤 끊김이 늘면 바로 끄세요. 켤까요?",
                                    L"ScreenRelay 실험적 기능", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
                        CheckDlgButton(hwnd, ID_GPU_PRIORITY, BST_UNCHECKED);
                    ApplyLiveOptions();
                    return 0;
                case ID_UPDATE:
                    ShellExecuteW(hwnd, L"open", kReleasePage, nullptr, nullptr, SW_SHOWNORMAL);
                    return 0;
                case ID_APPLY:
                    if (g_confirmLeft > 0) FinishConfirm(true);
                    else ApplySettings();
                    return 0;
                case ID_CLOSE:
                    if (g_confirmLeft > 0) FinishConfirm(false);
                    else DestroyWindow(hwnd);
                    return 0;
            }
            break;
        case WM_NOTIFY: {
            const auto* hdr = reinterpret_cast<const NMHDR*>(lparam);
            if (hdr->idFrom == ID_MPO_LINK && (hdr->code == NM_CLICK || hdr->code == NM_RETURN)) {
                g_mpoHelpOpen = !g_mpoHelpOpen;
                RefreshMpoLink();
                LayoutSettings(hwnd);
                RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
            }
            return 0;
        }
        case WM_HSCROLL:
            if (reinterpret_cast<HWND>(lparam) == GetDlgItem(hwnd, ID_BRIGHT)) ApplyLiveOptions();
            return 0;
        case WM_TIMER:
            if (wparam == TIMER_CONFIRM) {
                if (g_confirmLeft <= 0) return 0;
                wchar_t text[160];
                swprintf_s(text, L"캡처보드 쪽 화면이 정상이면 유지를 누르세요. %d초 뒤 이전 주사율로 되돌립니다.", g_confirmLeft);
                SetStatus(text);
                if (--g_confirmLeft == 0) FinishConfirm(false);
            }
            return 0;
        case WM_CLOSE:
            if (g_confirmLeft > 0) FinishConfirm(false);
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, TIMER_CONFIRM);
            g_settings = nullptr;
            return 0;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

void OpenSettings() {
    if (g_settings) {
        SetForegroundWindow(g_settings);
        return;
    }
    static const bool registered = [] {
        WNDCLASSW wc{};
        wc.lpfnWndProc = SettingsProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"ScreenRelay-settings";
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));  // app.rc의 아이콘. 작은 크기는 Windows가 같은 파일에서 고른다
        return RegisterClassW(&wc) != 0;
    }();
    (void)registered;
    g_settings = CreateWindowExW(0, L"ScreenRelay-settings", L"ScreenRelay 설정", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                                 CW_USEDEFAULT, CW_USEDEFAULT, 100, 100, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    NONCLIENTMETRICSW metrics{sizeof(metrics)};
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, GetDpiForWindow(g_settings));
    if (g_font) DeleteObject(g_font);
    g_font = CreateFontIndirectW(&metrics.lfMessageFont);
    Control(g_settings, L"STATIC", L"캡처할 게임 모니터", 0, ID_LABEL_SOURCE);
    Control(g_settings, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, ID_SOURCE);
    Control(g_settings, L"STATIC", L"내보낼 캡처보드 쪽 디스플레이", 0, ID_LABEL_OUTPUT);
    Control(g_settings, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, ID_OUTPUT);
    Control(g_settings, L"STATIC", L"출력 주사율", 0, ID_LABEL_HZ);
    Control(g_settings, L"BUTTON", L"60Hz", BS_AUTORADIOBUTTON | WS_TABSTOP | WS_GROUP, ID_HZ60);
    Control(g_settings, L"BUTTON", L"120Hz", BS_AUTORADIOBUTTON, ID_HZ120);
    Control(g_settings, L"STATIC", L"HDR 출력 밝기", 0, ID_LABEL_BRIGHT);
    HWND slider = Control(g_settings, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, ID_BRIGHT);
    SendMessageW(slider, TBM_SETRANGE, TRUE, MAKELPARAM(10, 40));
    SendMessageW(slider, TBM_SETPAGESIZE, 0, 2);
    Control(g_settings, L"STATIC", L"", 0, ID_BRIGHT_TEXT);
    Control(g_settings, L"BUTTON", L"하이라이트 부드럽게 (톤 매핑)", BS_AUTOCHECKBOX | WS_TABSTOP, ID_TONEMAP);
    Control(g_settings, L"BUTTON", L"GPU 우선순위 최고 (실험적)", BS_AUTOCHECKBOX | WS_TABSTOP, ID_GPU_PRIORITY);
    Control(g_settings, L"STATIC", L"⚠ 오히려 출력 프레임이 떨어질 수 있습니다. 끊김이 늘면 끄세요.", 0, ID_GPU_WARNING);
    Control(g_settings, L"BUTTON", L"Windows 시작 시 자동 실행", BS_AUTOCHECKBOX | WS_TABSTOP | WS_GROUP, ID_AUTOSTART);
    Control(g_settings, L"STATIC", L"", 0, ID_WARNING);
    Control(g_settings, L"STATIC", L"", SS_ETCHEDHORZ, ID_SEPARATOR);
    Control(g_settings, L"STATIC", L"", 0, ID_STATUS);
    Control(g_settings, L"STATIC", L"", 0, ID_MPO);
    Control(g_settings, WC_LINK, L"", WS_TABSTOP, ID_MPO_LINK);
    Control(g_settings, L"STATIC", kMpoHelp, 0, ID_MPO_HELP);
    g_mpoHelpOpen = false;
    RefreshMpoLink();
    Control(g_settings, L"BUTTON", L"적용", BS_DEFPUSHBUTTON | WS_TABSTOP, ID_APPLY);
    Control(g_settings, L"BUTTON", L"닫기", BS_PUSHBUTTON | WS_TABSTOP, ID_CLOSE);
    Control(g_settings, L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP, ID_UPDATE);
    LayoutSettings(g_settings);
    FillSettings();
    // 주 모니터 가운데에 연다
    RECT window, work;
    GetWindowRect(g_settings, &window);
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    SetWindowPos(g_settings, nullptr, (work.left + work.right - (window.right - window.left)) / 2,
                 (work.top + work.bottom - (window.bottom - window.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    ShowWindow(g_settings, SW_SHOW);
    SetForegroundWindow(g_settings);
}

// ---------- 메인 창 (보이지 않음) ----------

void ShowMenu(HWND hwnd) {
    HMENU menu = CreatePopupMenu();
    if (!g_updateTag.empty()) {
        AppendMenuW(menu, MF_STRING, MENU_UPDATE, (L"새 버전 " + g_updateTag + L" 받기").c_str());
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(menu, MF_STRING, MENU_SETTINGS, L"설정 열기");
    AppendMenuW(menu, MF_STRING | (IsAutostartEnabled() ? MF_CHECKED : 0), MENU_AUTOSTART, L"Windows 시작 시 자동 실행");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, MENU_EXIT, L"종료");
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);  // 이게 없으면 메뉴 바깥을 눌러도 메뉴가 닫히지 않는다
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
    DestroyMenu(menu);
}

LRESULT CALLBACK MainProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == g_taskbarCreated && g_taskbarCreated) {  // 탐색기가 다시 시작되면 아이콘을 다시 올린다
        UpdateTray(NIM_ADD);
        return 0;
    }
    switch (message) {
        case WM_UPDATE_FOUND: {
            std::unique_ptr<std::wstring> tag(reinterpret_cast<std::wstring*>(lparam));
            g_updateTag = *tag;
            if (g_settings) RefreshUpdateButton();
            return 0;
        }
        case WM_TIMER:
            if (wparam == TIMER_UPDATE) StartUpdateCheck();
            if (wparam == TIMER_TICK) {
                RecoverTick();
                UpdateTray(NIM_MODIFY);
                if (g_settings && g_confirmLeft == 0 && g_config)
                    SetStatus(StatusText(g_mirror.CaptureFps(), g_mirror.OutputFps(), g_mirror.IsRunning()));
            }
            return 0;
        case WM_TRAY:
            switch (LOWORD(lparam)) {
                case WM_LBUTTONUP:
                case NIN_SELECT:
                case NIN_KEYSELECT: OpenSettings(); break;
                case WM_CONTEXTMENU: ShowMenu(hwnd); break;
            }
            return 0;
        case WM_COMMAND:
            switch (LOWORD(wparam)) {
                case MENU_UPDATE: ShellExecuteW(hwnd, L"open", kReleasePage, nullptr, nullptr, SW_SHOWNORMAL); break;
                case MENU_SETTINGS: OpenSettings(); break;
                case MENU_AUTOSTART: SetAutostart(!IsAutostartEnabled()); break;
                case MENU_EXIT: DestroyWindow(hwnd); break;
            }
            return 0;
        case WM_OPEN_SETTINGS:
            OpenSettings();
            return 0;
        case WM_DISPLAYCHANGE:
            g_restartNeeded = true;  // 해상도·주사율·배치가 바뀌면 출력 창을 다시 만든다
            return 0;
        case WM_POWERBROADCAST:
            if (wparam == PBT_APMRESUMEAUTOMATIC) g_restartNeeded = true;
            return TRUE;
        case WM_WTSSESSION_CHANGE:
            if (wparam == WTS_SESSION_UNLOCK) g_restartNeeded = true;
            return 0;
        case WM_DESTROY:
            // 주사율 변경을 확인하는 중에 종료하면, 저장하지 않은 주사율이 남지 않게 되돌린다
            if (g_confirmLeft > 0 && g_previousMode) ApplyMode(g_confirmGdi, *g_previousMode);
            g_mirror.Stop();
            RemoveTray();
            WTSUnRegisterSessionNotification(hwnd);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

// 예전 이름(hdr-mirror)으로 쓰던 설정을 가져오고, 예전 자동 실행 등록이 두 번 실행되지 않게 지운다
void MigrateFromOldName() {
    std::error_code ec;
    const auto oldConfig = g_dataDir.parent_path() / L"hdr-mirror" / L"config.ini";
    const auto newConfig = g_dataDir / L"config.ini";
    if (!std::filesystem::exists(newConfig, ec) && std::filesystem::exists(oldConfig, ec)) {
        std::filesystem::copy_file(oldConfig, newConfig, ec);
        AppLog("copied settings from hdr-mirror");
    }
    if (RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, L"hdr-mirror") == ERROR_SUCCESS) {
        AppLog("removed old hdr-mirror autostart");
        SetAutostart(true);  // 예전 등록이 있었다면 사용자가 자동 실행을 원한 것이다
    }
}

std::filesystem::path DataDir() {
    PWSTR roaming = nullptr;
    std::filesystem::path dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming))) dir = std::filesystem::path(roaming) / L"ScreenRelay";
    CoTaskMemFree(roaming);
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR commandLine, int) {
    if (wcsstr(commandLine, L"--list-displays")) {
        PrintDisplays();
        return 0;
    }
    HANDLE single = CreateMutexW(nullptr, TRUE, L"Local\\ScreenRelay-single");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        // 이미 실행 중이면 그쪽 설정 창을 연다
        if (HWND existing = FindWindowW(L"ScreenRelay-main", nullptr)) PostMessageW(existing, WM_OPEN_SETTINGS, 0, 0);
        return 0;
    }

    g_dataDir = DataDir();
    const auto logPath = g_dataDir / L"stats.log";
    std::error_code ec;
    if (std::filesystem::exists(logPath, ec) && std::filesystem::file_size(logPath, ec) > 1024 * 1024) std::filesystem::remove(logPath, ec);
    SetAppLogPath(logPath);
    AppLog("app start");
    MigrateFromOldName();
    g_config = LoadConfig(g_dataDir / L"config.ini");
    if (g_config) {  // Mirror는 다시 시작해도 이 값을 유지한다
        g_mirror.SetBrightness(g_config->brightnessPct);
        g_mirror.SetToneMap(g_config->toneMap);
        g_mirror.SetGpuPriority(g_config->gpuPriority);
    }
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_BAR_CLASSES | ICC_LINK_CLASS};
    InitCommonControlsEx(&controls);  // 설정 창의 밝기 트랙바와 MPO 설명 링크

    WNDCLASSW wc{};
    wc.lpfnWndProc = MainProc;
    wc.hInstance = instance;
    wc.lpszClassName = L"ScreenRelay-main";
    RegisterClassW(&wc);
    g_main = CreateWindowExW(0, wc.lpszClassName, L"ScreenRelay", 0, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    WTSRegisterSessionNotification(g_main, NOTIFY_FOR_THIS_SESSION);
    UpdateTray(NIM_ADD);
    SetTimer(g_main, TIMER_TICK, 1000, nullptr);
    StartUpdateCheck();
    SetTimer(g_main, TIMER_UPDATE, 24 * 60 * 60 * 1000, nullptr);
    if (g_config) RecoverTick();
    else OpenSettings();  // 설정이 없거나 손상됐으면 설정 창부터 연다

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (g_settings && IsDialogMessageW(g_settings, &message)) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (g_font) DeleteObject(g_font);
    CloseHandle(single);
    return 0;
}
