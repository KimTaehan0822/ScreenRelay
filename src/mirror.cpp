#include <unknwn.h>  // C++/WinRT가 고전 COM 인터페이스를 쓰려면 먼저 와야 한다

#include "mirror.h"

#include <inspectable.h>
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <winrt/Windows.Security.Authorization.AppCapabilityAccess.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <thread>

using winrt::com_ptr;
namespace wgc = winrt::Windows::Graphics::Capture;
namespace wdx = winrt::Windows::Graphics::DirectX;

static std::mutex g_logMutex;
static std::filesystem::path g_logPath;

void SetAppLogPath(const std::filesystem::path& path) {
    std::lock_guard lock(g_logMutex);
    g_logPath = path;
}

void AppLog(const char* format, ...) {
    char line[512];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    std::lock_guard lock(g_logMutex);
    if (g_logPath.empty()) return;
    FILE* file = nullptr;
    if (_wfopen_s(&file, g_logPath.c_str(), L"a") != 0 || !file) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(file, "%04d-%02d-%02d %02d:%02d:%02d %s\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, line);
    fclose(file);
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
cbuffer Params : register(b0) { float scale; float peak; float toneMap; float pad; };
// core.cpp의 ToneMapMax와 같은 식이다. 바꿀 때는 둘 다 바꾼다
float ToneMapMax(float m, float p) {
    const float ks = 0.75;
    if (p <= 1 || m <= ks) return m;
    float t = (min(m, p) - ks) / (p - ks);
    float a = (p - ks) / (1 - ks);
    return ks + (1 - ks) * t * a / (1 + (a - 1) * t);
}
// HDR 원본(scRGB, 1.0 = 80니트)이면 scale = 80 / SDR 기준 흰색 × 밝기. OBS "SDR 강제"와 같은 계산에 밝기만 곱한다
float4 PsMain(VsOut i) : SV_Target {
    float3 c = source.Sample(linearSampler, i.uv).rgb * scale;
    float m = max(c.r, max(c.g, c.b));
    if (toneMap > 0.5 && m > 0.75) c *= ToneMapMax(m, peak) / m;  // 색 비율을 지키려고 가장 밝은 채널 기준으로 줄인다
    return float4(c, 1);
}
)";

static LRESULT CALLBACK OutputWndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;  // 클릭을 받아 버려서 게임이 포커스를 잃지 않게 한다
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

// DXGI 출력 중 GDI 이름이 같은 것을 찾는다
static bool FindOutput(const std::wstring& gdiName, com_ptr<IDXGIAdapter1>& adapter, com_ptr<IDXGIOutput>& output) {
    com_ptr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.put())))) return false;
    com_ptr<IDXGIAdapter1> a;
    for (UINT i = 0; factory->EnumAdapters1(i, a.put()) != DXGI_ERROR_NOT_FOUND; ++i) {
        com_ptr<IDXGIOutput> o;
        for (UINT j = 0; a->EnumOutputs(j, o.put()) != DXGI_ERROR_NOT_FOUND; ++j) {
            DXGI_OUTPUT_DESC desc{};
            o->GetDesc(&desc);
            if (gdiName == desc.DeviceName) {
                adapter = a;
                output = o;
                return true;
            }
            o = nullptr;
        }
        a = nullptr;
    }
    return false;
}

struct Mirror::Impl {
    com_ptr<ID3D11Device> device;
    com_ptr<ID3D11DeviceContext> ctx;
    std::mutex ctxMutex;  // 즉시 컨텍스트는 스레드 안전하지 않다
    com_ptr<ID3D11Texture2D> latest;
    com_ptr<ID3D11ShaderResourceView> latestSrv;
    UINT latestW = 0, latestH = 0;
    std::atomic<uint64_t> captured{0}, presented{0};
    std::atomic<uint32_t> captureFps{0}, outputFps{0};
    std::atomic<bool> lost{false}, stopping{false};
    std::atomic<uint64_t> generation{0};  // Stop마다 올린다. 늦게 도착한 이전 세션의 콜백을 걸러 낸다
    winrt::event_token frameToken{};
    uint32_t outputHz = 0;
    bool hdr = false;  // 원본 모니터 HDR이 켜져 있으면 FP16으로 받아 직접 SDR로 바꾼다
    std::atomic<float> sdrWhiteNits{80};
    std::atomic<uint32_t> brightnessPct{100};
    std::atomic<bool> toneMap{false};
    bool gpuPriority = false;  // UI 스레드에서만 바꾸고 쓴다 (Start, Stop과 같은 스레드)

