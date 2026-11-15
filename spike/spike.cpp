// 시험용 버리는 코드: 캡처 API, SDR 색감, 전체 화면 동작, 출력 드랍을 게임컴에서 판정한다.
// shortcut: 복구·설정·선택 창 없음, 판정이 끝나면 채택한 부분만 src/mirror.cpp로 옮긴다.
#include <unknwn.h>
#include <windows.h>
#include <inspectable.h>
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Metadata.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <winrt/Windows.Security.Authorization.AppCapabilityAccess.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using winrt::com_ptr;
namespace wgc = winrt::Windows::Graphics::Capture;
namespace wdx = winrt::Windows::Graphics::DirectX;

struct Display {
    com_ptr<IDXGIAdapter1> adapter;
    com_ptr<IDXGIOutput> output;
    DXGI_OUTPUT_DESC desc{};
    bool hdr = false;
    std::wstring adapterName;
};

static com_ptr<ID3D11Device> g_device;
static com_ptr<ID3D11DeviceContext> g_ctx;
static std::mutex g_ctxMutex;  // 즉시 컨텍스트는 스레드 안전하지 않다
static com_ptr<ID3D11Texture2D> g_latest;
static com_ptr<ID3D11ShaderResourceView> g_latestSrv;
static UINT g_latestW = 0, g_latestH = 0;
static std::atomic<uint64_t> g_captured{0};
static FILE* g_log = nullptr;

static void Log(const char* format, ...) {
    char line[512];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    printf("%s\n", line);
    fflush(stdout);
    if (g_log) {
        fprintf(g_log, "%s\n", line);
        fflush(g_log);
    }
}

static std::string Utf8(const std::wstring& text) {
    int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string out(size > 0 ? size - 1 : 0, '\0');
    if (size > 1) WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, out.data(), size, nullptr, nullptr);
    return out;
}

// EDID에 들어 있는 모니터 이름. \\.\DISPLAYn만으로는 어느 장치인지 알 수 없어서 쓴다
static std::wstring MonitorName(const wchar_t* gdiName) {
    UINT32 pathCount = 0, modeCount = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS) return L"?";
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr) != ERROR_SUCCESS) return L"?";
    for (UINT32 i = 0; i < pathCount; ++i) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
        source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        source.header.size = sizeof(source);
        source.header.adapterId = paths[i].sourceInfo.adapterId;
        source.header.id = paths[i].sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS || wcscmp(source.viewGdiDeviceName, gdiName) != 0) continue;
        DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
        target.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        target.header.size = sizeof(target);
        target.header.adapterId = paths[i].targetInfo.adapterId;
        target.header.id = paths[i].targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&target.header) == ERROR_SUCCESS && target.monitorFriendlyDeviceName[0]) return target.monitorFriendlyDeviceName;
        return L"이름 없음";
    }
    return L"?";
}

static std::vector<Display> EnumerateDisplays() {
    std::vector<Display> displays;
    com_ptr<IDXGIFactory1> factory;
    winrt::check_hresult(CreateDXGIFactory1(IID_PPV_ARGS(factory.put())));
    com_ptr<IDXGIAdapter1> adapter;
    for (UINT a = 0; factory->EnumAdapters1(a, adapter.put()) != DXGI_ERROR_NOT_FOUND; ++a) {
        DXGI_ADAPTER_DESC1 adapterDesc{};
        adapter->GetDesc1(&adapterDesc);
        com_ptr<IDXGIOutput> output;
        for (UINT o = 0; adapter->EnumOutputs(o, output.put()) != DXGI_ERROR_NOT_FOUND; ++o) {
            Display display;
            display.adapter = adapter;
            display.output = output;
            display.adapterName = adapterDesc.Description;
            output->GetDesc(&display.desc);
            if (auto output6 = output.try_as<IDXGIOutput6>()) {
                DXGI_OUTPUT_DESC1 desc1{};
                if (SUCCEEDED(output6->GetDesc1(&desc1)))
                    display.hdr = desc1.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
            }
            if (display.desc.AttachedToDesktop) displays.push_back(display);
            output = nullptr;
        }
        adapter = nullptr;
    }
    return displays;
}

