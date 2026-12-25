#include <media/Endpoint.hpp>
#include <media/detail/EncoderControl.hpp>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>
#include <gst/gst.h>
#include <gst/video/video-info.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
    using Microsoft::WRL::ComPtr;

    // 与 cpp/src/media/HdrTonemap.cpp 完全一致的 sdr() 色调映射着色器。
    constexpr char SdrTonemapShader[] = R"HLSL(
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
cbuffer DisplayParameters : register(b0) { float scRgbPerWhite; }
float4 sdr(Vertex input) : SV_TARGET {
    float3 rgb = max(0.0, screen.Sample(bilinear, input.uv).rgb) / scRgbPerWhite;
    float luminance = dot(rgb, float3(0.2126, 0.7152, 0.0722));
    float mapped = luminance <= 0.99 ? luminance : 0.99 + 0.01 * (1.0 - exp(-100.0 * (luminance - 0.99)));
    rgb = saturate(rgb * (mapped / max(luminance, 0.00001)));
    float3 srgb = lerp(12.92 * rgb, 1.055 * pow(rgb, 1.0 / 2.4) - 0.055, step(0.0031308, rgb));
    return float4(srgb, 1);
}
)HLSL";

    struct Swatch
    {
        const char* Name;
        std::uint8_t R;
        std::uint8_t G;
        std::uint8_t B;
        std::uint8_t A;
    };

    constexpr std::array<Swatch, 8> Swatches = {{
        {"#FFFFFF (A255)", 255, 255, 255, 255},
        {"#FAFAFA (A255)", 250, 250, 250, 255},
        {"#F3F3F3 (A255)", 243, 243, 243, 255},
        {"#D6D6D6 (A255)", 214, 214, 214, 255},
        {"#FAFAFA (A217)", 250, 250, 250, 217},
        {"#F3F3F3 (A217)", 243, 243, 243, 217},
        {"#808080 (A255)", 128, 128, 128, 255},
        {"#000000 (A255)", 0, 0, 0, 255},
    }};

    [[nodiscard]] auto FloatToHalf(float Value) -> std::uint16_t
    {
        std::uint32_t Bits = 0;
        std::memcpy(&Bits, &Value, sizeof(Bits));
        const std::uint32_t Sign = (Bits >> 16) & 0x8000u;
        int Exp = static_cast<int>((Bits >> 23) & 0xFFu) - 127 + 15;
        std::uint32_t Mant = Bits & 0x7FFFFFu;
        if (Exp <= 0)
        {
            return static_cast<std::uint16_t>(Sign);
        }
        if (Exp >= 31)
        {
            return static_cast<std::uint16_t>(Sign | 0x7C00u);
        }
        return static_cast<std::uint16_t>(Sign | (static_cast<std::uint32_t>(Exp) << 10) | (Mant >> 13));
    }

    [[nodiscard]] auto SrgbToLinear(std::uint8_t Channel) -> float
    {
        const float C = static_cast<float>(Channel) / 255.0f;
        return C <= 0.04045f ? (C / 12.92f) : std::pow((C + 0.055f) / 1.055f, 2.4f);
    }

    [[nodiscard]] auto Bt709FullYuvToRgb(float RawY, float RawU, float RawV)
        -> std::array<int, 3>
    {
        const float Cb = RawU - 128.0f / 255.0f;
        const float Cr = RawV - 128.0f / 255.0f;
        const float R = std::clamp(RawY + 1.5748f * Cr, 0.0f, 1.0f);
        const float G = std::clamp(RawY - 0.187324f * Cb - 0.468124f * Cr, 0.0f, 1.0f);
        const float B = std::clamp(RawY + 1.8556f * Cb, 0.0f, 1.0f);
        return {
            static_cast<int>(std::lround(R * 255.0f)),
            static_cast<int>(std::lround(G * 255.0f)),
            static_cast<int>(std::lround(B * 255.0f)),
        };
    }

    auto CheckChannelTolerance(const char* PathName, const Swatch& Expected,
        std::array<int, 3> Actual, int MaxErr = 1) -> void
    {
        const int ErrR = std::abs(Actual[0] - static_cast<int>(Expected.R));
        const int ErrG = std::abs(Actual[1] - static_cast<int>(Expected.G));
        const int ErrB = std::abs(Actual[2] - static_cast<int>(Expected.B));
        const int Worst = std::max({ErrR, ErrG, ErrB});
        std::cout << "[" << PathName << "] " << Expected.Name
                  << " expected=(" << static_cast<int>(Expected.R) << ","
                  << static_cast<int>(Expected.G) << "," << static_cast<int>(Expected.B) << ")"
                  << " actual=(" << Actual[0] << "," << Actual[1] << "," << Actual[2] << ")"
                  << " maxErr=" << Worst << "\n";
        if (Worst > MaxErr)
        {
            throw std::runtime_error(std::string(PathName) + " exceeded tolerance for " + Expected.Name);
        }
    }

    auto VerifyHdrToSdrShader(float SdrWhiteNits) -> void
    {
        ComPtr<ID3D11Device> Device;
        ComPtr<ID3D11DeviceContext> Context;
        const D3D_FEATURE_LEVEL Levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
        HRESULT Hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, Levels, 2, D3D11_SDK_VERSION,
            Device.GetAddressOf(), nullptr, Context.GetAddressOf());
        if (FAILED(Hr))
        {
            Hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                D3D11_CREATE_DEVICE_BGRA_SUPPORT, Levels, 2, D3D11_SDK_VERSION,
                Device.GetAddressOf(), nullptr, Context.GetAddressOf());
        }
        if (FAILED(Hr))
        {
            throw std::runtime_error("D3D11CreateDevice failed for ColorAccuracy HDR->SDR test");
        }

        ComPtr<ID3DBlob> VsBlob;
        ComPtr<ID3DBlob> PsBlob;
        if (FAILED(D3DCompile(SdrTonemapShader, sizeof(SdrTonemapShader) - 1, nullptr, nullptr, nullptr,
                "vertex", "vs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, VsBlob.GetAddressOf(), nullptr)) ||
            FAILED(D3DCompile(SdrTonemapShader, sizeof(SdrTonemapShader) - 1, nullptr, nullptr, nullptr,
                "sdr", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, PsBlob.GetAddressOf(), nullptr)))
        {
            throw std::runtime_error("failed to compile HdrTonemap sdr() shader");
        }
        ComPtr<ID3D11VertexShader> Vs;
        ComPtr<ID3D11PixelShader> Ps;
        ComPtr<ID3D11SamplerState> Sampler;
        ComPtr<ID3D11Buffer> Cb;
        Device->CreateVertexShader(VsBlob->GetBufferPointer(), VsBlob->GetBufferSize(), nullptr, Vs.GetAddressOf());
        Device->CreatePixelShader(PsBlob->GetBufferPointer(), PsBlob->GetBufferSize(), nullptr, Ps.GetAddressOf());

        D3D11_SAMPLER_DESC Samp{};
        Samp.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        Samp.AddressU = Samp.AddressV = Samp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        Samp.MaxLOD = D3D11_FLOAT32_MAX;
        Device->CreateSamplerState(&Samp, Sampler.GetAddressOf());

        const float Scale = SdrWhiteNits / 80.0f;
        const float Params[4] = {Scale, 0.0f, 0.0f, 0.0f};
        const D3D11_BUFFER_DESC CbDesc{sizeof(Params), D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER};
        const D3D11_SUBRESOURCE_DATA CbData{Params, 0, 0};
        Device->CreateBuffer(&CbDesc, &CbData, Cb.GetAddressOf());

        constexpr UINT StripeW = 32;
        constexpr UINT TexW = StripeW * static_cast<UINT>(Swatches.size());
        constexpr UINT TexH = 32;
        std::vector<std::uint16_t> SrcData(static_cast<std::size_t>(TexW) * TexH * 4);
        for (UINT Y = 0; Y < TexH; ++Y)
        {
            for (UINT X = 0; X < TexW; ++X)
            {
                const auto& Sw = Swatches[X / StripeW];
                const std::size_t Idx = (static_cast<std::size_t>(Y) * TexW + X) * 4;
                SrcData[Idx + 0] = FloatToHalf(SrgbToLinear(Sw.R) * Scale);
                SrcData[Idx + 1] = FloatToHalf(SrgbToLinear(Sw.G) * Scale);
                SrcData[Idx + 2] = FloatToHalf(SrgbToLinear(Sw.B) * Scale);
                SrcData[Idx + 3] = FloatToHalf(static_cast<float>(Sw.A) / 255.0f);
            }
        }

        D3D11_TEXTURE2D_DESC SrcDesc{};
        SrcDesc.Width = TexW;
        SrcDesc.Height = TexH;
        SrcDesc.MipLevels = SrcDesc.ArraySize = SrcDesc.SampleDesc.Count = 1;
        SrcDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        SrcDesc.Usage = D3D11_USAGE_DEFAULT;
        SrcDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA SrcInit{SrcData.data(), TexW * 8u, 0};
        ComPtr<ID3D11Texture2D> SrcTex;
        ComPtr<ID3D11ShaderResourceView> Srv;
        if (FAILED(Device->CreateTexture2D(&SrcDesc, &SrcInit, SrcTex.GetAddressOf())) ||
            FAILED(Device->CreateShaderResourceView(SrcTex.Get(), nullptr, Srv.GetAddressOf())))
        {
            throw std::runtime_error("failed to create scRGB source texture");
        }

        D3D11_TEXTURE2D_DESC DstDesc = SrcDesc;
        DstDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        DstDesc.BindFlags = D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> DstTex;
        ComPtr<ID3D11RenderTargetView> Rtv;
        if (FAILED(Device->CreateTexture2D(&DstDesc, nullptr, DstTex.GetAddressOf())) ||
            FAILED(Device->CreateRenderTargetView(DstTex.Get(), nullptr, Rtv.GetAddressOf())))
        {
            throw std::runtime_error("failed to create BGRA output texture");
        }

        D3D11_VIEWPORT Vp{0, 0, static_cast<float>(TexW), static_cast<float>(TexH), 0, 1};
        Context->RSSetViewports(1, &Vp);
        Context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        Context->VSSetShader(Vs.Get(), nullptr, 0);
        Context->PSSetShader(Ps.Get(), nullptr, 0);
        auto* RawCb = Cb.Get();
        auto* RawSamp = Sampler.Get();
        auto* RawSrv = Srv.Get();
        auto* RawRtv = Rtv.Get();
        Context->PSSetConstantBuffers(0, 1, &RawCb);
        Context->PSSetSamplers(0, 1, &RawSamp);
        Context->PSSetShaderResources(0, 1, &RawSrv);
        Context->OMSetRenderTargets(1, &RawRtv, nullptr);
        Context->Draw(3, 0);

        D3D11_TEXTURE2D_DESC StageDesc = DstDesc;
        StageDesc.Usage = D3D11_USAGE_STAGING;
        StageDesc.BindFlags = 0;
        StageDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> StageTex;
        Device->CreateTexture2D(&StageDesc, nullptr, StageTex.GetAddressOf());
        Context->CopyResource(StageTex.Get(), DstTex.Get());

        D3D11_MAPPED_SUBRESOURCE Mapped{};
        if (FAILED(Context->Map(StageTex.Get(), 0, D3D11_MAP_READ, 0, &Mapped)))
        {
            throw std::runtime_error("failed to map HDR->SDR staging texture");
        }
        const auto* Row = static_cast<const std::uint8_t*>(Mapped.pData) +
            static_cast<std::size_t>(TexH / 2) * Mapped.RowPitch;
        const std::string Label = "HDR->SDR@" + std::to_string(static_cast<int>(SdrWhiteNits)) + "nit";
        for (std::size_t I = 0; I < Swatches.size(); ++I)
        {
            const std::size_t X = I * StripeW + StripeW / 2;
            const int B = Row[X * 4 + 0];
            const int G = Row[X * 4 + 1];
            const int R = Row[X * 4 + 2];
            CheckChannelTolerance(Label.c_str(), Swatches[I], {R, G, B}, 1);
        }
        Context->Unmap(StageTex.Get(), 0);
    }

    auto VerifySdrD3d11Convert(const char* FormatName) -> void
    {
        constexpr int StripeW = 32;
        constexpr int W = StripeW * static_cast<int>(Swatches.size());
        constexpr int H = 32;
        const std::string PipeStr =
            std::string("appsrc name=src format=time caps=\"video/x-raw,format=BGRA,width=") +
            std::to_string(W) + ",height=" + std::to_string(H) +
            ",framerate=30/1,colorimetry=sRGB\" ! d3d11upload ! "
            "d3d11convert gamma-mode=none primaries-mode=none ! "
            "video/x-raw(memory:D3D11Memory),format=" + FormatName +
            ",colorimetry=1:3:5:1,width=" + std::to_string(W) + ",height=" + std::to_string(H) +
            " ! d3d11download ! appsink name=sink sync=false";

        GError* Err = nullptr;
        GstElement* Pipeline = gst_parse_launch(PipeStr.c_str(), &Err);
        if (!Pipeline || Err)
        {
            const std::string Msg = Err ? Err->message : "parse_launch failed";
            g_clear_error(&Err);
            throw std::runtime_error(std::string("SDR pipeline failed for ") + FormatName + ": " + Msg);
        }
        GstElement* Src = gst_bin_get_by_name(GST_BIN(Pipeline), "src");
        GstElement* Sink = gst_bin_get_by_name(GST_BIN(Pipeline), "sink");
        gst_element_set_state(Pipeline, GST_STATE_PLAYING);

        GstBuffer* Buf = gst_buffer_new_allocate(nullptr, static_cast<gsize>(W) * H * 4, nullptr);
        GstMapInfo Map{};
        gst_buffer_map(Buf, &Map, GST_MAP_WRITE);
        for (int Y = 0; Y < H; ++Y)
        {
            for (int X = 0; X < W; ++X)
            {
                const auto& Sw = Swatches[static_cast<std::size_t>(X / StripeW)];
                const std::size_t Off = (static_cast<std::size_t>(Y) * W + X) * 4;
                Map.data[Off + 0] = Sw.B;
                Map.data[Off + 1] = Sw.G;
                Map.data[Off + 2] = Sw.R;
                Map.data[Off + 3] = Sw.A;
            }
        }
        gst_buffer_unmap(Buf, &Map);
        GST_BUFFER_PTS(Buf) = 0;
        GST_BUFFER_DURATION(Buf) = GST_SECOND / 30;
        gst_app_src_push_buffer(GST_APP_SRC(Src), Buf);
        gst_app_src_end_of_stream(GST_APP_SRC(Src));

        GstSample* Sample = gst_app_sink_try_pull_sample(GST_APP_SINK(Sink), 5 * GST_SECOND);
        if (!Sample)
        {
            gst_element_set_state(Pipeline, GST_STATE_NULL);
            gst_object_unref(Src);
            gst_object_unref(Sink);
            gst_object_unref(Pipeline);
            throw std::runtime_error(std::string("no output sample from SDR ") + FormatName);
        }

        GstVideoInfo Info{};
        gst_video_info_from_caps(&Info, gst_sample_get_caps(Sample));
        GstBuffer* OutBuf = gst_sample_get_buffer(Sample);
        GstVideoFrame Frame{};
        if (!gst_video_frame_map(&Frame, &Info, OutBuf, GST_MAP_READ))
        {
            gst_sample_unref(Sample);
            gst_element_set_state(Pipeline, GST_STATE_NULL);
            gst_object_unref(Src);
            gst_object_unref(Sink);
            gst_object_unref(Pipeline);
            throw std::runtime_error("failed to map converted frame");
        }

        const int YMid = H / 2;
        const std::string Label = std::string("SDR->") + FormatName + "(1:3:5:1)";
        for (std::size_t I = 0; I < Swatches.size(); ++I)
        {
            const int X = static_cast<int>(I) * StripeW + StripeW / 2;
            float RawY = 0.0f;
            float RawU = 128.0f / 255.0f;
            float RawV = 128.0f / 255.0f;
            if (std::string(FormatName) == "NV12")
            {
                const auto* Yp = static_cast<const std::uint8_t*>(GST_VIDEO_FRAME_PLANE_DATA(&Frame, 0));
                const auto* Uvp = static_cast<const std::uint8_t*>(GST_VIDEO_FRAME_PLANE_DATA(&Frame, 1));
                const auto Ys = GST_VIDEO_FRAME_PLANE_STRIDE(&Frame, 0);
                const auto Uvs = GST_VIDEO_FRAME_PLANE_STRIDE(&Frame, 1);
                RawY = Yp[YMid * Ys + X] / 255.0f;
                RawU = Uvp[(YMid / 2) * Uvs + (X / 2) * 2] / 255.0f;
                RawV = Uvp[(YMid / 2) * Uvs + (X / 2) * 2 + 1] / 255.0f;
            }
            else if (std::string(FormatName) == "Y444")
            {
                const auto* Yp = static_cast<const std::uint8_t*>(GST_VIDEO_FRAME_PLANE_DATA(&Frame, 0));
                const auto* Up = static_cast<const std::uint8_t*>(GST_VIDEO_FRAME_PLANE_DATA(&Frame, 1));
                const auto* Vp = static_cast<const std::uint8_t*>(GST_VIDEO_FRAME_PLANE_DATA(&Frame, 2));
                const auto Ys = GST_VIDEO_FRAME_PLANE_STRIDE(&Frame, 0);
                const auto Us = GST_VIDEO_FRAME_PLANE_STRIDE(&Frame, 1);
                const auto Vs = GST_VIDEO_FRAME_PLANE_STRIDE(&Frame, 2);
                RawY = Yp[YMid * Ys + X] / 255.0f;
                RawU = Up[YMid * Us + X] / 255.0f;
                RawV = Vp[YMid * Vs + X] / 255.0f;
            }
            else if (std::string(FormatName) == "P010_10LE")
            {
                const auto* Yp = static_cast<const std::uint8_t*>(GST_VIDEO_FRAME_PLANE_DATA(&Frame, 0));
                const auto* Uvp = static_cast<const std::uint8_t*>(GST_VIDEO_FRAME_PLANE_DATA(&Frame, 1));
                const auto Ys = GST_VIDEO_FRAME_PLANE_STRIDE(&Frame, 0);
                const auto Uvs = GST_VIDEO_FRAME_PLANE_STRIDE(&Frame, 1);
                const auto* Y16 = reinterpret_cast<const std::uint16_t*>(Yp + YMid * Ys);
                const auto* Uv16 = reinterpret_cast<const std::uint16_t*>(Uvp + (YMid / 2) * Uvs);
                RawY = Y16[X] / 65535.0f;
                RawU = Uv16[(X / 2) * 2] / 65535.0f;
                RawV = Uv16[(X / 2) * 2 + 1] / 65535.0f;
            }
            CheckChannelTolerance(Label.c_str(), Swatches[I], Bt709FullYuvToRgb(RawY, RawU, RawV), 1);
        }

        gst_video_frame_unmap(&Frame);
        gst_sample_unref(Sample);
        gst_element_set_state(Pipeline, GST_STATE_NULL);
        gst_object_unref(Src);
        gst_object_unref(Sink);
        gst_object_unref(Pipeline);
    }

    auto VerifyNvencTuningMatrix() -> void
    {
        using lr::VideoChroma;
        using lr::VideoCodec;
        using lr::VideoColor;
        using lr::VideoConfig;
        using lr::media::detail::ComputeNvencTuning;

        const auto CheckCase = [](const char* Label, const VideoConfig& Cfg, bool HighClarity,
                                   std::string_view Preset, std::string_view MultiPass,
                                   unsigned ConstQuality, bool SpatialAq, bool StrictGop)
        {
            const auto Got = ComputeNvencTuning(Cfg, HighClarity);
            if (std::string_view(Got.Preset) != Preset ||
                std::string_view(Got.Tune) != "low-latency" ||
                std::string_view(Got.MultiPass) != MultiPass ||
                Got.ConstQuality != ConstQuality ||
                !Got.TemporalAq ||
                Got.SpatialAq != SpatialAq ||
                Got.StrictGop != StrictGop)
            {
                throw std::runtime_error(std::string("ComputeNvencTuning mismatch for ") + Label);
            }
            std::cout << "[NvencTuning] " << Label
                      << " preset=" << Got.Preset
                      << " tune=" << Got.Tune
                      << " multi-pass=" << Got.MultiPass
                      << " cq=" << Got.ConstQuality
                      << " taq=" << Got.TemporalAq
                      << " saq=" << Got.SpatialAq << "\n";
        };

        const auto MakeCfg = [](unsigned W, unsigned H, unsigned Fps, unsigned Kbps,
                                 VideoCodec Codec, VideoChroma Chroma)
        {
            VideoConfig Cfg{};
            Cfg.MaxWidth = W;
            Cfg.MaxHeight = H;
            Cfg.Fps = Fps;
            Cfg.Kbps = Kbps;
            Cfg.Codec = Codec;
            Cfg.Chroma = Chroma;
            Cfg.Color = VideoColor::Sdr;
            return Cfg;
        };

        CheckCase("2560x1600@120 HEVC 4M WAN",
            MakeCfg(2560, 1600, 120, 4000, VideoCodec::Hevc, VideoChroma::Yuv420),
            false, "p3", "two-pass-quarter", 22u, false, false);
        CheckCase("2560x1600@165 HEVC 20M LAN",
            MakeCfg(2560, 1600, 165, 20000, VideoCodec::Hevc, VideoChroma::Yuv420),
            true, "p3", "disabled", 19u, false, false);
        CheckCase("3840x2160@60 HEVC 12M WAN",
            MakeCfg(3840, 2160, 60, 12000, VideoCodec::Hevc, VideoChroma::Yuv420),
            false, "p4", "two-pass-quarter", 20u, false, false);
        CheckCase("3840x2160@120 HEVC 40M LAN",
            MakeCfg(3840, 2160, 120, 40000, VideoCodec::Hevc, VideoChroma::Yuv420),
            true, "p3", "disabled", 0u, false, false);
        CheckCase("3840x2160@120 AV1 8M WAN",
            MakeCfg(3840, 2160, 120, 8000, VideoCodec::Av1, VideoChroma::Yuv420),
            false, "p3", "two-pass-quarter", 24u, false, false);
        CheckCase("2560x1600@60 HEVC 4:4:4 LAN",
            MakeCfg(2560, 1600, 60, 40000, VideoCodec::Hevc, VideoChroma::Yuv444),
            true, "p4", "two-pass-quarter", 0u, false, false);
    }

    auto VerifyNvencHevcClarityColorRoundtrip() -> void
    {
        GstElementFactory* EncFactory = gst_element_factory_find("nvd3d11h265enc");
        GstElementFactory* DecFactory = gst_element_factory_find("d3d11h265dec");
        if (!EncFactory || !DecFactory)
        {
            if (EncFactory) gst_object_unref(EncFactory);
            if (DecFactory) gst_object_unref(DecFactory);
            std::cout << "[NvencHevcRoundtrip] skipped (nvd3d11h265enc/d3d11h265dec unavailable)\n";
            return;
        }
        gst_object_unref(EncFactory);
        gst_object_unref(DecFactory);

        constexpr int StripeW = 40;
        constexpr int W = StripeW * static_cast<int>(Swatches.size());
        constexpr int H = 240;
        lr::VideoConfig Cfg{};
        Cfg.MaxWidth = static_cast<unsigned>(W);
        Cfg.MaxHeight = static_cast<unsigned>(H);
        Cfg.Fps = 60u;
        Cfg.Kbps = 8000u;
        Cfg.Codec = lr::VideoCodec::Hevc;
        Cfg.Chroma = lr::VideoChroma::Yuv420;
        Cfg.Color = lr::VideoColor::Sdr;
        const auto Tuning = lr::media::detail::ComputeNvencTuning(Cfg, true);
        const std::string PipeStr =
            std::string("appsrc name=src format=time caps=\"video/x-raw,format=BGRA,width=") +
            std::to_string(W) + ",height=" + std::to_string(H) +
            ",framerate=60/1,colorimetry=sRGB\" ! d3d11upload ! "
            "d3d11convert gamma-mode=none primaries-mode=none ! "
            "video/x-raw(memory:D3D11Memory),format=NV12,colorimetry=1:3:5:1,width=" +
            std::to_string(W) + ",height=" + std::to_string(H) +
            ",framerate=60/1 ! nvd3d11h265enc preset=" + Tuning.Preset +
            " tune=" + Tuning.Tune + " multi-pass=" + Tuning.MultiPass +
            " rc-mode=vbr const-quality=" + std::to_string(Tuning.ConstQuality) +
            " qp-min-i=" + std::to_string(Tuning.QpMinI) +
            " qp-min-p=" + std::to_string(Tuning.QpMinP) +
            " spatial-aq=" + (Tuning.SpatialAq ? "true" : "false") +
            " temporal-aq=" + (Tuning.TemporalAq ? "true" : "false") +
            " strict-gop=" + (Tuning.StrictGop ? "true" : "false") +
            " zerolatency=true bframes=0 gop-size=-1 aud=false bitrate=8000 max-bitrate=10000 "
            "vbv-buffer-size=4000 ! h265parse ! "
            "video/x-h265,stream-format=byte-stream,alignment=au,profile=main ! "
            "d3d11h265dec ! d3d11convert gamma-mode=none primaries-mode=none ! "
            "video/x-raw(memory:D3D11Memory),format=BGRA,colorimetry=sRGB ! "
            "d3d11download ! appsink name=sink sync=false";

        GError* Err = nullptr;
        GstElement* Pipeline = gst_parse_launch(PipeStr.c_str(), &Err);
        if (!Pipeline || Err)
        {
            const std::string Msg = Err ? Err->message : "parse_launch failed";
            g_clear_error(&Err);
            throw std::runtime_error("NVENC HEVC clarity roundtrip pipeline failed: " + Msg);
        }
        GstElement* Src = gst_bin_get_by_name(GST_BIN(Pipeline), "src");
        GstElement* Sink = gst_bin_get_by_name(GST_BIN(Pipeline), "sink");
        gst_element_set_state(Pipeline, GST_STATE_PLAYING);

        for (int FrameIdx = 0; FrameIdx < 3; ++FrameIdx)
        {
            GstBuffer* Buf = gst_buffer_new_allocate(nullptr, static_cast<gsize>(W) * H * 4, nullptr);
            GstMapInfo Map{};
            gst_buffer_map(Buf, &Map, GST_MAP_WRITE);
            for (int Y = 0; Y < H; ++Y)
            {
                for (int X = 0; X < W; ++X)
                {
                    const auto& Sw = Swatches[static_cast<std::size_t>(X / StripeW)];
                    const std::size_t Off = (static_cast<std::size_t>(Y) * W + X) * 4;
                    Map.data[Off + 0] = Sw.B;
                    Map.data[Off + 1] = Sw.G;
                    Map.data[Off + 2] = Sw.R;
                    Map.data[Off + 3] = Sw.A;
                }
            }
            gst_buffer_unmap(Buf, &Map);
            GST_BUFFER_PTS(Buf) = static_cast<GstClockTime>(FrameIdx) * (GST_SECOND / 60);
            GST_BUFFER_DURATION(Buf) = GST_SECOND / 60;
            gst_app_src_push_buffer(GST_APP_SRC(Src), Buf);
        }
        gst_app_src_end_of_stream(GST_APP_SRC(Src));

        GstSample* LastSample = nullptr;
        for (;;)
        {
            GstSample* Sample = gst_app_sink_try_pull_sample(GST_APP_SINK(Sink), 3 * GST_SECOND);
            if (!Sample)
            {
                break;
            }
            if (LastSample)
            {
                gst_sample_unref(LastSample);
            }
            LastSample = Sample;
        }
        if (!LastSample)
        {
            gst_element_set_state(Pipeline, GST_STATE_NULL);
            gst_object_unref(Src);
            gst_object_unref(Sink);
            gst_object_unref(Pipeline);
            throw std::runtime_error("no output sample from NVENC HEVC clarity roundtrip");
        }

        GstVideoInfo Info{};
        gst_video_info_from_caps(&Info, gst_sample_get_caps(LastSample));
        GstVideoFrame Frame{};
        if (!gst_video_frame_map(&Frame, &Info, gst_sample_get_buffer(LastSample), GST_MAP_READ))
        {
            gst_sample_unref(LastSample);
            gst_element_set_state(Pipeline, GST_STATE_NULL);
            gst_object_unref(Src);
            gst_object_unref(Sink);
            gst_object_unref(Pipeline);
            throw std::runtime_error("failed to map NVENC HEVC decoded frame");
        }
        const auto* Data = static_cast<const std::uint8_t*>(GST_VIDEO_FRAME_PLANE_DATA(&Frame, 0));
        const auto Stride = GST_VIDEO_FRAME_PLANE_STRIDE(&Frame, 0);
        const auto* Row = Data + (H / 2) * Stride;
        for (std::size_t I = 0; I < Swatches.size(); ++I)
        {
            const int X = static_cast<int>(I) * StripeW + StripeW / 2;
            const int B = Row[X * 4 + 0];
            const int G = Row[X * 4 + 1];
            const int R = Row[X * 4 + 2];
            CheckChannelTolerance("NVENC-HEVC-QVBR-2PQ-TAQ", Swatches[I], {R, G, B}, 2);
        }
        gst_video_frame_unmap(&Frame);
        gst_sample_unref(LastSample);
        gst_element_set_state(Pipeline, GST_STATE_NULL);
        gst_object_unref(Src);
        gst_object_unref(Sink);
        gst_object_unref(Pipeline);
    }
} // namespace

int main()
{
    try
    {
        lr::media::Initialize({});
        VerifyHdrToSdrShader(80.0f);
        VerifyHdrToSdrShader(240.0f);
        VerifySdrD3d11Convert("NV12");
        VerifySdrD3d11Convert("Y444");
        VerifySdrD3d11Convert("P010_10LE");
        VerifyNvencTuningMatrix();
        VerifyNvencHevcClarityColorRoundtrip();
        std::cout << "ColorAccuracy passed: all SDR grayscale swatches within tolerance\n";
        return 0;
    }
    catch (const std::exception& Error)
    {
        std::cerr << "ColorAccuracy failed: " << Error.what() << "\n";
        return 1;
    }
}
#else
int main()
{
    return 77;
}
#endif
