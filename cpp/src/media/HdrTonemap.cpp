#include "HdrCaptureState.hpp"

#ifdef _WIN32
#include <d3dcompiler.h>

#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <vector>

namespace lr::media
{
    namespace
    {
        using Microsoft::WRL::ComPtr;

        constexpr char CaptureShader[] = R"HLSL(
struct Vertex {
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
};
Vertex vertex(uint id : SV_VertexID) {
    Vertex output;
    output.uv = float2((id << 1) & 2, id & 2);
    output.position = float4(output.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return output;
}
Texture2D screen : register(t0);
SamplerState bilinear : register(s0);
float4 pq(Vertex input) : SV_TARGET {
    // WGC scRGB is linear BT.709 with 1.0 = 80 cd/m². PQ uses a 10,000 cd/m² scale.
    const float3x3 to2020 = float3x3(0.627404, 0.329283, 0.043313,
                                    0.069097, 0.919540, 0.011362,
                                    0.016391, 0.088013, 0.895595);
    float3 nits = saturate(mul(to2020, screen.Sample(bilinear, input.uv).rgb) * 0.008);
    float3 power = pow(nits, 0.1593017578125);
    return float4(pow((0.8359375 + 18.8515625 * power) / (1.0 + 18.6875 * power), 78.84375), 1);
}
cbuffer DisplayParameters : register(b0) { float scRgbPerWhite; }
float4 sdr(Vertex input) : SV_TARGET {
    float3 rgb = max(0.0, screen.Sample(bilinear, input.uv).rgb) / scRgbPerWhite;
    float luminance = dot(rgb, float3(0.2126, 0.7152, 0.0722));
    // 保留 0..0.99 标准 SDR 桌面亮度线性直通（#FFFFFF/#FAFAFA/#F3F3F3/#D6D6D6 误差 ≤1 级），仅对超白 HDR 高光做平滑压缩。
    float mapped = luminance <= 0.99 ? luminance : 0.99 + 0.01 * (1.0 - exp(-100.0 * (luminance - 0.99)));
    rgb = saturate(rgb * (mapped / max(luminance, 0.00001)));
    float3 srgb = lerp(12.92 * rgb, 1.055 * pow(rgb, 1.0 / 2.4) - 0.055, step(0.0031308, rgb));
    return float4(srgb, 1);
}
)HLSL";

        constexpr char CursorOverlayShader[] = R"HLSL(
cbuffer CursorRect : register(b0) {
    float4 DstRectPx; // x0, y0, x1, y1 in destination pixels
    float4 FrameAndCursor; // frameW, frameH, cursorW, cursorH
};
struct CursorVertex {
    float4 Pos : SV_POSITION;
    float2 CurPx : TEXCOORD0;
};
CursorVertex cursor_vs(uint Id : SV_VertexID) {
    float2 Corner = float2(Id & 1u, (Id >> 1u) & 1u);
    float2 Px = lerp(DstRectPx.xy, DstRectPx.zw, Corner);
    float2 Ndc = float2((Px.x / FrameAndCursor.x) * 2.0 - 1.0,
                        1.0 - (Px.y / FrameAndCursor.y) * 2.0);
    CursorVertex Out;
    Out.Pos = float4(Ndc, 0.0, 1.0);
    Out.CurPx = Corner * FrameAndCursor.zw;
    return Out;
}
Texture2D DesktopTex : register(t0);
Texture2D CursorColorTex : register(t1);
Texture2D<float> CursorModeTex : register(t2);
float4 cursor_ps(CursorVertex Input) : SV_TARGET {
    int2 FrameMax = int2(FrameAndCursor.xy) - int2(1, 1);
    int2 CurMax = int2(FrameAndCursor.zw) - int2(1, 1);
    int2 DstCoord = clamp(int2(floor(Input.Pos.xy)), int2(0, 0), FrameMax);
    int2 CurCoord = clamp(int2(floor(Input.CurPx)), int2(0, 0), CurMax);
    float Mode = CursorModeTex.Load(int3(CurCoord, 0));
    if (Mode > 0.125 && Mode < 0.375) {
        discard;
    }
    float4 Bg = DesktopTex.Load(int3(DstCoord, 0));
    float4 Cur = CursorColorTex.Load(int3(CurCoord, 0));
    if (Mode <= 0.125) {
        return float4(Cur.rgb, 1.0);
    }
    if (Mode < 0.625) {
        return float4(1.0 - Bg.rgb, 1.0);
    }
    if (Mode < 0.875) {
        return float4(lerp(Bg.rgb, Cur.rgb, Cur.a), 1.0);
    }
    uint3 BgU = uint3(round(saturate(Bg.rgb) * 255.0));
    uint3 CurU = uint3(round(saturate(Cur.rgb) * 255.0));
    return float4(float3(BgU ^ CurU) / 255.0, 1.0);
}
)HLSL";

