// D3D11 offscreen comparison. Each call owns a fresh device and a single input.
// No capture, desktop window, swap chain, or driver state changes.
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <cstring>

using Microsoft::WRL::ComPtr;

static void check(HRESULT hr) {
    if (FAILED(hr)) throw hr;
}

// Buffer sizes in bytes: input 2592*1472*4, output 2*3840*2160*4, times 16*8.
extern "C" __declspec(dllexport) HRESULT render(
    const BYTE* input, BYTE* output, double* times, int first, int x, int y,
    const BYTE* baseline, int n0, const BYTE* candidate, int n1) try {
    if (x < 0 || x > 32 || y < 0 || y > 32 || first < 0 || first > 1 ||
        !input || !output || !times || !baseline || !candidate || n0 <= 0 || n1 <= 0)
        return E_INVALIDARG;

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
                            D3D11_SDK_VERSION, &device, nullptr, &ctx));
    ComPtr<ID3D11ComputeShader> shaders[2];
    check(device->CreateComputeShader(baseline, n0, nullptr, &shaders[0]));
    check(device->CreateComputeShader(candidate, n1, nullptr, &shaders[1]));

    D3D11_TEXTURE2D_DESC texture{2592, 1472, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM,
        {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE};
    D3D11_SUBRESOURCE_DATA pixels{input, 2592*4, 0};
    ComPtr<ID3D11Texture2D> source, target, staging;
    check(device->CreateTexture2D(&texture, &pixels, &source));
    ComPtr<ID3D11ShaderResourceView> srv;
    check(device->CreateShaderResourceView(source.Get(), nullptr, &srv));
    texture.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texture.Width = 3840;
    texture.Height = 2160;
    texture.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS;
    check(device->CreateTexture2D(&texture, nullptr, &target));
    ComPtr<ID3D11RenderTargetView> rtv;
    check(device->CreateRenderTargetView(target.Get(), nullptr, &rtv));
    texture.BindFlags = 0;
    texture.Usage = D3D11_USAGE_STAGING;
    texture.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    check(device->CreateTexture2D(&texture, nullptr, &staging));

    int region[] = {x, y, 2560, 1440};
    D3D11_SUBRESOURCE_DATA constants{region, 0, 0};
    D3D11_BUFFER_DESC desc{16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER};
    ComPtr<ID3D11Buffer> cb;
    check(device->CreateBuffer(&desc, &constants, &cb));
    ComPtr<ID3D11UnorderedAccessView> uav;
    check(device->CreateUnorderedAccessView(target.Get(), nullptr, &uav));
    ctx->CSSetUnorderedAccessViews(0, 1, uav.GetAddressOf(), nullptr);
    ctx->CSSetShaderResources(0, 1, srv.GetAddressOf());
    ctx->CSSetConstantBuffers(0, 1, cb.GetAddressOf());

    constexpr int count = 16;
    ComPtr<ID3D11Query> frequency, start[count], end[count];
    D3D11_QUERY_DESC query{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
    check(device->CreateQuery(&query, &frequency));
    query.Query = D3D11_QUERY_TIMESTAMP;
    for (int i = 0; i < count; ++i) {
        check(device->CreateQuery(&query, &start[i]));
        check(device->CreateQuery(&query, &end[i]));
    }
    auto draw = [&](int k) {
        ctx->CSSetShader(shaders[k].Get(), nullptr, 0);
        ctx->Dispatch(3840/8, 2160/16, 1);
    };
    for (int i = 0; i < 4; ++i) draw(i & 1);
    ctx->Begin(frequency.Get());
    for (int i = 0; i < count; ++i) {
        const int k = first ^ ((i ^ (i >> 1)) & 1);  // ABBA or BAAB
        ctx->End(start[i].Get());
        draw(k);
        ctx->End(end[i].Get());
    }
    ctx->End(frequency.Get());

    // Independent, untimed draws. Clear alpha to detect partially written outputs.
    constexpr int pitch = 3840*4;
    for (int k = 0; k < 2; ++k) {
        float clear[4]{};
        ctx->ClearUnorderedAccessViewFloat(uav.Get(), clear);
        draw(k);
        ctx->CopyResource(staging.Get(), target.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped));
        for (int row = 0; row < 2160; ++row) {
            std::memcpy(output + (k*2160 + row)*pitch,
                        static_cast<const BYTE*>(mapped.pData) + row*mapped.RowPitch, pitch);
        }
        ctx->Unmap(staging.Get(), 0);
    }

    auto get = [&](ID3D11Query* q, auto& value) {
        const ULONGLONG deadline = GetTickCount64() + 5000;
        HRESULT status;
        while ((status = ctx->GetData(q, &value, sizeof(value), 0)) == S_FALSE) {
            if (GetTickCount64() >= deadline) throw HRESULT_FROM_WIN32(ERROR_TIMEOUT);
            Sleep(1);
        }
        check(status);
    };
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT hz{};
    get(frequency.Get(), hz);
    if (hz.Disjoint || !hz.Frequency) return E_FAIL;
    for (int i = 0; i < count; ++i) {
        UINT64 a{}, b{};
        get(start[i].Get(), a);
        get(end[i].Get(), b);
        if (b <= a) return E_FAIL;
        times[i] = 1000.0*(b-a)/hz.Frequency;
    }
    return S_OK;
} catch (HRESULT hr) {
    return hr;
}