static void StoreFrame(ID3D11Texture2D* frame) {
    D3D11_TEXTURE2D_DESC desc{};
    frame->GetDesc(&desc);
    std::lock_guard lock(g_ctxMutex);
    if (!g_latest || desc.Width != g_latestW || desc.Height != g_latestH) {
        D3D11_TEXTURE2D_DESC latest{};
        latest.Width = desc.Width;
        latest.Height = desc.Height;
        latest.MipLevels = 1;
        latest.ArraySize = 1;
        latest.Format = desc.Format;
        latest.SampleDesc.Count = 1;
        latest.Usage = D3D11_USAGE_DEFAULT;
        latest.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        g_latest = nullptr;
        g_latestSrv = nullptr;
        winrt::check_hresult(g_device->CreateTexture2D(&latest, nullptr, g_latest.put()));
        winrt::check_hresult(g_device->CreateShaderResourceView(g_latest.get(), nullptr, g_latestSrv.put()));
        g_latestW = desc.Width;
        g_latestH = desc.Height;
        Log("capture size=%ux%u format=%d", desc.Width, desc.Height, static_cast<int>(desc.Format));
    }
    g_ctx->CopyResource(g_latest.get(), frame);
    ++g_captured;
}

// WGC 객체는 캡처가 도는 동안 살아 있어야 한다
static wgc::GraphicsCaptureItem g_item{nullptr};
static wgc::Direct3D11CaptureFramePool g_pool{nullptr};
static wgc::GraphicsCaptureSession g_session{nullptr};
static wdx::Direct3D11::IDirect3DDevice g_winrtDevice{nullptr};
static winrt::Windows::Graphics::SizeInt32 g_poolSize{};

static void StartWgc(const Display& source, DWORD outputHz) {
    using namespace winrt::Windows::Foundation::Metadata;
    auto interop = winrt::get_activation_factory<wgc::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
    winrt::check_hresult(interop->CreateForMonitor(source.desc.Monitor, winrt::guid_of<wgc::GraphicsCaptureItem>(),
                                                   winrt::put_abi(g_item)));
    auto dxgiDevice = g_device.as<IDXGIDevice>();
    com_ptr<::IInspectable> inspectable;
    winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgiDevice.get(), inspectable.put()));
    g_winrtDevice = inspectable.as<wdx::Direct3D11::IDirect3DDevice>();

    constexpr auto format = wdx::DirectXPixelFormat::B8G8R8A8UIntNormalized;  // Windows의 SDR 변환을 쓴다
    g_poolSize = g_item.Size();
    g_pool = wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(g_winrtDevice, format, 2, g_poolSize);
    g_pool.FrameArrived([format](const wgc::Direct3D11CaptureFramePool& pool, const auto&) {
        auto frame = pool.TryGetNextFrame();
        if (!frame) return;
        auto size = frame.ContentSize();
        if (size.Width != g_poolSize.Width || size.Height != g_poolSize.Height) {
            g_poolSize = size;
            pool.Recreate(g_winrtDevice, format, 2, size);
            return;
        }
        namespace interop = ::Windows::Graphics::DirectX::Direct3D11;
        auto access = frame.Surface().as<interop::IDirect3DDxgiInterfaceAccess>();
        com_ptr<ID3D11Texture2D> texture;
        winrt::check_hresult(access->GetInterface(IID_PPV_ARGS(texture.put())));
        StoreFrame(texture.get());
    });
    g_item.Closed([](const auto&, const auto&) { Log("wgc: capture item closed"); });

    g_session = g_pool.CreateCaptureSession(g_item);
    g_session.IsCursorCaptureEnabled(true);
    try {
        auto kind = wgc::GraphicsCaptureAccessKind::Borderless;
        wgc::GraphicsCaptureAccess::RequestAccessAsync(kind).get();
        g_session.IsBorderRequired(false);
    } catch (const winrt::hresult_error& error) {
        Log("wgc: border removal failed hr=0x%08X", static_cast<unsigned>(error.code().value));
    }
    try {
        // 기본값은 초당 약 60번으로 제한된다. 출력 주사율에 맞추되 0.5ms 여유를 둬 vsync 한 번을 놓치지 않게 한다
        const int64_t ticks = outputHz > 0 ? 10'000'000LL / outputHz - 5'000 : 0;
        g_session.MinUpdateInterval(winrt::Windows::Foundation::TimeSpan{ticks});
        Log("wgc: min update interval=%.2fms (output %luHz)", ticks / 10'000.0, outputHz);
    } catch (const winrt::hresult_error& error) {
        Log("wgc: min update interval failed hr=0x%08X", static_cast<unsigned>(error.code().value));
    }
    g_session.StartCapture();
}

