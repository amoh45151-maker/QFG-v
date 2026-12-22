#include <windows.h>
#include <unknwn.h>
#include <dxgi1_2.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <algorithm>
#include <cstdio>
#include "engine.h"
namespace wgc = winrt::Windows::Graphics::Capture;
namespace wgd = winrt::Windows::Graphics::DirectX;

static HWND g_target;
static bool g_new, g_on = true;

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
  if (m == WM_HOTKEY) {
    if (w == 1) { HWND f = GetForegroundWindow(); if (f && f != h) { g_target = f; g_new = true; } }
    else g_on = !g_on;
    return 0;
  }
  if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
  return DefWindowProcW(h, m, w, l);
}
static long long now100ns() {
  LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f);
  return c.QuadPart / f.QuadPart * 10000000 + c.QuadPart % f.QuadPart * 10000000 / f.QuadPart;
}
static void napFor(HANDLE t, long long d) {
  if (d <= 0) return;
  LARGE_INTEGER due; due.QuadPart = -d;
  if (t && SetWaitableTimer(t, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(t, 100);
  else Sleep((DWORD)(d / 10000));
}

static void run(HINSTANCE inst) {
  winrt::init_apartment();
  ComPtr<ID3D11Device> dev; ComPtr<ID3D11DeviceContext> ctx;
  check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                          nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx), "D3D11 hardware device");
  ComPtr<IDXGIDevice> dxgi; check(dev.As(&dxgi), "DXGI device");
  ComPtr<IDXGIAdapter> ad; check(dxgi->GetAdapter(&ad), "adapter");
  DXGI_ADAPTER_DESC info{}; ad->GetDesc(&info);
  ComPtr<IDXGIFactory2> fac; check(ad->GetParent(IID_PPV_ARGS(&fac)), "factory");
  wgd::Direct3D11::IDirect3DDevice rtDev{nullptr};
  check(CreateDirect3D11DeviceFromDXGIDevice(dxgi.Get(),
        reinterpret_cast<::IInspectable**>(winrt::put_abi(rtDev))), "WinRT device");

  WNDCLASSW wc{};
  wc.lpfnWndProc = proc; wc.hInstance = inst; wc.lpszClassName = L"QFG";
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  RegisterClassW(&wc);
  const wchar_t* idle = L"QFG - focus a game window and press Ctrl+Alt+Q";
  HWND win = CreateWindowW(L"QFG", idle, WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                           CW_USEDEFAULT, CW_USEDEFAULT, 960, 540, nullptr, nullptr, inst, nullptr);
  if (!win || !RegisterHotKey(win, 1, MOD_CONTROL | MOD_ALT, 'Q') || !RegisterHotKey(win, 2, MOD_CONTROL | MOD_ALT, 'F'))
    throw std::runtime_error("Window or hotkey registration failed (is QFG already running?)");

  wgc::GraphicsCaptureItem item{nullptr};
  wgc::Direct3D11CaptureFramePool pool{nullptr};
  wgc::GraphicsCaptureSession session{nullptr};
  winrt::Windows::Graphics::SizeInt32 size{};
  const auto fmt = wgd::DirectXPixelFormat::B8G8R8A8UIntNormalized;
  ComPtr<IDXGISwapChain1> swap;
  ComPtr<ID3D11Texture2D> tex[2];
  ComPtr<ID3D11ShaderResourceView> srv[2];
  Interpolator fg;
  int cur = 0, history = 0;

  auto resize = [&](winrt::Windows::Graphics::SizeInt32 s) {
    size = s; history = 0; ctx->ClearState();
    D3D11_TEXTURE2D_DESC d{};
    d.Width = s.Width; d.Height = s.Height; d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    for (int i = 0; i < 2; i++) {
      check(dev->CreateTexture2D(&d, nullptr, tex[i].ReleaseAndGetAddressOf()), "frame texture");
      check(dev->CreateShaderResourceView(tex[i].Get(), nullptr, srv[i].ReleaseAndGetAddressOf()), "frame srv");
    }
    fg.init(dev.Get(), s.Width, s.Height);
    if (swap) { check(swap->ResizeBuffers(0, s.Width, s.Height, DXGI_FORMAT_UNKNOWN, 0), "resize"); return; }
    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = s.Width; sd.Height = s.Height; sd.Format = d.Format; sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 2;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; sd.Scaling = DXGI_SCALING_STRETCH;
    check(fac->CreateSwapChainForHwnd(dev.Get(), win, &sd, nullptr, nullptr, &swap), "swapchain");
  };
  auto stop = [&] {
    if (session) session.Close();
    if (pool) pool.Close();
    session = nullptr; pool = nullptr; item = nullptr;
  };

  ComPtr<ID3D11Query> qd, q0, q1;
  D3D11_QUERY_DESC qdesc{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
  check(dev->CreateQuery(&qdesc, &qd), "query");
  qdesc.Query = D3D11_QUERY_TIMESTAMP;
  check(dev->CreateQuery(&qdesc, &q0), "query"); check(dev->CreateQuery(&qdesc, &q1), "query");

  HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
  long long last = 0, interval = 166667, tick = now100ns();
  int native = 0, shown = 0;
  double gpuMs = -1, ageMs = 0;
  bool pending = false;
  MSG msg{};

  while (msg.message != WM_QUIT) {
    if (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); continue; }
    if (g_new) {
      g_new = false; stop(); last = 0;
      auto interop = winrt::get_activation_factory<wgc::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
      if (FAILED(interop->CreateForWindow(g_target, winrt::guid_of<wgc::IGraphicsCaptureItem>(), winrt::put_abi(item)))) {
        SetWindowTextW(win, L"QFG - this window cannot be captured"); continue;
      }
      resize(item.Size());
      pool = wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(rtDev, fmt, 2, size);
      session = pool.CreateCaptureSession(item);
      session.StartCapture();
    }
    if (pool && !IsWindow(g_target)) { stop(); SetWindowTextW(win, idle); }

    if (pending) {
      D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj; UINT64 a, b;
      if (ctx->GetData(qd.Get(), &dj, sizeof dj, 0) == S_OK && ctx->GetData(q0.Get(), &a, sizeof a, 0) == S_OK &&
          ctx->GetData(q1.Get(), &b, sizeof b, 0) == S_OK) {
        if (!dj.Disjoint) gpuMs = (b - a) * 1000.0 / dj.Frequency;
        pending = false;
      }
    }
    if (long long n = now100ns(); n - tick >= 10000000) {
      double s = (n - tick) / 1e7;
      wchar_t gpu[32] = L"n/a", title[400];
      if (g_on && gpuMs >= 0) swprintf_s(gpu, L"%.2f ms", gpuMs);
      swprintf_s(title, L"QFG | %s (%zu MB) | FG %s | captured %.0f fps | presented %.0f fps | GPU %s | capture age %.1f ms",
                 info.Description, info.DedicatedVideoMemory >> 20, g_on ? L"ON" : L"OFF", native / s, shown / s, gpu, ageMs);
      if (pool) SetWindowTextW(win, title);
      tick = n; native = shown = 0;
    }

    wgc::Direct3D11CaptureFrame frame{nullptr};
    if (pool) while (auto next = pool.TryGetNextFrame()) frame = next;   // keep newest only
    if (!frame) { napFor(timer, 10000); continue; }

    auto cs = frame.ContentSize();
    if (cs.Width != size.Width || cs.Height != size.Height) {
      frame.Close();
      if (cs.Width > 0 && cs.Height > 0) { resize(cs); pool.Recreate(rtDev, fmt, 2, size); }
      continue;
    }
    ComPtr<ID3D11Texture2D> src;
    auto access = frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
    check(access->GetInterface(IID_PPV_ARGS(&src)), "capture surface");
    long long t = frame.SystemRelativeTime().count();
    ageMs = (now100ns() - t) / 10000.0;
    if (last && t > last) interval = (interval * 7 + std::min<long long>(t - last, 500000)) / 8;
    last = t; cur ^= 1;
    ctx->CopyResource(tex[cur].Get(), src.Get());
    frame.Close(); ++native;
    if (history < 2) ++history;

    ComPtr<ID3D11Texture2D> back; check(swap->GetBuffer(0, IID_PPV_ARGS(&back)), "backbuffer");
    if (g_on && history == 2) {
      ComPtr<ID3D11RenderTargetView> rtv; check(dev->CreateRenderTargetView(back.Get(), nullptr, &rtv), "rtv");
      bool timed = !pending;
      if (timed) { ctx->Begin(qd.Get()); ctx->End(q0.Get()); }
      fg.run(srv[cur ^ 1].Get(), srv[cur].Get(), rtv.Get());
      if (timed) { ctx->End(q1.Get()); ctx->End(qd.Get()); pending = true; }
      long long start = now100ns();
      check(swap->Present(1, 0), "present"); ++shown;
      napFor(timer, start + interval / 2 - now100ns());
    }
    ctx->CopyResource(back.Get(), tex[cur].Get());
    check(swap->Present(1, 0), "present"); ++shown;
  }
  stop();
  if (timer) CloseHandle(timer);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  try { run(inst); return 0; }
  catch (const std::exception& e) { MessageBoxA(nullptr, e.what(), "QFG", MB_ICONERROR); }
  catch (const winrt::hresult_error& e) { MessageBoxW(nullptr, e.message().c_str(), L"QFG", MB_ICONERROR); }
  return 1;
}
