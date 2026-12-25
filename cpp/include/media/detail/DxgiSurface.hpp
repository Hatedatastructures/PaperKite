#pragma once

/** @file
 * @brief 由 Windows 桌面与手机会话各自持有的 D3D11 视频画面。调用方持有呈现锁。
 */
#ifdef _WIN32
#include <gst/d3d11/gstd3d11.h>
#include <media/Endpoint.hpp>

#include <d3d11.h>
#include <dxgi1_5.h>
#include <windows.h>
#include <wrl/client.h>

#include <array>

namespace lr::media::detail
{
    struct ScreenDelta;
    enum class SurfaceMode
    {
        Desktop,
        Phone
    };

    struct PresentRects
    {
        RECT Src{};
        RECT Dst{};
    };

    /** @brief 计算呈现源裁切矩形与目标矩形；ZoomOneToOne 开启时与 SessionState::ActiveVideoViewport 的 ComputeDocumentViewport 保持零像素偏差。 */
    [[nodiscard]] auto ComputePresentRects(SurfaceMode Mode, int ClientW, int ClientH,
        int SrcW, int SrcH, bool ZoomOneToOne) noexcept -> PresentRects;

    class DxgiSurface
    {
    public:
        DxgiSurface(HWND Window, SurfaceMode Mode) noexcept : Window_(Window), Mode_(Mode)
        {
        }

        ~DxgiSurface()
        {
            Reset();
        }

        DxgiSurface(const DxgiSurface&) = delete;
        auto operator=(const DxgiSurface&) -> DxgiSurface& = delete;

        /** @brief 借用样本至返回。仅在交换链提交结果为 S_OK 时返回真。 */
        auto Present(GstSample* Sample, const ScreenDelta* Delta = nullptr, bool Repaint = false) noexcept -> bool;
        auto SetZoomOneToOne(bool Enabled) noexcept -> void { ZoomOneToOne_ = Enabled; }
        [[nodiscard]] auto CopyCanvas() const -> std::shared_ptr<const VideoStill>;
        auto Reset() noexcept -> void;
        [[nodiscard]] auto ZeroCopyFrames() const noexcept -> std::uint64_t { return ZeroCopyFrames_; }
        [[nodiscard]] auto CrossAdapterCopyFrames() const noexcept -> std::uint64_t { return CrossAdapterCopyFrames_; }
        [[nodiscard]] auto LastGpuPresentMs() const noexcept -> double { return LastGpuPresentMs_; }

    private:
        /** @brief 呈现着色器常量缓冲，严格按 16 字节对齐。 */
        struct ShaderParams
        {
            float SrcW = 1.0f;
            float SrcH = 1.0f;
            float InvSrcW = 1.0f;
            float InvSrcH = 1.0f;
            float ValidW = 1.0f;
            float ValidH = 1.0f;
            float DstW = 1.0f;
            float DstH = 1.0f;
            float Param0 = 0.0f;
            float Param1 = 0.0f;
            float Param2 = 0.0f;
            float Param3 = 0.0f;
            float IsFullRange = 1.0f;
            float IsBt601 = 0.0f;
            float SrcOriginX = 0.0f;
            float SrcOriginY = 0.0f;
        };
        static_assert(sizeof(ShaderParams) == 64);

        auto EnsureOutputView() noexcept -> bool;
        auto EnsureBackbufferRtv() noexcept -> bool;
        auto EnsureShaders() noexcept -> bool;
        auto EnsureIntermediateTex(UINT Width, UINT Height,
            Microsoft::WRL::ComPtr<ID3D11Texture2D>& Tex,
            Microsoft::WRL::ComPtr<ID3D11RenderTargetView>& Rtv,
            Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& Srv,
            UINT& CachedW, UINT& CachedH) noexcept -> bool;
        auto ReleaseCudaY444() noexcept -> void;
        auto UploadCudaY444(GstBuffer* Buf, const GstVideoInfo& Info, UINT ClientW, UINT ClientH) noexcept -> bool;
        auto DrawShaderPass(ID3D11PixelShader* Shader, ID3D11ShaderResourceView* Srv0,
            ID3D11ShaderResourceView* Srv1, ID3D11ShaderResourceView* Srv2,
            ID3D11RenderTargetView* TargetRtv, const RECT& ViewportRect,
            const ShaderParams& Params) noexcept -> void;
        auto Prepare(GstD3D11Device* IncomingDev, UINT ClientW, UINT ClientH, UINT TexW, UINT TexH) noexcept
            -> bool;
        auto RenderWithShader(ID3D11Texture2D* SrcTex, const D3D11_TEXTURE2D_DESC& SrcDesc, UINT SubIdx,
            ID3D11RenderTargetView* TargetRtv, UINT TargetW, UINT TargetH, const RECT& DstRect,
            UINT InfoW, UINT InfoH, bool IsFullRange, bool IsBt601, bool AllowSharpen,
            bool ClearLetterbox, UINT OriginX = 0, UINT OriginY = 0) noexcept -> bool;
        auto RenderY444WithShader(ID3D11ShaderResourceView* SrvY, ID3D11ShaderResourceView* SrvU,
            ID3D11ShaderResourceView* SrvV, UINT SrcW, UINT SrcH, ID3D11RenderTargetView* TargetRtv,
            UINT TargetW, UINT TargetH, const RECT& DstRect, UINT InfoW, UINT InfoH,
            bool IsFullRange, bool IsBt601, bool AllowSharpen, bool ClearLetterbox,
            UINT OriginX = 0, UINT OriginY = 0) noexcept -> bool;