    // 실험적 기능. 2026-11-16 시험에서는 출력 1% Low가 오히려 나빠졌다(110 → 56). 그래서 기본은 꺼짐
    void ApplyGpuPriority() {
        if (!device) return;
        const HRESULT hr = device.as<IDXGIDevice>()->SetGPUThreadPriority(gpuPriority ? 7 : 0);
        AppLog("gpu priority %d hr=0x%08X", gpuPriority ? 7 : 0, static_cast<unsigned>(hr));
    }
    float maxNits = 1000;  // 원본 모니터 최대 밝기. 톤 매핑에서 "가장 밝은 빛"으로 쓴다
    bool running = false;
    std::thread renderThread;
    HWND hwnd = nullptr;
    wgc::GraphicsCaptureItem item{nullptr};
    wgc::Direct3D11CaptureFramePool pool{nullptr};
    wgc::GraphicsCaptureSession session{nullptr};
    wdx::Direct3D11::IDirect3DDevice winrtDevice{nullptr};

    void StoreFrame(ID3D11Texture2D* frame, uint64_t gen);
    void StartCapture(HMONITOR monitor);
    void RenderLoop(UINT width, UINT height, com_ptr<IDXGIAdapter1> adapter, com_ptr<IDXGIOutput> output);
};

void Mirror::Impl::StoreFrame(ID3D11Texture2D* frame, uint64_t gen) {
    D3D11_TEXTURE2D_DESC desc{};
    frame->GetDesc(&desc);
    std::lock_guard lock(ctxMutex);
    if (stopping || !device || gen != generation) return;  // 이전 디바이스의 텍스처를 새 디바이스에 복사하면 안 된다
    if (!latest || desc.Width != latestW || desc.Height != latestH) {
        D3D11_TEXTURE2D_DESC copy{};
        copy.Width = desc.Width;
        copy.Height = desc.Height;
        copy.MipLevels = 1;
        copy.ArraySize = 1;
        copy.Format = desc.Format;
        copy.SampleDesc.Count = 1;
        copy.Usage = D3D11_USAGE_DEFAULT;
        copy.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        latest = nullptr;
        latestSrv = nullptr;
        winrt::check_hresult(device->CreateTexture2D(&copy, nullptr, latest.put()));
        winrt::check_hresult(device->CreateShaderResourceView(latest.get(), nullptr, latestSrv.put()));
        latestW = desc.Width;
        latestH = desc.Height;
        AppLog("capture size %ux%u", desc.Width, desc.Height);
    }
    ctx->CopyResource(latest.get(), frame);
    ++captured;
}

