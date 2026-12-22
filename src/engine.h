#pragma once
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstring>
#include <stdexcept>
#include <string>
using Microsoft::WRL::ComPtr;

inline void check(HRESULT hr, const char* what) { if (FAILED(hr)) throw std::runtime_error(what); }

// Bilateral block matching: prev(p-d) should equal cur(p+d) at the midpoint.
inline const char* kShader = R"(
Texture2D P:register(t0); Texture2D C:register(t1); Texture2D<float2> M:register(t2);
float4 vs(uint i:SV_VertexID):SV_Position{ return float4(float((i<<1)&2)*2-1, 1-float(i&2)*2, 0, 1); }
float3 L(Texture2D t,int2 p){ uint w,h; t.GetDimensions(w,h); return t.Load(int3(clamp(p,int2(0,0),int2(w,h)-1),0)).rgb; }
float cost(int2 c,int2 d){
  float s=0;
  [unroll] for(int y=0;y<4;y++) [unroll] for(int x=0;x<4;x++){ int2 p=c+int2(x,y)*2-3; s+=dot(abs(L(P,p-d)-L(C,p+d)),1.0/3); }
  return s/16+0.0001*length(float2(d));
}
float2 me(float4 q:SV_Position):SV_Target{
  int2 c=int2(q.xy)*8+4; int2 b=int2(0,0); float m=cost(c,b);
  [loop] for(int y=-5;y<=5;y++) [loop] for(int x=-5;x<=5;x++){ int2 d=int2(x,y)*4; float k=cost(c,d); if(k<m){m=k;b=d;} }
  int2 o=b;
  [loop] for(int v=-3;v<=3;v++) [loop] for(int u=-3;u<=3;u++){ int2 e=o+int2(u,v); float j=cost(c,e); if(j<m){m=j;b=e;} }
  return float2(b);
}
float4 mid(float4 q:SV_Position):SV_Target{
  int2 p=int2(q.xy); int2 d=int2(M.Load(int3(p/8,0)));
  float3 a=L(P,p-d), b=L(C,p+d);
  float bad=smoothstep(0.15,0.45,dot(abs(a-b),1.0/3));   // low confidence: keep real pixel
  return float4(lerp((a+b)*0.5, L(C,p), bad), 1);
}
)";

struct Interpolator {
  ComPtr<ID3D11DeviceContext> ctx;
  ComPtr<ID3D11VertexShader> vs;
  ComPtr<ID3D11PixelShader> me, mid;
  ComPtr<ID3D11RenderTargetView> mvRtv;
  ComPtr<ID3D11ShaderResourceView> mvSrv;
  UINT w = 0, h = 0;

  static ComPtr<ID3DBlob> compile(const char* entry, const char* target) {
    ComPtr<ID3DBlob> code, err;
    if (FAILED(D3DCompile(kShader, std::strlen(kShader), nullptr, nullptr, nullptr, entry, target,
                          D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err)))
      throw std::runtime_error(err ? std::string((const char*)err->GetBufferPointer()) : "shader compile");
    return code;
  }
  void init(ID3D11Device* dev, UINT width, UINT height) {
    w = width; h = height;
    dev->GetImmediateContext(&ctx);
    auto v = compile("vs", "vs_5_0"), a = compile("me", "ps_5_0"), b = compile("mid", "ps_5_0");
    check(dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &vs), "vs");
    check(dev->CreatePixelShader(a->GetBufferPointer(), a->GetBufferSize(), nullptr, &me), "me");
    check(dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &mid), "mid");
    D3D11_TEXTURE2D_DESC d{};
    d.Width = (w + 7) / 8; d.Height = (h + 7) / 8; d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R16G16_FLOAT; d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> mv;
    check(dev->CreateTexture2D(&d, nullptr, &mv), "motion texture");
    check(dev->CreateRenderTargetView(mv.Get(), nullptr, &mvRtv), "motion rtv");
    check(dev->CreateShaderResourceView(mv.Get(), nullptr, &mvSrv), "motion srv");
  }
  void pass(ID3D11PixelShader* ps, ID3D11RenderTargetView* out, UINT vw, UINT vh,
            ID3D11ShaderResourceView* a, ID3D11ShaderResourceView* b, ID3D11ShaderResourceView* c) {
    ID3D11ShaderResourceView* none[3] = {};
    ID3D11ShaderResourceView* in[3] = {a, b, c};
    D3D11_VIEWPORT vp{0, 0, (float)vw, (float)vh, 0, 1};
    ctx->PSSetShaderResources(0, 3, none);
    ctx->OMSetRenderTargets(1, &out, nullptr);
    ctx->RSSetViewports(1, &vp);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs.Get(), nullptr, 0);
    ctx->PSSetShader(ps, nullptr, 0);
    ctx->PSSetShaderResources(0, 3, in);
    ctx->Draw(3, 0);
    ctx->PSSetShaderResources(0, 3, none);
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
  }
  void run(ID3D11ShaderResourceView* prev, ID3D11ShaderResourceView* cur, ID3D11RenderTargetView* out) {
    pass(me.Get(), mvRtv.Get(), (w + 7) / 8, (h + 7) / 8, prev, cur, nullptr);
    pass(mid.Get(), out, w, h, prev, cur, mvSrv.Get());
  }
};
