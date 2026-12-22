// SYNTHETIC test (WARP software GPU): noise image shifted 8 px; the midpoint must be shifted 4 px.
#include "engine.h"
#include <cstdio>
#include <cstdlib>
#include <vector>

static unsigned noise(int x, int y) {
  unsigned h = unsigned(x) * 73856093u ^ unsigned(y) * 19349663u;
  h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
  return h & 255;
}
int main() {
  try {
    ComPtr<ID3D11Device> dev; ComPtr<ID3D11DeviceContext> ctx;
    check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx), "WARP");
    const int N = 128;
    auto make = [&](int shift, UINT bind) {
      std::vector<unsigned> px(N * N);
      for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) px[y * N + x] = noise(x - shift, y) * 0x010101u | 0xFF000000u;
      D3D11_TEXTURE2D_DESC d{N, N, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, bind, 0, 0};
      D3D11_SUBRESOURCE_DATA init{px.data(), N * 4, 0};
      ComPtr<ID3D11Texture2D> t; check(dev->CreateTexture2D(&d, &init, &t), "texture");
      return t;
    };
    auto a = make(0, D3D11_BIND_SHADER_RESOURCE), b = make(8, D3D11_BIND_SHADER_RESOURCE);
    auto out = make(0, D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11ShaderResourceView> sa, sb; ComPtr<ID3D11RenderTargetView> rtv;
    check(dev->CreateShaderResourceView(a.Get(), nullptr, &sa), "srv");
    check(dev->CreateShaderResourceView(b.Get(), nullptr, &sb), "srv");
    check(dev->CreateRenderTargetView(out.Get(), nullptr, &rtv), "rtv");
    Interpolator fg; fg.init(dev.Get(), N, N); fg.run(sa.Get(), sb.Get(), rtv.Get());

    D3D11_TEXTURE2D_DESC d; out->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> read; check(dev->CreateTexture2D(&d, nullptr, &read), "staging");
    ctx->CopyResource(read.Get(), out.Get());
    D3D11_MAPPED_SUBRESOURCE m; check(ctx->Map(read.Get(), 0, D3D11_MAP_READ, 0, &m), "map");
    double err = 0;
    for (int y = 32; y < 96; y++)
      for (int x = 32; x < 96; x++)
        err += std::abs(int(((const unsigned char*)m.pData)[y * m.RowPitch + x * 4]) - int(noise(x - 4, y)));
    ctx->Unmap(read.Get(), 0);
    err /= 64 * 64;
    std::printf("mean absolute error: %.3f (limit 2)\n", err);
    return err < 2 ? 0 : 1;
  } catch (const std::exception& e) { std::printf("FAILED: %s\n", e.what()); return 1; }
}