        [[nodiscard]] auto CompileShaderSource(const char* Source, std::size_t Length,
            const char* Entry, const char* Profile)
            -> ComPtr<ID3DBlob>
        {
            ComPtr<ID3DBlob> Result;
            detail::RequireHresult(D3DCompile(Source, Length, nullptr, nullptr, nullptr, Entry, Profile,
                D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, Result.GetAddressOf(), nullptr));
            return Result;
        }

        [[nodiscard]] auto CompileShader(const char* Entry, const char* Profile)
            -> ComPtr<ID3DBlob>
        {
            return CompileShaderSource(CaptureShader, sizeof(CaptureShader) - 1, Entry, Profile);
        }
    } // namespace

    auto WgcCapture::CaptureState::CaptureCaps() const
        -> detail::CapsPtr
    {
        detail::CapsPtr Caps(gst_video_info_to_caps(&Layout));
        gst_caps_set_features(Caps.get(), 0,
            gst_caps_features_new(GST_CAPS_FEATURE_MEMORY_D3D11_MEMORY, nullptr));
        return Caps;
    }

    auto WgcCapture::CaptureState::RebuildPoolAndCaps(GstElement* Pipeline)
        -> void
    {
        const bool Hdr = Config.Color == VideoColor::Hdr10;
        gst_video_info_set_format(&Layout, Hdr ? GST_VIDEO_FORMAT_RGB10A2_LE : GST_VIDEO_FORMAT_BGRA,
            SourceHdr ? Config.MaxWidth : static_cast<unsigned>(Dimensions.Width),
            SourceHdr ? Config.MaxHeight : static_cast<unsigned>(Dimensions.Height));
        Layout.fps_n = static_cast<gint>(Config.Fps);
        Layout.fps_d = 1;
        if (Hdr)
        {
            Layout.colorimetry = {GST_VIDEO_COLOR_RANGE_0_255, GST_VIDEO_COLOR_MATRIX_RGB,
                GST_VIDEO_TRANSFER_SMPTE2084, GST_VIDEO_COLOR_PRIMARIES_BT2020};
        }
        else
        {
            gst_video_colorimetry_from_string(&Layout.colorimetry, "sRGB");
        }
        auto Caps = CaptureCaps();
        {
            std::scoped_lock PushGuard(PushMutex);
            gst_app_src_set_caps(Source.get(), Caps.get());
        }

        if (Buffers)
        {
            gst_buffer_pool_set_active(Buffers.get(), FALSE);
        }
        Buffers.reset(gst_d3d11_buffer_pool_new(Device.get()));
        auto* BufferConfig = gst_buffer_pool_get_config(Buffers.get());
        gst_buffer_pool_config_set_params(BufferConfig, Caps.get(), static_cast<guint>(Layout.size),
            SourceHdr ? 4 : 6, SourceHdr ? 8 : 14);
        auto* Parameters = gst_d3d11_allocation_params_new(Device.get(), &Layout,
            GST_D3D11_ALLOCATION_FLAG_DEFAULT,
            D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0);
        gst_buffer_pool_config_set_d3d11_allocation_params(BufferConfig, Parameters);
        gst_d3d11_allocation_params_free(Parameters);
        if (!gst_buffer_pool_set_config(Buffers.get(), BufferConfig) ||
            !gst_buffer_pool_set_active(Buffers.get(), TRUE))
        {
            throw std::runtime_error("capture texture pool initialization failed");
        }
        if (Pipeline)
        {
            auto* PipelineContext = gst_d3d11_context_new(Device.get());
            gst_element_set_context(Pipeline, PipelineContext);
            gst_context_unref(PipelineContext);
        }
        if (!DownstreamProbeId)
        {
            if (auto* SrcPad = gst_element_get_static_pad(GST_ELEMENT(Source.get()), "src"))
            {
                DownstreamProbeId = gst_pad_add_probe(
                    SrcPad, GST_PAD_PROBE_TYPE_BUFFER,
                    +[](GstPad*, GstPadProbeInfo*, gpointer Data) -> GstPadProbeReturn
                    {
                        static_cast<CaptureState*>(Data)->DownstreamReady.store(
                            true, std::memory_order_release);
                        return GST_PAD_PROBE_REMOVE;
                    },
                    this, nullptr);
                gst_object_unref(SrcPad);
            }
        }
    }

    auto WgcCapture::CaptureState::ConfigureHdr(ID3D11Device* Native, float SdrWhiteNits, bool Hdr)
        -> void
    {
        const auto Vs = CompileShader("vertex", "vs_5_0");
        const auto Ps = CompileShader(Hdr ? "pq" : "sdr", "ps_5_0");
        detail::RequireHresult(Native->CreateVertexShader(Vs->GetBufferPointer(), Vs->GetBufferSize(),
            nullptr, Vertex.GetAddressOf()));
        detail::RequireHresult(Native->CreatePixelShader(Ps->GetBufferPointer(), Ps->GetBufferSize(),
            nullptr, Pixel.GetAddressOf()));
        D3D11_SAMPLER_DESC SamplerInfo{};
        SamplerInfo.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        SamplerInfo.AddressU = SamplerInfo.AddressV = SamplerInfo.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        SamplerInfo.ComparisonFunc = D3D11_COMPARISON_NEVER;
        SamplerInfo.MaxLOD = D3D11_FLOAT32_MAX;
        detail::RequireHresult(Native->CreateSamplerState(&SamplerInfo, Sampler.GetAddressOf()));
        if (!Hdr)
        {
            const float Parameters[] = {SdrWhiteNits / 80.f, 0, 0, 0};
            const D3D11_BUFFER_DESC Description{sizeof(Parameters), D3D11_USAGE_IMMUTABLE,
                D3D11_BIND_CONSTANT_BUFFER};
            const D3D11_SUBRESOURCE_DATA Data{Parameters, 0, 0};
            detail::RequireHresult(Native->CreateBuffer(&Description, &Data, WhiteLevel.GetAddressOf()));
        }

        D3D11_TEXTURE2D_DESC Copy{};
        Copy.Width = static_cast<UINT>(Dimensions.Width);
        Copy.Height = static_cast<UINT>(Dimensions.Height);
        Copy.MipLevels = Copy.ArraySize = Copy.SampleDesc.Count = 1;
        Copy.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        Copy.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        detail::RequireHresult(Native->CreateTexture2D(&Copy, nullptr, SampleTexture.GetAddressOf()));
        detail::RequireHresult(Native->CreateShaderResourceView(
            SampleTexture.Get(), nullptr, SampleView.GetAddressOf()));
    }

    auto WgcCapture::CaptureState::Draw(ID3D11Texture2D* Frame, ID3D11RenderTargetView* Target)
        -> void
    {
        detail::D3d11DeviceLock Lock(Device.get());
        D3D11_TEXTURE2D_DESC FrameDesc{};
        Frame->GetDesc(&FrameDesc);
        ComPtr<ID3D11ShaderResourceView> DirectView;
        ID3D11ShaderResourceView* Resource = SampleView.Get();
        if ((FrameDesc.BindFlags & D3D11_BIND_SHADER_RESOURCE) != 0 &&
            SUCCEEDED(gst_d3d11_device_get_device_handle(Device.get())
                          ->CreateShaderResourceView(Frame, nullptr, DirectView.GetAddressOf())))
        {
            Resource = DirectView.Get();
        }
        else
        {
            Context->CopyResource(SampleTexture.Get(), Frame);
        }
        D3D11_VIEWPORT Viewport{0, 0, static_cast<float>(Config.MaxWidth),
            static_cast<float>(Config.MaxHeight), 0, 1};
        Context->RSSetViewports(1, &Viewport);
        Context->RSSetState(nullptr);
        Context->OMSetBlendState(nullptr, nullptr, 0xffffffffu);
        Context->OMSetDepthStencilState(nullptr, 0);
        Context->IASetInputLayout(nullptr);
        Context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        Context->VSSetShader(Vertex.Get(), nullptr, 0);
        Context->GSSetShader(nullptr, nullptr, 0);
        Context->PSSetShader(Pixel.Get(), nullptr, 0);
        auto* Sampling = Sampler.Get();
        auto* Parameters = WhiteLevel.Get();
        Context->PSSetConstantBuffers(0, 1, &Parameters);
        Context->PSSetSamplers(0, 1, &Sampling);
        Context->PSSetShaderResources(0, 1, &Resource);
        Context->OMSetRenderTargets(1, &Target, nullptr);
        Context->Draw(3, 0);
        Resource = nullptr;
        Context->PSSetShaderResources(0, 1, &Resource);
        Context->OMSetRenderTargets(0, nullptr, nullptr);
    }

    auto WgcCapture::CaptureState::InitDxgiBridgeResourcesLocked(ID3D11Device* NvencNative,
        int Width, int Height, bool SameAdapter)
        -> bool
    {
        auto ResetSharedRing = [this]()
        {
            for (auto& Tex : SharedSrcRing)
            {
                Tex.Reset();
            }
            for (auto& Tex : SharedDstRing)
            {
                Tex.Reset();
            }
            for (auto& Srv : SharedDstSrv)
            {
                Srv.Reset();
            }
        };

        D3D11_TEXTURE2D_DESC CanvasDesc{};
        CanvasDesc.Width = static_cast<UINT>(Width);
        CanvasDesc.Height = static_cast<UINT>(Height);
        CanvasDesc.MipLevels = 1;
        CanvasDesc.ArraySize = 1;
        CanvasDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        CanvasDesc.SampleDesc.Count = 1;
        CanvasDesc.Usage = D3D11_USAGE_DEFAULT;
        CanvasDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (!SameAdapter)
        {
            if (FAILED(DxgiCapDev->CreateTexture2D(&CanvasDesc, nullptr,
                    CanvasTex.ReleaseAndGetAddressOf())))
            {
                DxgiDupl.Reset();
                return false;
            }
        }

        // 独立采集设备与 NVENC 设备间建立双缓冲零拷贝共享纹理环 + GPU 异步 ID3D11Fence（杜绝单纹理覆盖撕裂与跨队列气泡）
        auto TryOpenLegacySharedRing = [&]() -> bool
        {
            D3D11_TEXTURE2D_DESC LegacyDesc = CanvasDesc;
            LegacyDesc.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
            for (std::size_t Slot = 0; Slot < SharedSrcRing.size(); ++Slot)
            {
                if (FAILED(DxgiCapDev->CreateTexture2D(&LegacyDesc, nullptr,
                        SharedSrcRing[Slot].ReleaseAndGetAddressOf())))
                {
                    ResetSharedRing();
                    return false;
                }
                ComPtr<IDXGIResource> SharedRes;
                HANDLE SharedHandle = nullptr;
                if (FAILED(SharedSrcRing[Slot].As(&SharedRes)) ||
                    FAILED(SharedRes->GetSharedHandle(&SharedHandle)) || !SharedHandle ||
                    FAILED(NvencNative->OpenSharedResource(SharedHandle,
                        IID_PPV_ARGS(SharedDstRing[Slot].ReleaseAndGetAddressOf()))))
                {
                    ResetSharedRing();
                    return false;
                }
            }
            return true;
        };

        auto TryOpenNtSharedRing = [&]() -> bool
        {
            ComPtr<ID3D11Device1> NvencDev1;
            if (FAILED(NvencNative->QueryInterface(IID_PPV_ARGS(NvencDev1.GetAddressOf()))))
            {
                return false;
            }
            D3D11_TEXTURE2D_DESC NtDesc = CanvasDesc;
            NtDesc.MiscFlags =
                D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
            for (std::size_t Slot = 0; Slot < SharedSrcRing.size(); ++Slot)
            {
                if (FAILED(DxgiCapDev->CreateTexture2D(&NtDesc, nullptr,
                        SharedSrcRing[Slot].ReleaseAndGetAddressOf())))
                {
                    ResetSharedRing();
                    return false;
                }
                ComPtr<IDXGIResource1> SharedRes1;
                HANDLE NtHandle = nullptr;
                bool Ready = false;
                if (SUCCEEDED(SharedSrcRing[Slot].As(&SharedRes1)) &&
                    SUCCEEDED(SharedRes1->CreateSharedHandle(
                        nullptr, DXGI_SHARED_RESOURCE_READ, nullptr, &NtHandle)) &&
                    NtHandle)
                {
                    Ready = SUCCEEDED(NvencDev1->OpenSharedResource1(
                        NtHandle, IID_PPV_ARGS(SharedDstRing[Slot].ReleaseAndGetAddressOf())));
                    CloseHandle(NtHandle);
                }
                if (!Ready)
                {
                    ResetSharedRing();
                    return false;
                }
            }
            return true;
        };

        const bool SharedReady = TryOpenLegacySharedRing() || TryOpenNtSharedRing();
        if (SharedReady)
        {
            for (std::size_t Slot = 0; Slot < SharedDstRing.size(); ++Slot)
            {
                if (SharedDstRing[Slot])
                {
                    (void)NvencNative->CreateShaderResourceView(
                        SharedDstRing[Slot].Get(), nullptr, SharedDstSrv[Slot].ReleaseAndGetAddressOf());
                }
            }
            // 建立跨设备 GPU-to-GPU 异步围栏（无 CPU 等待），确保 NvencCtx 严格在 CapCtx CopyResource 完成后读取同一槽位。
            ComPtr<ID3D11Device5> CapDev5;
            ComPtr<ID3D11Device5> NvencDev5;
            if (SUCCEEDED(DxgiCapDev.As(&CapDev5)) &&
                SUCCEEDED(NvencNative->QueryInterface(IID_PPV_ARGS(NvencDev5.GetAddressOf()))) &&
                SUCCEEDED(DxgiCapCtx.As(&CapCtx4)) &&
                SUCCEEDED(Context->QueryInterface(IID_PPV_ARGS(NvencCtx4.GetAddressOf()))))
            {
                ComPtr<ID3D11Fence> SrcFence;
                HANDLE FenceHandle = nullptr;
                if (SUCCEEDED(CapDev5->CreateFence(0, D3D11_FENCE_FLAG_SHARED,
                        IID_PPV_ARGS(SrcFence.GetAddressOf()))) &&
                    SUCCEEDED(SrcFence->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr,
                        &FenceHandle)) &&
                    FenceHandle)
                {
                    ComPtr<ID3D11Fence> DstFence;
                    if (SUCCEEDED(NvencDev5->OpenSharedFence(FenceHandle,
                            IID_PPV_ARGS(DstFence.GetAddressOf()))))
                    {
                        CapFence = std::move(SrcFence);
                        NvencFence = std::move(DstFence);
                    }
                    CloseHandle(FenceHandle);
                }
            }
            return true;
        }

        if (!CanvasTex && FAILED(DxgiCapDev->CreateTexture2D(&CanvasDesc, nullptr,
                              CanvasTex.ReleaseAndGetAddressOf())))
        {
            DxgiDupl.Reset();
            return false;
        }
        D3D11_TEXTURE2D_DESC StagingDesc = CanvasDesc;
        StagingDesc.Usage = D3D11_USAGE_STAGING;
        StagingDesc.BindFlags = 0;
        StagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(DxgiCapDev->CreateTexture2D(&StagingDesc, nullptr,
                StagingSrcTex.ReleaseAndGetAddressOf())) ||
            FAILED(NvencNative->CreateTexture2D(&CanvasDesc, nullptr,
                SharedDstRing[0].ReleaseAndGetAddressOf())))
        {
            DxgiDupl.Reset();
            CanvasTex.Reset();
            StagingSrcTex.Reset();
            SharedDstRing[0].Reset();
            return false;
        }
        DxgiUseStagingBridge = true;
        if (SharedDstRing[0])
        {
            (void)NvencNative->CreateShaderResourceView(
                SharedDstRing[0].Get(), nullptr, SharedDstSrv[0].ReleaseAndGetAddressOf());
        }
        return true;
    }

    auto WgcCapture::CaptureState::DrawDxgiCursorLocked(ID3D11RenderTargetView* TargetRtv,
        ID3D11ShaderResourceView* CleanDesktopSrv)
        -> void
    {
        if (!TargetRtv || !CleanDesktopSrv || !DxgiCursor.Visible || DxgiCursor.Width == 0 ||
            DxgiCursor.Height == 0 || DxgiCursor.ShaderFailed || Dimensions.Width <= 0 ||
            Dimensions.Height <= 0)
        {
            return;
        }
        auto* Native = gst_d3d11_device_get_device_handle(Device.get());
        if (!Native || !Context)
        {
            return;
        }
        if (!DxgiCursor.Vs || !DxgiCursor.Ps || !DxgiCursor.RectCb)
        {
            try
            {
                const auto VsBlob = CompileShaderSource(
                    CursorOverlayShader, sizeof(CursorOverlayShader) - 1, "cursor_vs", "vs_5_0");
                const auto PsBlob = CompileShaderSource(
                    CursorOverlayShader, sizeof(CursorOverlayShader) - 1, "cursor_ps", "ps_5_0");
                detail::RequireHresult(Native->CreateVertexShader(
                    VsBlob->GetBufferPointer(), VsBlob->GetBufferSize(), nullptr,
                    DxgiCursor.Vs.ReleaseAndGetAddressOf()));
                detail::RequireHresult(Native->CreatePixelShader(
                    PsBlob->GetBufferPointer(), PsBlob->GetBufferSize(), nullptr,
                    DxgiCursor.Ps.ReleaseAndGetAddressOf()));
                D3D11_BUFFER_DESC CbDesc{};
                CbDesc.ByteWidth = 32;
                CbDesc.Usage = D3D11_USAGE_DEFAULT;
                CbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
                detail::RequireHresult(
                    Native->CreateBuffer(&CbDesc, nullptr, DxgiCursor.RectCb.ReleaseAndGetAddressOf()));
            }
            catch (...)
            {
                DxgiCursor.ShaderFailed = true;
                return;
            }
        }
        if (DxgiCursor.TextureDirty || DxgiCursor.TexW != DxgiCursor.Width ||
            DxgiCursor.TexH != DxgiCursor.Height || !DxgiCursor.ColorTex || !DxgiCursor.ModeTex)
        {
            const UINT W = DxgiCursor.Width;
            const UINT H = DxgiCursor.Height;
            if (DxgiCursor.BgraPixels.size() != static_cast<std::size_t>(W) * H ||
                DxgiCursor.ModePixels.size() != static_cast<std::size_t>(W) * H)
            {
                return;
            }
            if (!DxgiCursor.ColorTex || DxgiCursor.TexW != W || DxgiCursor.TexH != H)
            {
                D3D11_TEXTURE2D_DESC ColorDesc{};
                ColorDesc.Width = W;
                ColorDesc.Height = H;
                ColorDesc.MipLevels = 1;
                ColorDesc.ArraySize = 1;
                ColorDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                ColorDesc.SampleDesc.Count = 1;
                ColorDesc.Usage = D3D11_USAGE_DEFAULT;
                ColorDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                if (FAILED(Native->CreateTexture2D(
                        &ColorDesc, nullptr, DxgiCursor.ColorTex.ReleaseAndGetAddressOf())) ||
                    FAILED(Native->CreateShaderResourceView(
                        DxgiCursor.ColorTex.Get(), nullptr, DxgiCursor.ColorSrv.ReleaseAndGetAddressOf())))
                {
                    return;
                }
                D3D11_TEXTURE2D_DESC ModeDesc = ColorDesc;
                ModeDesc.Format = DXGI_FORMAT_R8_UNORM;
                if (FAILED(Native->CreateTexture2D(
                        &ModeDesc, nullptr, DxgiCursor.ModeTex.ReleaseAndGetAddressOf())) ||
                    FAILED(Native->CreateShaderResourceView(
                        DxgiCursor.ModeTex.Get(), nullptr, DxgiCursor.ModeSrv.ReleaseAndGetAddressOf())))
                {
                    return;
                }
                DxgiCursor.TexW = W;
                DxgiCursor.TexH = H;
            }
            Context->UpdateSubresource(DxgiCursor.ColorTex.Get(), 0, nullptr,
                DxgiCursor.BgraPixels.data(), W * 4u, 0);
            Context->UpdateSubresource(DxgiCursor.ModeTex.Get(), 0, nullptr,
                DxgiCursor.ModePixels.data(), W, 0);
            DxgiCursor.TextureDirty = false;
        }
        const float X0 = static_cast<float>(DxgiCursor.Pos.x);
        const float Y0 = static_cast<float>(DxgiCursor.Pos.y);
        const float X1 = X0 + static_cast<float>(DxgiCursor.Width);
        const float Y1 = Y0 + static_cast<float>(DxgiCursor.Height);
        if (X1 <= 0.0f || Y1 <= 0.0f || X0 >= static_cast<float>(Dimensions.Width) ||
            Y0 >= static_cast<float>(Dimensions.Height))
        {
            return;
        }
        const float CbData[8] = {
            X0, Y0, X1, Y1,
            static_cast<float>(Dimensions.Width), static_cast<float>(Dimensions.Height),
            static_cast<float>(DxgiCursor.Width), static_cast<float>(DxgiCursor.Height)
        };
        Context->UpdateSubresource(DxgiCursor.RectCb.Get(), 0, nullptr, CbData, 0, 0);

        D3D11_VIEWPORT Viewport{0.0f, 0.0f, static_cast<float>(Dimensions.Width),
            static_cast<float>(Dimensions.Height), 0.0f, 1.0f};
        Context->RSSetViewports(1, &Viewport);
        Context->RSSetState(nullptr);
        Context->OMSetBlendState(nullptr, nullptr, 0xffffffffu);
        Context->OMSetDepthStencilState(nullptr, 0);
        Context->IASetInputLayout(nullptr);
        Context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        auto* Cb = DxgiCursor.RectCb.Get();
        Context->VSSetShader(DxgiCursor.Vs.Get(), nullptr, 0);
        Context->VSSetConstantBuffers(0, 1, &Cb);
        Context->GSSetShader(nullptr, nullptr, 0);
        Context->PSSetShader(DxgiCursor.Ps.Get(), nullptr, 0);
        Context->PSSetConstantBuffers(0, 1, &Cb);
        ID3D11ShaderResourceView* Srvs[3] = {
            CleanDesktopSrv, DxgiCursor.ColorSrv.Get(), DxgiCursor.ModeSrv.Get()
        };
        Context->PSSetShaderResources(0, 3, Srvs);
        Context->OMSetRenderTargets(1, &TargetRtv, nullptr);
        Context->Draw(4, 0);
        ID3D11ShaderResourceView* NullSrvs[3] = {nullptr, nullptr, nullptr};
        Context->PSSetShaderResources(0, 3, NullSrvs);
        Context->OMSetRenderTargets(0, nullptr, nullptr);
    }

    auto WgcCapture::CaptureState::TransferDxgiStagingBridgeLocked(bool FullCopy,
        const DXGI_OUTDUPL_MOVE_RECT* Moves, UINT MoveCount, const RECT* Dirties, UINT DirtyCount)
        -> void
    {
        // 脏区局部暂存桥：仅传输脏矩形包围盒，彻底兼容无共享句柄的 IDD 虚拟显卡
        int MinL = FullCopy ? 0 : Dimensions.Width;
        int MinT = FullCopy ? 0 : Dimensions.Height;
        int MaxR = FullCopy ? Dimensions.Width : 0;
        int MaxB = FullCopy ? Dimensions.Height : 0;
        if (!FullCopy)
        {
            for (UINT I = 0; I < MoveCount; ++I)
            {
                MinL = std::min<int>(
                    MinL, std::clamp<int>(Moves[I].DestinationRect.left, 0, Dimensions.Width));
                MinT = std::min<int>(
                    MinT, std::clamp<int>(Moves[I].DestinationRect.top, 0, Dimensions.Height));
                MaxR = std::max<int>(
                    MaxR, std::clamp<int>(Moves[I].DestinationRect.right, 0, Dimensions.Width));
                MaxB = std::max<int>(
                    MaxB, std::clamp<int>(Moves[I].DestinationRect.bottom, 0, Dimensions.Height));
            }
            for (UINT I = 0; I < DirtyCount; ++I)
            {
                MinL = std::min<int>(MinL, std::clamp<int>(Dirties[I].left, 0, Dimensions.Width));
                MinT = std::min<int>(MinT, std::clamp<int>(Dirties[I].top, 0, Dimensions.Height));
                MaxR = std::max<int>(MaxR, std::clamp<int>(Dirties[I].right, 0, Dimensions.Width));
                MaxB = std::max<int>(MaxB, std::clamp<int>(Dirties[I].bottom, 0, Dimensions.Height));
            }
            if (MaxR <= MinL || MaxB <= MinT)
            {
                MinL = 0;
                MinT = 0;
                MaxR = Dimensions.Width;
                MaxB = Dimensions.Height;
            }
        }
        const D3D11_BOX UnionBox{static_cast<UINT>(MinL), static_cast<UINT>(MinT), 0,
            static_cast<UINT>(MaxR), static_cast<UINT>(MaxB), 1};
        auto* CapCtx = DxgiCapCtx.Get();
        CapCtx->CopySubresourceRegion(StagingSrcTex.Get(), 0, UnionBox.left, UnionBox.top, 0,
            CanvasTex.Get(), 0, &UnionBox);
        D3D11_MAPPED_SUBRESOURCE Mapped{};
        if (SUCCEEDED(CapCtx->Map(StagingSrcTex.Get(), 0, D3D11_MAP_READ, 0, &Mapped)))
        {
            const auto* Base = static_cast<const std::uint8_t*>(Mapped.pData) +
                static_cast<std::size_t>(UnionBox.top) * Mapped.RowPitch +
                static_cast<std::size_t>(UnionBox.left) * 4u;
            {
                detail::D3d11DeviceLock Lock(Device.get());
                Context->UpdateSubresource(SharedDstRing[0].Get(), 0, &UnionBox, Base, Mapped.RowPitch,
                    0);
            }
            CapCtx->Unmap(StagingSrcTex.Get(), 0);
        }
    }

    auto WgcCapture::CaptureState::SeedStaticFrameLocked()
        -> GstBuffer*
    {
        if (Stopped || Dimensions.Width <= 0 || Dimensions.Height <= 0 || !Buffers)
        {
            return nullptr;
        }
        const int W = Dimensions.Width;
        const int H = Dimensions.Height;
        std::vector<std::uint32_t> FallbackPixels;
        const void* PixelSrc = nullptr;

        // 切入 Winlogon 安全桌面时不调用 GetDC(nullptr)（GDI 对象绑定会污染线程导致后续 SetThreadDesktop 返回 ERROR_BUSY）。
        wchar_t CurDesk[32]{};
        HDESK ThreadDesk = GetThreadDesktop(GetCurrentThreadId());
        const bool OnWinlogon = ThreadDesk &&
            GetUserObjectInformationW(ThreadDesk, UOI_NAME, CurDesk, sizeof(CurDesk), nullptr) != FALSE &&
            _wcsicmp(CurDesk, L"Winlogon") == 0;
        HDC ScreenDc = OnWinlogon ? nullptr : GetDC(nullptr);
        HDC MemDc = ScreenDc ? CreateCompatibleDC(ScreenDc) : nullptr;
        BITMAPINFO Bmi{};
        Bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        Bmi.bmiHeader.biWidth = W;
        Bmi.bmiHeader.biHeight = -H;
        Bmi.bmiHeader.biPlanes = 1;
        Bmi.bmiHeader.biBitCount = 32;
        Bmi.bmiHeader.biCompression = BI_RGB;
        void* Bits = nullptr;
        HBITMAP Dib =
            MemDc ? CreateDIBSection(ScreenDc, &Bmi, DIB_RGB_COLORS, &Bits, nullptr, 0) : nullptr;
        if (Dib && Bits)
        {
            HGDIOBJ Old = SelectObject(MemDc, Dib);
            const bool Captured = BitBlt(MemDc, 0, 0, W, H, ScreenDc, CurrentMonitorRect.left,
                                      CurrentMonitorRect.top, SRCCOPY | CAPTUREBLT) != FALSE;
            SelectObject(MemDc, Old);
            if (Captured)
            {
                PixelSrc = Bits;
            }
        }
        if (!PixelSrc)
        {
            FallbackPixels.assign(static_cast<std::size_t>(W) * static_cast<std::size_t>(H),
                0xFF101216u);
            PixelSrc = FallbackPixels.data();
        }

        GstBuffer* Result = nullptr;
        auto Output = AcquireBuffer();
        GstMemory* OutMem = Output ? gst_buffer_peek_memory(Output.get(), 0) : nullptr;
        if (Output && detail::WriteTexture(OutMem,
                [&](ID3D11Texture2D* Target, UINT Index) noexcept
                {
                    if (UsesDxgi && SharedDstRing[0])
                    {
                        Context->UpdateSubresource(
                            SharedDstRing[0].Get(), 0, nullptr, PixelSrc, static_cast<UINT>(W * 4), 0);
                        LastSubmittedSlot = 0;
                    }
                    Context->UpdateSubresource(Target, Index, nullptr, PixelSrc, static_cast<UINT>(W * 4), 0);
                    if (UsesDxgi && CursorVisible.load(std::memory_order_acquire) && SharedDstSrv[0])
                    {
                        (void)UpdateDxgiCursorLocked(nullptr, true);
                        if (DxgiCursor.Visible && DxgiCursor.Width > 0 && DxgiCursor.Height > 0)
                        {
                            if (auto* TargetRtv =
                                    gst_d3d11_memory_get_render_target_view(GST_D3D11_MEMORY_CAST(OutMem), 0))
                            {
                                DrawDxgiCursorLocked(TargetRtv, SharedDstSrv[0].Get());
                                DxgiCursor.LastRenderedVisible = true;
                                DxgiCursor.LastRenderedPos = DxgiCursor.Pos;
                                DxgiCursor.LastRenderedRevision = DxgiCursor.ShapeRevision;
                            }
                        }
                    }
                }))
        {
            const auto Now = Clock::now();
            Next = Now + std::chrono::nanoseconds(1000000000 / std::max(1u, Config.Fps));
            Result = FinishCapture(std::move(Output), Now);
        }
        if (Dib)
        {
            DeleteObject(Dib);
        }
        if (MemDc)
        {
            DeleteDC(MemDc);
        }
        if (ScreenDc)
        {
            ReleaseDC(nullptr, ScreenDc);
        }
        return Result;
    }
} // namespace lr::media
#endif