static void RunDda(Display source) {
    auto output1 = source.output.as<IDXGIOutput1>();
    com_ptr<IDXGIOutputDuplication> duplication;
    for (;;) {
        if (!duplication) {
            // 전체 화면 전환 때 접근이 끊기므로 판정을 이어가려면 다시 잡아야 한다
            HRESULT hr = output1->DuplicateOutput(g_device.get(), duplication.put());
            if (FAILED(hr)) {
                Log("dda: DuplicateOutput failed hr=0x%08X", static_cast<unsigned>(hr));
                Sleep(500);
                continue;
            }
            Log("dda: duplication started");
        }
        DXGI_OUTDUPL_FRAME_INFO info{};
        com_ptr<IDXGIResource> resource;
        HRESULT hr = duplication->AcquireNextFrame(100, &info, resource.put());
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) continue;
        if (FAILED(hr)) {
            Log("dda: AcquireNextFrame failed hr=0x%08X", static_cast<unsigned>(hr));
            duplication = nullptr;
            continue;
        }
        if (info.LastPresentTime.QuadPart != 0) StoreFrame(resource.as<ID3D11Texture2D>().get());  // 0이면 커서만 움직인 프레임
        resource = nullptr;
        duplication->ReleaseFrame();
    }
}

static LRESULT CALLBACK OutputWndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;  // 클릭해도 게임이 포커스를 잃지 않게 한다
    if (message == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

static const char kShader[] = R"(
Texture2D source : register(t0);
SamplerState linearSampler : register(s0);
struct VsOut { float4 position : SV_Position; float2 uv : TEXCOORD0; };
VsOut VsMain(uint id : SV_VertexID) {
    VsOut o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.position = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
float4 PsMain(VsOut i) : SV_Target { return float4(source.Sample(linearSampler, i.uv).rgb, 1); }
)";

static com_ptr<ID3DBlob> Compile(const char* entry, const char* target) {
    com_ptr<ID3DBlob> code, errors;
    HRESULT hr = D3DCompile(kShader, sizeof(kShader) - 1, nullptr, nullptr, nullptr, entry, target, 0, 0, code.put(), errors.put());
    if (FAILED(hr)) Log("shader error: %s", errors ? static_cast<const char*>(errors->GetBufferPointer()) : "unknown");
    winrt::check_hresult(hr);
    return code;
}

static void RunOutput(HWND hwnd, UINT width, UINT height, IDXGIAdapter1* adapter) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    com_ptr<IDXGIFactory2> factory;
    winrt::check_hresult(adapter->GetParent(IID_PPV_ARGS(factory.put())));
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = width;
    desc.Height = height;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
    com_ptr<IDXGISwapChain1> swapChain1;
    winrt::check_hresult(factory->CreateSwapChainForHwnd(g_device.get(), hwnd, &desc, nullptr, nullptr, swapChain1.put()));
    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    auto swapChain = swapChain1.as<IDXGISwapChain2>();
    swapChain->SetMaximumFrameLatency(1);
    HANDLE waitable = swapChain->GetFrameLatencyWaitableObject();

    com_ptr<ID3D11Texture2D> backBuffer;
    winrt::check_hresult(swapChain->GetBuffer(0, IID_PPV_ARGS(backBuffer.put())));
    com_ptr<ID3D11RenderTargetView> rtv;
    winrt::check_hresult(g_device->CreateRenderTargetView(backBuffer.get(), nullptr, rtv.put()));

    auto vsCode = Compile("VsMain", "vs_5_0");
    auto psCode = Compile("PsMain", "ps_5_0");
    com_ptr<ID3D11VertexShader> vs;
    com_ptr<ID3D11PixelShader> ps;
    winrt::check_hresult(g_device->CreateVertexShader(vsCode->GetBufferPointer(), vsCode->GetBufferSize(), nullptr, vs.put()));
    winrt::check_hresult(g_device->CreatePixelShader(psCode->GetBufferPointer(), psCode->GetBufferSize(), nullptr, ps.put()));
    D3D11_SAMPLER_DESC samplerDesc{};
    samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    samplerDesc.AddressU = samplerDesc.AddressV = samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
    com_ptr<ID3D11SamplerState> sampler;
    winrt::check_hresult(g_device->CreateSamplerState(&samplerDesc, sampler.put()));

    uint64_t presented = 0, lastCaptured = 0, lastPresented = 0, missed = 0, disjoint = 0;
    DXGI_FRAME_STATISTICS previous{};
    bool hasPrevious = false;
    ULONGLONG nextLog = GetTickCount64() + 1000;
    const float clear[4] = {0, 0, 0, 1};

    for (;;) {
        WaitForSingleObjectEx(waitable, 1000, TRUE);
        {
            std::lock_guard lock(g_ctxMutex);
            if (g_latest && g_latestW == width && g_latestH == height) {
                g_ctx->CopyResource(backBuffer.get(), g_latest.get());  // 같은 크기면 스케일링 없이 복사
            } else {
                ID3D11RenderTargetView* targets[] = {rtv.get()};
                g_ctx->OMSetRenderTargets(1, targets, nullptr);
                g_ctx->ClearRenderTargetView(rtv.get(), clear);
                if (g_latest) {
                    float scale = std::min(static_cast<float>(width) / g_latestW, static_cast<float>(height) / g_latestH);
                    D3D11_VIEWPORT viewport{};
                    viewport.Width = g_latestW * scale;
                    viewport.Height = g_latestH * scale;
                    viewport.TopLeftX = (width - viewport.Width) / 2;
                    viewport.TopLeftY = (height - viewport.Height) / 2;
                    viewport.MaxDepth = 1;
                    g_ctx->RSSetViewports(1, &viewport);
                    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    g_ctx->VSSetShader(vs.get(), nullptr, 0);
                    g_ctx->PSSetShader(ps.get(), nullptr, 0);
                    ID3D11ShaderResourceView* views[] = {g_latestSrv.get()};
                    ID3D11SamplerState* samplers[] = {sampler.get()};
                    g_ctx->PSSetShaderResources(0, 1, views);
                    g_ctx->PSSetSamplers(0, 1, samplers);
                    g_ctx->Draw(3, 0);
                    ID3D11ShaderResourceView* none[] = {nullptr};
                    g_ctx->PSSetShaderResources(0, 1, none);
                }
            }
            swapChain->Present(1, 0);
        }
        ++presented;

        ULONGLONG now = GetTickCount64();
        if (now < nextLog) continue;
        nextLog = now + 1000;
        DXGI_FRAME_STATISTICS stats{};
        HRESULT hr = swapChain->GetFrameStatistics(&stats);
        if (SUCCEEDED(hr)) {
            if (hasPrevious) {
                int64_t refreshes = static_cast<int64_t>(stats.PresentRefreshCount) - previous.PresentRefreshCount;
                int64_t presents = static_cast<int64_t>(stats.PresentCount) - previous.PresentCount;
                if (refreshes > presents) missed += refreshes - presents;
            }
            previous = stats;
            hasPrevious = true;
        } else if (hr == DXGI_ERROR_FRAME_STATISTICS_DISJOINT) {
            hasPrevious = false;
            ++disjoint;
        }
        uint64_t captured = g_captured.load();
        Log("captured=%llu presented=%llu missed=%llu disjoint=%llu", captured - lastCaptured, presented - lastPresented, missed, disjoint);
        lastCaptured = captured;
        lastPresented = presented;
    }
}