void Mirror::Impl::StartCapture(HMONITOR monitor) {
    auto interop = winrt::get_activation_factory<wgc::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
    winrt::check_hresult(interop->CreateForMonitor(monitor, winrt::guid_of<wgc::GraphicsCaptureItem>(), winrt::put_abi(item)));
    com_ptr<::IInspectable> inspectable;
    winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(device.as<IDXGIDevice>().get(), inspectable.put()));
    winrtDevice = inspectable.as<wdx::Direct3D11::IDirect3DDevice>();

    // Windows가 해 주는 HDR→SDR 변환은 영상의 밝은 부분이 하얗게 날아갔다. HDR이면 원본을 받아 셰이더에서 바꾼다
    const auto format = hdr ? wdx::DirectXPixelFormat::R16G16B16A16Float : wdx::DirectXPixelFormat::B8G8R8A8UIntNormalized;
    const auto size = item.Size();
    pool = wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(winrtDevice, format, 2, size);
    const uint64_t gen = generation;
    // 콜백은 다른 스레드에서 오므로 Stop이 바꾸는 멤버 대신 자기 복사본(디바이스, 크기)만 쓴다
    frameToken = pool.FrameArrived([this, format, gen, rtDevice = winrtDevice, poolSize = size](const wgc::Direct3D11CaptureFramePool& sender,
                                                                                               const auto&) mutable {
        try {
            auto frame = sender.TryGetNextFrame();
            if (!frame || stopping || gen != generation) return;
            auto content = frame.ContentSize();
            if (content.Width != poolSize.Width || content.Height != poolSize.Height) {
                poolSize = content;
                sender.Recreate(rtDevice, format, 2, content);
                return;
            }
            namespace interop = ::Windows::Graphics::DirectX::Direct3D11;
            com_ptr<ID3D11Texture2D> texture;
            winrt::check_hresult(frame.Surface().as<interop::IDirect3DDxgiInterfaceAccess>()->GetInterface(IID_PPV_ARGS(texture.put())));
            StoreFrame(texture.get(), gen);
        } catch (const winrt::hresult_error& error) {
            AppLog("capture frame failed hr=0x%08X", static_cast<unsigned>(error.code().value));
            if (gen == generation) lost = true;
        } catch (...) {
            AppLog("capture frame failed");
            if (gen == generation) lost = true;
        }
    });
    item.Closed([this, gen](const auto&, const auto&) {
        AppLog("capture item closed");
        if (gen == generation) lost = true;
    });

    session = pool.CreateCaptureSession(item);
    session.IsCursorCaptureEnabled(true);
    try {
        wgc::GraphicsCaptureAccess::RequestAccessAsync(wgc::GraphicsCaptureAccessKind::Borderless).get();
        session.IsBorderRequired(false);
    } catch (const winrt::hresult_error& error) {
        AppLog("border removal failed hr=0x%08X", static_cast<unsigned>(error.code().value));
    }
    try {
        // 기본값은 초당 약 60번으로 제한된다. 출력 주기보다 0.5ms 짧게 잡아 vsync 한 번을 놓치지 않게 한다
        session.MinUpdateInterval(winrt::Windows::Foundation::TimeSpan{10'000'000LL / outputHz - 5'000});
    } catch (const winrt::hresult_error& error) {
        AppLog("min update interval failed hr=0x%08X", static_cast<unsigned>(error.code().value));
    }
    session.StartCapture();
}

void Mirror::Impl::RenderLoop(UINT width, UINT height, com_ptr<IDXGIAdapter1> adapter, com_ptr<IDXGIOutput> output) {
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
    winrt::check_hresult(factory->CreateSwapChainForHwnd(device.get(), hwnd, &desc, nullptr, nullptr, swapChain1.put()));
    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    auto swapChain = swapChain1.as<IDXGISwapChain2>();
    swapChain->SetMaximumFrameLatency(1);
    winrt::handle waitable{swapChain->GetFrameLatencyWaitableObject()};  // 중간에 예외가 나도 닫히게 한다

    com_ptr<ID3D11Texture2D> backBuffer;
    winrt::check_hresult(swapChain->GetBuffer(0, IID_PPV_ARGS(backBuffer.put())));
    com_ptr<ID3D11RenderTargetView> rtv;
    // HDR이면 셰이더가 선형 값을 내므로 sRGB 뷰로 감마를 씌운다(1을 넘는 값은 여기서 잘린다)
    D3D11_RENDER_TARGET_VIEW_DESC rtvDesc{hdr ? DXGI_FORMAT_B8G8R8A8_UNORM_SRGB : DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_RTV_DIMENSION_TEXTURE2D};
    winrt::check_hresult(device->CreateRenderTargetView(backBuffer.get(), &rtvDesc, rtv.put()));
    D3D11_BUFFER_DESC paramsDesc{16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER};
    com_ptr<ID3D11Buffer> params;
    winrt::check_hresult(device->CreateBuffer(&paramsDesc, nullptr, params.put()));

    auto compile = [](const char* entry, const char* target) {
        com_ptr<ID3DBlob> code, errors;
        winrt::check_hresult(D3DCompile(kShader, sizeof(kShader) - 1, nullptr, nullptr, nullptr, entry, target, 0, 0, code.put(), errors.put()));
        return code;
    };
    auto vsCode = compile("VsMain", "vs_5_0");
    auto psCode = compile("PsMain", "ps_5_0");
    com_ptr<ID3D11VertexShader> vs;
    com_ptr<ID3D11PixelShader> ps;
    winrt::check_hresult(device->CreateVertexShader(vsCode->GetBufferPointer(), vsCode->GetBufferSize(), nullptr, vs.put()));
    winrt::check_hresult(device->CreatePixelShader(psCode->GetBufferPointer(), psCode->GetBufferSize(), nullptr, ps.put()));
    D3D11_SAMPLER_DESC samplerDesc{};
    samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    samplerDesc.AddressU = samplerDesc.AddressV = samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
    com_ptr<ID3D11SamplerState> sampler;
    winrt::check_hresult(device->CreateSamplerState(&samplerDesc, sampler.put()));

    const float clear[4] = {0, 0, 0, 1};
    uint64_t lastCaptured = 0, lastPresented = 0, minuteCaptured = 0, minutePresented = 0, missed = 0;
    DXGI_FRAME_STATISTICS previous{};
    bool hasPrevious = false;
    ULONGLONG nextSecond = GetTickCount64() + 1000, nextMinute = GetTickCount64() + 60'000;

    while (!stopping) {
        // 캡처보드 쪽 디스플레이의 갱신 신호 하나에만 맞춰 그린다.
        // - MPO가 꺼져 있으면 프레임 대기 신호가 게임 모니터 박자(예: 360Hz)로 와서, 그것만 따르면 대부분 버려졌다(v0.2.1).
        // - 두 신호를 다 기다리면 MPO가 켜져 있을 때 둘이 같은 순간에 와서 갱신을 하나씩 건너뛰었다(v0.2.3, 60Hz).
        const bool paced = SUCCEEDED(output->WaitForVBlank());
        // 갱신 신호를 못 쓰면 프레임 대기 신호로 간다. 쓰면 쌓인 신호만 비운다
        WaitForSingleObjectEx(waitable.get(), paced ? 0 : 100, TRUE);
        HRESULT hr;
        {
            std::lock_guard lock(ctxMutex);
            if (!hdr && latest && latestW == width && latestH == height) {
                ctx->CopyResource(backBuffer.get(), latest.get());  // 같은 크기면 스케일링 없이 복사
            } else {
                ID3D11RenderTargetView* targets[] = {rtv.get()};
                ctx->OMSetRenderTargets(1, targets, nullptr);
                ctx->ClearRenderTargetView(rtv.get(), clear);
                if (latest) {
                    RectF box = ComputeLetterbox(latestW, latestH, width, height);
                    D3D11_VIEWPORT viewport{box.x, box.y, box.w, box.h, 0, 1};
                    ctx->RSSetViewports(1, &viewport);
                    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    ctx->VSSetShader(vs.get(), nullptr, 0);
                    ctx->PSSetShader(ps.get(), nullptr, 0);
                    ID3D11ShaderResourceView* views[] = {latestSrv.get()};
                    ID3D11SamplerState* samplers[] = {sampler.get()};
                    ctx->PSSetShaderResources(0, 1, views);
                    ctx->PSSetSamplers(0, 1, samplers);
                    float values[4] = {1.f, 0.f, 0.f, 0.f};  // 원본 HDR이 꺼져 있으면 밝기와 톤 매핑을 쓰지 않는다
                    if (hdr) {
                        values[0] = 80.f / std::max(sdrWhiteNits.load(), 1.f) * brightnessPct.load() / 100.f;
                        values[1] = maxNits * values[0] / 80.f;
                        values[2] = toneMap ? 1.f : 0.f;
                    }
                    ctx->UpdateSubresource(params.get(), 0, nullptr, values, 0, 0);
                    ID3D11Buffer* buffers[] = {params.get()};
                    ctx->PSSetConstantBuffers(0, 1, buffers);
                    ctx->Draw(3, 0);
                    ID3D11ShaderResourceView* none[] = {nullptr};
                    ctx->PSSetShaderResources(0, 1, none);
                }
            }
            // 갱신 신호를 이미 기다렸으면 바로 넘긴다. Present(1)은 화면 합성 박자(360Hz)를 한 번 더 기다려 120장을 못 채웠다(84장)
            hr = swapChain->Present(paced ? 0 : 1, 0);
        }
        if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
            AppLog("present failed hr=0x%08X", static_cast<unsigned>(hr));
            lost = true;
            break;
        }
        ++presented;

        const ULONGLONG now = GetTickCount64();
        if (now < nextSecond) continue;
        nextSecond = now + 1000;
        const uint64_t c = captured.load(), p = presented.load();
        captureFps = static_cast<uint32_t>(c - lastCaptured);
        outputFps = static_cast<uint32_t>(p - lastPresented);
        lastCaptured = c;
        lastPresented = p;
        DXGI_FRAME_STATISTICS stats{};
        if (SUCCEEDED(swapChain->GetFrameStatistics(&stats))) {
            // 이전 값이 있을 때만 센다. 시험 버전은 첫 값을 0과 비교해 터무니없는 수가 나왔다
            if (hasPrevious) {
                const int64_t refreshes = static_cast<int64_t>(stats.PresentRefreshCount) - previous.PresentRefreshCount;
                const int64_t presents = static_cast<int64_t>(stats.PresentCount) - previous.PresentCount;
                if (refreshes > presents && refreshes < 1000) missed += refreshes - presents;
            }
            previous = stats;
            hasPrevious = true;
        } else {
            hasPrevious = false;
        }
        if (now >= nextMinute) {
            nextMinute = now + 60'000;
            AppLog("captured/s=%.1f presented/s=%.1f missed=%llu", (c - minuteCaptured) / 60.0, (p - minutePresented) / 60.0, missed);
            minuteCaptured = c;
            minutePresented = p;
        }
    }
}