        const HWND Window_;
        const SurfaceMode Mode_;
        GstD3D11Device* GstDevice_ = nullptr;
        Microsoft::WRL::ComPtr<ID3D11Device> Device_;
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> Context_;
        Microsoft::WRL::ComPtr<ID3D11VideoDevice> VideoDevice_;
        Microsoft::WRL::ComPtr<ID3D11VideoContext> VideoContext_;
        Microsoft::WRL::ComPtr<IDXGISwapChain1> SwapChain_;
        HANDLE FrameLatencyWaitable_ = nullptr;
        Microsoft::WRL::ComPtr<ID3D11VideoProcessorEnumerator> Enumerator_;
        Microsoft::WRL::ComPtr<ID3D11VideoProcessor> Processor_;
        Microsoft::WRL::ComPtr<ID3D11VideoProcessorOutputView> OutputView_;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> BackbufferRtv_;
        Microsoft::WRL::ComPtr<ID3D11VertexShader> VertexShader_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader> CopyShader_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader> Nv12BilateralShader_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader> Nv12BilateralSharpenShader_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader> Y444ToRgbShader_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader> Lanczos2ArShader_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader> FsrEasuShader_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader> PostSharpenShader_;
        Microsoft::WRL::ComPtr<ID3D11SamplerState> LinearSampler_;
        Microsoft::WRL::ComPtr<ID3D11Buffer> ParamsBuffer_;
        std::array<Microsoft::WRL::ComPtr<ID3D11Texture2D>, 3> Y444Tex_{};
        std::array<Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>, 3> Y444Srv_{};
        std::array<void*, 3> Y444CudaRes_{};
        void* Y444CudaCtx_ = nullptr;
        UINT Y444W_ = 0;
        UINT Y444H_ = 0;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> ShaderCopyTex_;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> ShaderCopySrv0_;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> ShaderCopySrv1_;
        UINT ShaderCopyW_ = 0;
        UINT ShaderCopyH_ = 0;
        DXGI_FORMAT ShaderCopyFmt_ = DXGI_FORMAT_UNKNOWN;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> SourceRgbTex_;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> SourceRgbRtv_;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> SourceRgbSrv_;
        UINT SourceRgbW_ = 0;
        UINT SourceRgbH_ = 0;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> StageTex_;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> StageRtv_;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> StageSrv_;
        UINT StageW_ = 0;
        UINT StageH_ = 0;
        bool ShadersAttempted_ = false;
        bool ShadersReady_ = false;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> FallbackInputTex_;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> Canvas_;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> CanvasRtv_;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> CanvasSrv_;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> MoveScratch_;
        bool HasRegions_ = false;
        UINT CanvasWidth_ = 0, CanvasHeight_ = 0;

        UINT SwapW_ = 0;
        UINT SwapH_ = 0;
        UINT SwapFlags_ = 0;
        UINT SrcW_ = 0;
        UINT SrcH_ = 0;
        UINT VpOutW_ = 0;
        UINT VpOutH_ = 0;
        DXGI_FORMAT FallbackFmt_ = DXGI_FORMAT_UNKNOWN;
        bool TearingSupported_ = false;
        bool ZoomOneToOne_ = false;
        std::uint64_t ZeroCopyFrames_ = 0;
        std::uint64_t CrossAdapterCopyFrames_ = 0;
        double LastGpuPresentMs_ = 0.0;
    };
} // namespace lr::media::detail
#endif