static int Ask(const char* question, int suggested) {
    printf("%s [그냥 Enter = %d]: ", question, suggested);
    fflush(stdout);
    std::string line;
    if (!std::getline(std::cin, line) || line.empty()) return suggested;
    return atoi(line.c_str());
}

// 더블클릭으로 실행하면 오류가 나도 창이 바로 닫히지 않게 한다
static int Fail() {
    printf("\nEnter를 누르면 종료합니다.");
    fflush(stdout);
    std::string line;
    std::getline(std::cin, line);
    return 1;
}

static int Run(int argc, wchar_t** argv);

int wmain(int argc, wchar_t** argv) {
    try {
        return Run(argc, argv);
    } catch (const winrt::hresult_error& error) {
        Log("error hr=0x%08X %s", static_cast<unsigned>(error.code().value), Utf8(std::wstring(error.message())).c_str());
        return Fail();
    }
}

static int Run(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    std::wstring capture;
    int sourceIndex = -1, outputIndex = -1;
    bool highGpuPriority = false;
    for (int i = 1; i + 1 < argc; i += 2) {
        std::wstring name = argv[i];
        if (name == L"--capture") capture = argv[i + 1];
        else if (name == L"--source") sourceIndex = _wtoi(argv[i + 1]);
        else if (name == L"--output") outputIndex = _wtoi(argv[i + 1]);
        else if (name == L"--gpu-priority") highGpuPriority = std::wstring(argv[i + 1]) == L"high";
    }

    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    auto displays = EnumerateDisplays();
    const bool interactive = argc == 1;  // 더블클릭으로 실행한 경우
    if (capture.empty()) {
        printf("hdr-mirror 시험 프로그램\n종료: 이 창을 닫거나 Ctrl+C\n\n");
        for (size_t i = 0; i < displays.size(); ++i) {
            const auto& d = displays[i];
            const RECT& r = d.desc.DesktopCoordinates;
            DEVMODEW mode{};
            mode.dmSize = sizeof(mode);
            EnumDisplaySettingsW(d.desc.DeviceName, ENUM_CURRENT_SETTINGS, &mode);
            const bool primary = r.left == 0 && r.top == 0;
            printf("[%zu] %s%s\n     %s  %ldx%ld %luHz  HDR=%s  GPU=%s\n", i, Utf8(MonitorName(d.desc.DeviceName)).c_str(), primary ? "  (주 모니터)" : "",
                   Utf8(d.desc.DeviceName).c_str(), r.right - r.left, r.bottom - r.top, mode.dmDisplayFrequency, d.hdr ? "켜짐" : "꺼짐",
                   Utf8(d.adapterName).c_str());
        }
        if (!interactive) return 0;
        int suggestedSource = 0;
        for (size_t i = 0; i < displays.size(); ++i)
            if (displays[i].hdr) { suggestedSource = static_cast<int>(i); break; }
        printf("\n");
        sourceIndex = Ask("캡처할 게임 모니터 번호", suggestedSource);
        outputIndex = Ask("내보낼 캡처보드 쪽 번호", suggestedSource == 0 ? 1 : 0);
        capture = Ask("캡처 방식 (1=WGC, 2=DDA)", 1) == 2 ? L"dda" : L"wgc";
        highGpuPriority = Ask("GPU 우선순위 (1=기본, 2=높임)", 1) == 2;
    }
    const int count = static_cast<int>(displays.size());
    if ((capture != L"wgc" && capture != L"dda") || sourceIndex < 0 || sourceIndex >= count || outputIndex < 0 ||
        outputIndex >= count || sourceIndex == outputIndex) {
        printf("번호가 잘못되었습니다. 캡처와 출력 번호는 목록에 있는 서로 다른 번호여야 합니다.\n");
        return Fail();
    }
    const Display source = displays[sourceIndex];
    const Display output = displays[outputIndex];
    DXGI_ADAPTER_DESC1 sourceAdapter{}, outputAdapter{};
    source.adapter->GetDesc1(&sourceAdapter);
    output.adapter->GetDesc1(&outputAdapter);
    if (std::memcmp(&sourceAdapter.AdapterLuid, &outputAdapter.AdapterLuid, sizeof(LUID)) != 0) {
        printf("캡처와 출력 디스플레이가 서로 다른 그래픽카드에 있습니다. 지원하지 않습니다.\n");
        return Fail();
    }

    wchar_t logPath[MAX_PATH];
    GetModuleFileNameW(nullptr, logPath, MAX_PATH);
    wcscpy_s(wcsrchr(logPath, L'\\') + 1, MAX_PATH - (wcsrchr(logPath, L'\\') + 1 - logPath), L"spike.log");  // 실행 파일 옆에 남긴다
    _wfopen_s(&g_log, logPath, L"a");
    printf("\n복제를 시작합니다. 캡처보드 쪽 화면에 게임 모니터가 보여야 합니다.\n아래에 1초마다 기록이 나옵니다. 끝내려면 이 창을 닫으세요.\n\n");
    Log("--- start capture=%s source=%s hdr=%d output=%s hdr=%d", Utf8(capture).c_str(), Utf8(source.desc.DeviceName).c_str(), source.hdr,
        Utf8(output.desc.DeviceName).c_str(), output.hdr);

    D3D_FEATURE_LEVEL level{};
    winrt::check_hresult(D3D11CreateDevice(source.adapter.get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr,
                                           0, D3D11_SDK_VERSION, g_device.put(), &level, g_ctx.put()));
    if (highGpuPriority) {
        HRESULT hr = g_device.as<IDXGIDevice>()->SetGPUThreadPriority(7);  // 게임보다 먼저 처리되게 한다 (범위 -7~7)
        Log("gpu priority=7 hr=0x%08X", static_cast<unsigned>(hr));
    } else {
        Log("gpu priority=default");
    }
    DEVMODEW outputMode{};
    outputMode.dmSize = sizeof(outputMode);
    EnumDisplaySettingsW(output.desc.DeviceName, ENUM_CURRENT_SETTINGS, &outputMode);

    WNDCLASSW windowClass{};
    windowClass.lpfnWndProc = OutputWndProc;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.lpszClassName = L"hdr-mirror-spike";
    windowClass.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&windowClass);
    const RECT r = output.desc.DesktopCoordinates;
    const UINT width = r.right - r.left, height = r.bottom - r.top;
    HWND hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, windowClass.lpszClassName, L"hdr-mirror spike", WS_POPUP,
                                r.left, r.top, width, height, nullptr, nullptr, windowClass.hInstance, nullptr);
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);

    std::thread outputThread([&] {
        try {
            RunOutput(hwnd, width, height, output.adapter.get());
        } catch (const winrt::hresult_error& error) {
            Log("output failed hr=0x%08X", static_cast<unsigned>(error.code().value));
        }
    });
    outputThread.detach();

    try {
        if (capture == L"wgc") {
            StartWgc(source, outputMode.dmDisplayFrequency);
        } else {
            std::thread(RunDda, source).detach();
        }
    } catch (const winrt::hresult_error& error) {
        Log("capture start failed hr=0x%08X", static_cast<unsigned>(error.code().value));
        return Fail();
    }

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}