Mirror::Mirror() : impl_(std::make_unique<Impl>()) {}

Mirror::~Mirror() { Stop(); }

bool Mirror::Start(const DisplayInfo& source, const DisplayInfo& output) {
    Stop();
    auto& m = *impl_;
    com_ptr<IDXGIAdapter1> sourceAdapter, outputAdapter;
    com_ptr<IDXGIOutput> sourceOutput, outputOutput;
    if (!FindOutput(source.gdiName, sourceAdapter, sourceOutput) || !FindOutput(output.gdiName, outputAdapter, outputOutput)) {
        AppLog("display not found source=%ls output=%ls", source.gdiName.c_str(), output.gdiName.c_str());
        return false;
    }
    DXGI_ADAPTER_DESC1 a{}, b{};
    sourceAdapter->GetDesc1(&a);
    outputAdapter->GetDesc1(&b);
    if (memcmp(&a.AdapterLuid, &b.AdapterLuid, sizeof(LUID)) != 0) {
        AppLog("source and output are on different GPUs");
        return false;
    }
    DXGI_OUTPUT_DESC sourceDesc{};
    sourceOutput->GetDesc(&sourceDesc);
    m.maxNits = 1000;
    if (auto output6 = sourceOutput.try_as<IDXGIOutput6>()) {
        DXGI_OUTPUT_DESC1 desc1{};
        if (SUCCEEDED(output6->GetDesc1(&desc1)) && desc1.MaxLuminance > 0) m.maxNits = desc1.MaxLuminance;
    }

    m.lost = false;
    m.stopping = false;
    m.captured = 0;
    m.presented = 0;
    auto mode = CurrentMode(output.gdiName);
    m.outputHz = mode && mode->dmFrequency > 1 ? mode->dmFrequency : 60;
    m.hdr = source.hdrOn;
    m.sdrWhiteNits = source.sdrWhiteNits;
    try {
        D3D_FEATURE_LEVEL level{};
        winrt::check_hresult(D3D11CreateDevice(sourceAdapter.get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                               D3D11_SDK_VERSION, m.device.put(), &level, m.ctx.put()));
        m.ApplyGpuPriority();

        static const bool registered = [] {
            WNDCLASSW windowClass{};
            windowClass.lpfnWndProc = OutputWndProc;
            windowClass.hInstance = GetModuleHandleW(nullptr);
            windowClass.lpszClassName = L"ScreenRelay-output";
            windowClass.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
            windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            return RegisterClassW(&windowClass) != 0;
        }();
        (void)registered;
        const RECT& r = output.rect;
        const UINT width = r.right - r.left, height = r.bottom - r.top;
        m.hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"ScreenRelay-output", L"ScreenRelay", WS_POPUP, r.left, r.top,
                                 width, height, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!m.hwnd) winrt::throw_last_error();
        ShowWindow(m.hwnd, SW_SHOWNOACTIVATE);

        m.StartCapture(sourceDesc.Monitor);
        m.renderThread = std::thread([&m, width, height, outputAdapter, outputOutput] {
            try {
                m.RenderLoop(width, height, outputAdapter, outputOutput);
            } catch (const winrt::hresult_error& error) {
                AppLog("output failed hr=0x%08X", static_cast<unsigned>(error.code().value));
                m.lost = true;
            } catch (...) {  // 무인으로 도는 프로그램이 std::terminate로 꺼지지 않게 한다
                AppLog("output failed");
                m.lost = true;
            }
        });
    } catch (const winrt::hresult_error& error) {
        AppLog("start failed hr=0x%08X", static_cast<unsigned>(error.code().value));
        m.running = true;  // Stop이 만든 것을 모두 정리하게 한다
        Stop();
        return false;
    } catch (...) {
        AppLog("start failed");
        m.running = true;
        Stop();
        return false;
    }
    m.running = true;
    AppLog("started %ls -> %ls @ %uHz hdr=%d sdrWhite=%.0f maxNits=%.0f brightness=%u tonemap=%d", source.friendlyName.c_str(),
           output.friendlyName.c_str(), m.outputHz, m.hdr, source.sdrWhiteNits, m.maxNits, m.brightnessPct.load(), m.toneMap.load());
    return true;
}

void Mirror::Stop() {
    auto& m = *impl_;
    if (!m.running) return;
    m.stopping = true;
    ++m.generation;  // 이후에 도착하는 이전 세션 콜백은 모두 무시된다
    try {
        if (m.pool && m.frameToken) m.pool.FrameArrived(m.frameToken);  // 새 콜백이 들어오지 않게 먼저 해제한다
        if (m.session) m.session.Close();
        if (m.pool) m.pool.Close();
    } catch (const winrt::hresult_error&) {
    }
    m.frameToken = {};
    m.session = nullptr;
    m.pool = nullptr;
    m.item = nullptr;
    if (m.renderThread.joinable()) m.renderThread.join();
    {
        std::lock_guard lock(m.ctxMutex);
        m.latest = nullptr;
        m.latestSrv = nullptr;
        m.latestW = m.latestH = 0;
        m.winrtDevice = nullptr;
        m.ctx = nullptr;
        m.device = nullptr;
    }
    if (m.hwnd) DestroyWindow(m.hwnd);
    m.hwnd = nullptr;
    m.captureFps = 0;
    m.outputFps = 0;
    m.running = false;
}

bool Mirror::IsRunning() const { return impl_->running && !impl_->lost; }
bool Mirror::IsLost() const { return impl_->running && impl_->lost; }
uint32_t Mirror::CaptureFps() const { return impl_->captureFps; }
uint32_t Mirror::OutputFps() const { return impl_->outputFps; }
uint32_t Mirror::OutputHz() const { return impl_->outputHz; }
void Mirror::SetSdrWhiteNits(float nits) { impl_->sdrWhiteNits = nits; }
void Mirror::SetBrightness(uint32_t pct) { impl_->brightnessPct = pct; }
void Mirror::SetToneMap(bool on) { impl_->toneMap = on; }
void Mirror::SetGpuPriority(bool on) {
    impl_->gpuPriority = on;
    impl_->ApplyGpuPriority();  // 돌고 있으면 바로 적용, 아니면 다음 Start 때 적용
}
