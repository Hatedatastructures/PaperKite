#include "HdrCaptureState.hpp"
#include "CaptureTiming.hpp"
#include <media/LatencyLab.hpp>
#include "WinThreadPolicy.hpp"

#ifdef _WIN32
#include <algorithm>
#include <chrono>
#include <cstring>
#include <vector>

namespace lr::media
{
    namespace
    {
        constexpr std::uint8_t CursorModeOpaque = 0u;
        constexpr std::uint8_t CursorModeTransparent = 64u;
        constexpr std::uint8_t CursorModeInvert = 128u;
        constexpr std::uint8_t CursorModeAlpha = 192u;
        constexpr std::uint8_t CursorModeXorColor = 255u;

        [[nodiscard]] auto CurrentThreadOnWinlogon() noexcept -> bool
        {
            wchar_t CurDesk[32]{};
            HDESK ThreadDesk = GetThreadDesktop(GetCurrentThreadId());
            return ThreadDesk &&
                GetUserObjectInformationW(ThreadDesk, UOI_NAME, CurDesk, sizeof(CurDesk), nullptr) !=
                    FALSE &&
                _wcsicmp(CurDesk, L"Winlogon") == 0;
        }

        [[nodiscard]] auto ExtractGdiCursorPixels(HCURSOR Cursor, UINT& OutW, UINT& OutH,
            POINT& OutHotspot, std::vector<std::uint32_t>& OutBgra,
            std::vector<std::uint8_t>& OutModes) noexcept -> bool
        {
            if (!Cursor)
            {
                return false;
            }
            ICONINFO Info{};
            if (!GetIconInfo(Cursor, &Info))
            {
                return false;
            }
            struct IconGuard
            {
                HBITMAP Mask = nullptr;
                HBITMAP Color = nullptr;
                ~IconGuard()
                {
                    if (Mask) DeleteObject(Mask);
                    if (Color) DeleteObject(Color);
                }
            } Guard{Info.hbmMask, Info.hbmColor};

            BITMAP Bm{};
            const bool HasColor = Info.hbmColor != nullptr;
            if (!GetObjectW(HasColor ? Info.hbmColor : Info.hbmMask, sizeof(Bm), &Bm) ||
                Bm.bmWidth <= 0 || Bm.bmHeight <= 0)
            {
                return false;
            }
            const int W = Bm.bmWidth;
            const int H = HasColor ? Bm.bmHeight : (Bm.bmHeight / 2);
            if (W <= 0 || H <= 0 || W > 256 || H > 256)
            {
                return false;
            }
            HDC ScreenDc = GetDC(nullptr);
            if (!ScreenDc)
            {
                return false;
            }
            struct DcGuard
            {
                HDC Dc = nullptr;
                ~DcGuard()
                {
                    if (Dc) ReleaseDC(nullptr, Dc);
                }
            } ReleaseGuard{ScreenDc};

            auto ReadDib = [&](HBITMAP Bmp, int ReadW, int ReadH, std::vector<std::uint32_t>& Dst) -> bool
            {
                BITMAPINFO Bi{};
                Bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                Bi.bmiHeader.biWidth = ReadW;
                Bi.bmiHeader.biHeight = -ReadH;
                Bi.bmiHeader.biPlanes = 1;
                Bi.bmiHeader.biBitCount = 32;
                Bi.bmiHeader.biCompression = BI_RGB;
                Dst.resize(static_cast<std::size_t>(ReadW) * static_cast<std::size_t>(ReadH));
                return GetDIBits(ScreenDc, Bmp, 0, static_cast<UINT>(ReadH), Dst.data(), &Bi,
                           DIB_RGB_COLORS) != 0;
            };

            const std::size_t PixelCount = static_cast<std::size_t>(W) * static_cast<std::size_t>(H);
            OutBgra.assign(PixelCount, 0u);
            OutModes.assign(PixelCount, CursorModeTransparent);
            if (HasColor)
            {
                if (!ReadDib(Info.hbmColor, W, H, OutBgra))
                {
                    return false;
                }
                bool AnyAlpha = false;
                for (const std::uint32_t Px : OutBgra)
                {
                    if ((Px >> 24) != 0u)
                    {
                        AnyAlpha = true;
                        break;
                    }
                }
                if (AnyAlpha)
                {
                    for (std::size_t I = 0; I < PixelCount; ++I)
                    {
                        const std::uint32_t A = (OutBgra[I] >> 24) & 0xFFu;
                        OutModes[I] = A == 0u ? CursorModeTransparent
                            : A == 255u       ? CursorModeOpaque
                                              : CursorModeAlpha;
                    }
                }
                else if (Info.hbmMask)
                {
                    std::vector<std::uint32_t> MaskPx;
                    if (ReadDib(Info.hbmMask, W, H, MaskPx))
                    {
                        for (std::size_t I = 0; I < PixelCount; ++I)
                        {
                            const bool MaskWhite = (MaskPx[I] & 0x00FFFFFFu) != 0u;
                            if (!MaskWhite)
                            {
                                OutBgra[I] |= 0xFF000000u;
                                OutModes[I] = CursorModeOpaque;
                            }
                            else if ((OutBgra[I] & 0x00FFFFFFu) == 0u)
                            {
                                OutModes[I] = CursorModeTransparent;
                            }
                            else
                            {
                                OutModes[I] = CursorModeXorColor;
                            }
                        }
                    }
                    else
                    {
                        OutModes.assign(PixelCount, CursorModeOpaque);
                    }
                }
                else
                {
                    OutModes.assign(PixelCount, CursorModeOpaque);
                }
            }
            else
            {
                std::vector<std::uint32_t> MaskBoth;
                if (!ReadDib(Info.hbmMask, W, H * 2, MaskBoth))
                {
                    return false;
                }
                for (std::size_t I = 0; I < PixelCount; ++I)
                {
                    const bool AndWhite = (MaskBoth[I] & 0x00FFFFFFu) != 0u;
                    const bool XorWhite = (MaskBoth[PixelCount + I] & 0x00FFFFFFu) != 0u;
                    if (AndWhite && !XorWhite)
                    {
                        OutModes[I] = CursorModeTransparent;
                    }
                    else if (!AndWhite && !XorWhite)
                    {
                        OutBgra[I] = 0xFF000000u;
                        OutModes[I] = CursorModeOpaque;
                    }
                    else if (!AndWhite && XorWhite)
                    {
                        OutBgra[I] = 0xFFFFFFFFu;
                        OutModes[I] = CursorModeOpaque;
                    }
                    else
                    {
                        OutBgra[I] = 0xFFFFFFFFu;
                        OutModes[I] = CursorModeInvert;
                    }
                }
            }
            OutW = static_cast<UINT>(W);
            OutH = static_cast<UINT>(H);
            OutHotspot = {static_cast<LONG>(Info.xHotspot), static_cast<LONG>(Info.yHotspot)};
            return true;
        }
    } // namespace
    auto WgcCapture::CaptureState::TryInitDxgiDuplication(HMONITOR Handle, bool AllowPrimaryFallback)
        -> bool
    {
        using Microsoft::WRL::ComPtr;
        detail::AttachCurrentThreadToInputDesktop();
        auto* NvencNative = gst_d3d11_device_get_device_handle(Device.get());
        ComPtr<IDXGIDevice> NvencDxgi;
        if (!NvencNative || FAILED(NvencNative->QueryInterface(IID_PPV_ARGS(NvencDxgi.GetAddressOf()))))
        {
            return false;
        }
        ComPtr<IDXGIAdapter> NvencAdapter;
        if (FAILED(NvencDxgi->GetAdapter(NvencAdapter.GetAddressOf())))
        {
            return false;
        }
        DXGI_ADAPTER_DESC NvencAdapterDesc{};
        if (FAILED(NvencAdapter->GetDesc(&NvencAdapterDesc)))
        {
            return false;
        }

        // 先在 NVENC 所在显卡查找（单显卡/独显直连零拷贝），找不到再遍历全部 DXGI 显卡（兼容双显卡笔记本核显屏 + 独显 NVENC + SudoVDA）
        ComPtr<IDXGIAdapter1> FoundAdapter;
        ComPtr<IDXGIOutput> Matched;
        DXGI_OUTPUT_DESC MatchedDesc{};
        bool SameAdapter = false;

        auto ScanAdapter = [&](IDXGIAdapter* Candidate, bool IsNvencAdapter, HMONITOR Wanted) -> bool
        {
            for (UINT Idx = 0;; ++Idx)
            {
                ComPtr<IDXGIOutput> Output;
                if (Candidate->EnumOutputs(Idx, Output.GetAddressOf()) == DXGI_ERROR_NOT_FOUND)
                {
                    break;
                }
                DXGI_OUTPUT_DESC Desc{};
                if (FAILED(Output->GetDesc(&Desc)) || !Desc.AttachedToDesktop)
                {
                    continue;
                }
                if (Wanted == nullptr || Desc.Monitor == Wanted)
                {
                    Matched = Output;
                    MatchedDesc = Desc;
                    SameAdapter = IsNvencAdapter;
                    return true;
                }
            }
            return false;
        };

        auto FindOnAllAdapters = [&](HMONITOR Wanted) -> bool
        {
            // 每次都新建 DXGI Factory 枚举（避免旧 IDXGIDevice->GetAdapter 缓存过期输出列表，
            // 确保新建 SudoVDA 扩展虚拟屏挂载后立即在同一 GPU 上零拷贝发现！）
            ComPtr<IDXGIFactory1> Factory;
            if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(Factory.GetAddressOf()))))
            {
                for (UINT AIdx = 0;; ++AIdx)
                {
                    ComPtr<IDXGIAdapter1> Cand;
                    if (Factory->EnumAdapters1(AIdx, Cand.GetAddressOf()) == DXGI_ERROR_NOT_FOUND)
                    {
                        break;
                    }
                    DXGI_ADAPTER_DESC1 CandDesc{};
                    if (FAILED(Cand->GetDesc1(&CandDesc)))
                    {
                        continue;
                    }
                    const bool IsSame =
                        CandDesc.AdapterLuid.LowPart == NvencAdapterDesc.AdapterLuid.LowPart &&
                        CandDesc.AdapterLuid.HighPart == NvencAdapterDesc.AdapterLuid.HighPart;
                    if (ScanAdapter(Cand.Get(), IsSame, Wanted))
                    {
                        if (!IsSame)
                        {
                            FoundAdapter = Cand;
                        }
                        return true;
                    }
                }
            }
            return ScanAdapter(NvencAdapter.Get(), true, Wanted);
        };

        if (!FindOnAllAdapters(Handle))
        {
            if (Handle != nullptr && !AllowPrimaryFallback)
            {
                return false;
            }
            if (Handle != nullptr)
            {
                (void)FindOnAllAdapters(nullptr);
            }
        }
        if (!Matched)
        {
            return false;
        }

        ComPtr<IDXGIOutput1> Output1;
        if (FAILED(Matched.As(&Output1)))
        {
            return false;
        }

        auto CreateDedicatedCaptureDevice = [&](IDXGIAdapter* Adapter, ComPtr<ID3D11Device>& OutDev,
                                                ComPtr<ID3D11DeviceContext>& OutCtx) -> bool
        {
            const D3D_FEATURE_LEVEL Levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
            const HRESULT DevHr = D3D11CreateDevice(Adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                D3D11_CREATE_DEVICE_BGRA_SUPPORT, Levels, static_cast<UINT>(std::size(Levels)),
                D3D11_SDK_VERSION, OutDev.ReleaseAndGetAddressOf(), nullptr,
                OutCtx.ReleaseAndGetAddressOf());
            if (FAILED(DevHr))
            {
                return false;
            }
            ComPtr<IDXGIDevice> CapDxgi;
            if (SUCCEEDED(OutDev.As(&CapDxgi)))
            {
                CapDxgi->SetGPUThreadPriority(7);
            }
            return true;
        };

        ComPtr<IDXGIOutputDuplication> Dupl;
        HRESULT DuplHr = E_FAIL;
        auto TryDuplicate = [&](ID3D11Device* Dev, int MaxAttempts = 6) -> HRESULT
        {
            HRESULT Hr = E_FAIL;
            for (int Attempt = 0; Attempt < MaxAttempts; ++Attempt)
            {
                detail::AttachCurrentThreadToInputDesktop();
                Hr = Output1->DuplicateOutput(Dev, Dupl.ReleaseAndGetAddressOf());
                if (SUCCEEDED(Hr))
                {
                    return Hr;
                }
                // DXGI_ERROR_UNSUPPORTED 属于永久性跨显卡不支持，绝不浪费 240ms 重试以免切屏超时失步。
                if (Hr != E_ACCESSDENIED && Hr != DXGI_ERROR_NOT_CURRENTLY_AVAILABLE &&
                    Hr != DXGI_ERROR_SESSION_DISCONNECTED)
                {
                    break;
                }
                if (Attempt + 1 < MaxAttempts)
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(30));
                }
            }
            return Hr;
        };

        // 关键解耦：严禁在 NVENC 使用的同一个 ID3D11Device (NvencNative) 上创建 IDXGIOutputDuplication！
        // 同设备 DuplicateOutput 会让 NVIDIA WDDM 驱动把 NvEncLockBitstream 与 DWM VSync 帧锁串行化。
        // 始终在同一显卡（或输出显卡）创建独立采集 ID3D11Device，通过双缓冲 SharedTexture + ID3D11Fence 零拷贝桥接至 NVENC！
        ComPtr<ID3D11Device> CapDev;
        ComPtr<ID3D11DeviceContext> CapCtx;
        if (SameAdapter)
        {
            if (!CreateDedicatedCaptureDevice(NvencAdapter.Get(), CapDev, CapCtx))
            {
                return false;
            }
            DuplHr = TryDuplicate(CapDev.Get(), 6);
        }
        else
        {
            // 优先单次尝试在 NVENC 所在显卡上用独立采集设备直采 IDD/SudoVDA 虚拟屏（不重试 DXGI_ERROR_UNSUPPORTED）
            if (CreateDedicatedCaptureDevice(NvencAdapter.Get(), CapDev, CapCtx))
            {
                DuplHr = TryDuplicate(CapDev.Get(), 1);
                if (SUCCEEDED(DuplHr))
                {
                    SameAdapter = true;
                }
            }
            if (FAILED(DuplHr))
            {
                if (!CreateDedicatedCaptureDevice(FoundAdapter.Get(), CapDev, CapCtx))
                {
                    return false;
                }
                DuplHr = TryDuplicate(CapDev.Get(), 6);
            }
        }
        if (FAILED(DuplHr))
        {
            return false;
        }

        const int W = MatchedDesc.DesktopCoordinates.right - MatchedDesc.DesktopCoordinates.left;
        const int H = MatchedDesc.DesktopCoordinates.bottom - MatchedDesc.DesktopCoordinates.top;
        if (W <= 0 || H <= 0)
        {
            return false;
        }

        detail::D3d11DeviceLock Lock(Device.get());
        DxgiDupl = std::move(Dupl);
        DxgiSameAdapter = SameAdapter;
        DxgiUnrotated = MatchedDesc.Rotation == DXGI_MODE_ROTATION_IDENTITY;
        DxgiUseStagingBridge = false;
        DxgiCapDev = std::move(CapDev);
        DxgiCapCtx = std::move(CapCtx);
        CurrentMonitor = MatchedDesc.Monitor;
        CurrentMonitorRect = MatchedDesc.DesktopCoordinates;
        Dimensions = {W, H};
        CanvasInitialized = false;
        SeededStaticFrame = false;
        MoveScratch.Reset();
        CanvasTex.Reset();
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
        LastSubmittedSlot = 0;
        DxgiCursor.DxgiSeen = false;
        DxgiCursor.Visible = false;
        DxgiCursor.Width = 0;
        DxgiCursor.Height = 0;
        DxgiCursor.CachedGdiCursor = nullptr;
        DxgiCursor.LastRenderedVisible = false;
        DxgiCursor.TextureDirty = true;
        CapCtx4.Reset();
        NvencCtx4.Reset();
        CapFence.Reset();
        NvencFence.Reset();
        SharedFenceValue = 0;
        SharedRingIndex = 0;
        StagingSrcTex.Reset();
        return InitDxgiBridgeResourcesLocked(NvencNative, W, H, SameAdapter);
    }

    auto WgcCapture::CaptureState::ApplyDxgiDirtyAndMoveRectsLocked(ID3D11Texture2D* AcquiredTex,
        bool FullCopy, const DXGI_OUTDUPL_MOVE_RECT* Moves, UINT MoveCount, const RECT* Dirties,
        UINT DirtyCount)
        -> void
    {
        auto* CapCtx = DxgiCapCtx.Get();
        if (FullCopy)
        {
            CapCtx->CopyResource(CanvasTex.Get(), AcquiredTex);
            CanvasInitialized = true;
            return;
        }
        if (MoveCount > 0)
        {
            if (!MoveScratch)
            {
                D3D11_TEXTURE2D_DESC ScratchDesc{};
                CanvasTex->GetDesc(&ScratchDesc);
                (void)DxgiCapDev->CreateTexture2D(&ScratchDesc, nullptr, MoveScratch.GetAddressOf());
            }
            if (MoveScratch)
            {
                for (UINT I = 0; I < MoveCount; ++I)
                {
                    const auto& M = Moves[I];
                    const int W = M.DestinationRect.right - M.DestinationRect.left;
                    const int H = M.DestinationRect.bottom - M.DestinationRect.top;
                    if (W <= 0 || H <= 0)
                    {
                        continue;
                    }
                    D3D11_BOX SrcBox{
                        static_cast<UINT>(std::clamp<int>(M.SourcePoint.x, 0, Dimensions.Width)),
                        static_cast<UINT>(std::clamp<int>(M.SourcePoint.y, 0, Dimensions.Height)),
                        0,
                        static_cast<UINT>(std::clamp<int>(M.SourcePoint.x + W, 0, Dimensions.Width)),
                        static_cast<UINT>(std::clamp<int>(M.SourcePoint.y + H, 0, Dimensions.Height)),
                        1};
                    if (SrcBox.right <= SrcBox.left || SrcBox.bottom <= SrcBox.top)
                    {
                        continue;
                    }
                    CapCtx->CopySubresourceRegion(MoveScratch.Get(), 0,
                        static_cast<UINT>(
                            std::clamp<int>(M.DestinationRect.left, 0, Dimensions.Width)),
                        static_cast<UINT>(
                            std::clamp<int>(M.DestinationRect.top, 0, Dimensions.Height)),
                        0, CanvasTex.Get(), 0, &SrcBox);
                }
                for (UINT I = 0; I < MoveCount; ++I)
                {
                    const auto& M = Moves[I];
                    D3D11_BOX DstBox{
                        static_cast<UINT>(
                            std::clamp<int>(M.DestinationRect.left, 0, Dimensions.Width)),
                        static_cast<UINT>(
                            std::clamp<int>(M.DestinationRect.top, 0, Dimensions.Height)),
                        0,
                        static_cast<UINT>(
                            std::clamp<int>(M.DestinationRect.right, 0, Dimensions.Width)),
                        static_cast<UINT>(
                            std::clamp<int>(M.DestinationRect.bottom, 0, Dimensions.Height)),
                        1};
                    if (DstBox.right <= DstBox.left || DstBox.bottom <= DstBox.top)
                    {
                        continue;
                    }
                    CapCtx->CopySubresourceRegion(CanvasTex.Get(), 0, DstBox.left, DstBox.top, 0,
                        MoveScratch.Get(), 0, &DstBox);
                }
            }
            else
            {
                CapCtx->CopyResource(CanvasTex.Get(), AcquiredTex);
            }
        }
        for (UINT I = 0; I < DirtyCount; ++I)
        {
            D3D11_BOX Box{
                static_cast<UINT>(std::clamp<int>(Dirties[I].left, 0, Dimensions.Width)),
                static_cast<UINT>(std::clamp<int>(Dirties[I].top, 0, Dimensions.Height)),
                0,
                static_cast<UINT>(std::clamp<int>(Dirties[I].right, 0, Dimensions.Width)),
                static_cast<UINT>(std::clamp<int>(Dirties[I].bottom, 0, Dimensions.Height)),
                1};
            if (Box.right <= Box.left || Box.bottom <= Box.top)
            {
                continue;
            }
            CapCtx->CopySubresourceRegion(CanvasTex.Get(), 0, Box.left, Box.top, 0, AcquiredTex, 0,
                &Box);
        }
    }

    auto WgcCapture::CaptureState::UpdateDxgiCursorLocked(const DXGI_OUTDUPL_FRAME_INFO* FrameInfo,
        bool AllowGdiFallback)
        -> bool
    {
        if (FrameInfo)
        {
            if (FrameInfo->LastMouseUpdateTime.QuadPart != 0)
            {
                DxgiCursor.DxgiSeen = true;
                DxgiCursor.Visible = FrameInfo->PointerPosition.Visible != FALSE;
                DxgiCursor.Pos = FrameInfo->PointerPosition.Position;
            }
            if (FrameInfo->PointerShapeBufferSize != 0 && DxgiDupl)
            {
                if (DxgiCursor.RawShape.size() < FrameInfo->PointerShapeBufferSize)
                {
                    DxgiCursor.RawShape.resize(FrameInfo->PointerShapeBufferSize);
                }
                UINT Required = 0;
                DXGI_OUTDUPL_POINTER_SHAPE_INFO ShapeInfo{};
                if (SUCCEEDED(DxgiDupl->GetFramePointerShape(FrameInfo->PointerShapeBufferSize,
                        DxgiCursor.RawShape.data(), &Required, &ShapeInfo)) &&
                    ShapeInfo.Width > 0 && ShapeInfo.Width <= 512 && ShapeInfo.Pitch > 0)
                {
                    const UINT W = ShapeInfo.Width;
                    const UINT H = ShapeInfo.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MONOCHROME
                        ? (ShapeInfo.Height / 2u)
                        : ShapeInfo.Height;
                    if (H > 0 && H <= 512)
                    {
                        const std::size_t Count = static_cast<std::size_t>(W) * static_cast<std::size_t>(H);
                        DxgiCursor.BgraPixels.assign(Count, 0u);
                        DxgiCursor.ModePixels.assign(Count, CursorModeTransparent);
                        if (ShapeInfo.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MONOCHROME)
                        {
                            for (UINT Y = 0; Y < H; ++Y)
                            {
                                const std::size_t AndRow = static_cast<std::size_t>(Y) * ShapeInfo.Pitch;
                                const std::size_t XorRow = static_cast<std::size_t>(Y + H) * ShapeInfo.Pitch;
                                if (XorRow + (W + 7u) / 8u > Required)
                                {
                                    break;
                                }
                                for (UINT X = 0; X < W; ++X)
                                {
                                    const std::uint8_t Bit = static_cast<std::uint8_t>(0x80u >> (X & 7u));
                                    const bool AndSet = (DxgiCursor.RawShape[AndRow + (X >> 3u)] & Bit) != 0u;
                                    const bool XorSet = (DxgiCursor.RawShape[XorRow + (X >> 3u)] & Bit) != 0u;
                                    const std::size_t Idx = static_cast<std::size_t>(Y) * W + X;
                                    if (AndSet && !XorSet)
                                    {
                                        DxgiCursor.ModePixels[Idx] = CursorModeTransparent;
                                    }
                                    else if (!AndSet && !XorSet)
                                    {
                                        DxgiCursor.BgraPixels[Idx] = 0xFF000000u;
                                        DxgiCursor.ModePixels[Idx] = CursorModeOpaque;
                                    }
                                    else if (!AndSet && XorSet)
                                    {
                                        DxgiCursor.BgraPixels[Idx] = 0xFFFFFFFFu;
                                        DxgiCursor.ModePixels[Idx] = CursorModeOpaque;
                                    }
                                    else
                                    {
                                        DxgiCursor.BgraPixels[Idx] = 0xFFFFFFFFu;
                                        DxgiCursor.ModePixels[Idx] = CursorModeInvert;
                                    }
                                }
                            }
                        }
                        else if (ShapeInfo.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_COLOR)
                        {
                            for (UINT Y = 0; Y < H; ++Y)
                            {
                                const std::size_t RowOff = static_cast<std::size_t>(Y) * ShapeInfo.Pitch;
                                if (RowOff + static_cast<std::size_t>(W) * 4u > Required)
                                {
                                    break;
                                }
                                const auto* Row = reinterpret_cast<const std::uint32_t*>(
                                    DxgiCursor.RawShape.data() + RowOff);
                                for (UINT X = 0; X < W; ++X)
                                {
                                    const std::size_t Idx = static_cast<std::size_t>(Y) * W + X;
                                    const std::uint32_t Px = Row[X];
                                    const std::uint32_t A = (Px >> 24) & 0xFFu;
                                    DxgiCursor.BgraPixels[Idx] = Px;
                                    DxgiCursor.ModePixels[Idx] = A == 0u ? CursorModeTransparent
                                        : A == 255u                      ? CursorModeOpaque
                                                                         : CursorModeAlpha;
                                }
                            }
                        }
                        else if (ShapeInfo.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MASKED_COLOR)
                        {
                            for (UINT Y = 0; Y < H; ++Y)
                            {
                                const std::size_t RowOff = static_cast<std::size_t>(Y) * ShapeInfo.Pitch;
                                if (RowOff + static_cast<std::size_t>(W) * 4u > Required)
                                {
                                    break;
                                }
                                const auto* Row = reinterpret_cast<const std::uint32_t*>(
                                    DxgiCursor.RawShape.data() + RowOff);
                                for (UINT X = 0; X < W; ++X)
                                {
                                    const std::size_t Idx = static_cast<std::size_t>(Y) * W + X;
                                    const std::uint32_t Px = Row[X];
                                    const std::uint32_t Mask = (Px >> 24) & 0xFFu;
                                    if (Mask == 0u)
                                    {
                                        DxgiCursor.BgraPixels[Idx] = Px | 0xFF000000u;
                                        DxgiCursor.ModePixels[Idx] = CursorModeOpaque;
                                    }
                                    else if ((Px & 0x00FFFFFFu) == 0u)
                                    {
                                        DxgiCursor.ModePixels[Idx] = CursorModeTransparent;
                                    }
                                    else
                                    {
                                        DxgiCursor.BgraPixels[Idx] = Px & 0x00FFFFFFu;
                                        DxgiCursor.ModePixels[Idx] = CursorModeXorColor;
                                    }
                                }
                            }
                        }
                        DxgiCursor.Width = W;
                        DxgiCursor.Height = H;
                        DxgiCursor.Hotspot = {0, 0};
                        DxgiCursor.CachedGdiCursor = nullptr;
                        DxgiCursor.TextureDirty = true;
                        ++DxgiCursor.ShapeRevision;
                    }
                }
            }
        }

        // SudoVDA 等虚拟扩展屏驱动可能不推送 DXGI 指针位置，或首帧尚未收到指针事件；
        // 当请求显示宿主光标且 DXGI 未报告可见指针时，按当前显示器矩形回退查询 GetCursorInfo。
        if (AllowGdiFallback && (!DxgiCursor.DxgiSeen || !DxgiCursor.Visible || DxgiCursor.Width == 0) &&
            !CurrentThreadOnWinlogon())
        {
            CURSORINFO Ci{};
            Ci.cbSize = sizeof(Ci);
            if (GetCursorInfo(&Ci) && (Ci.flags & CURSOR_SHOWING) != 0 && Ci.hCursor)
            {
                RECT Expanded = CurrentMonitorRect;
                InflateRect(&Expanded, 64, 64);
                if (PtInRect(&Expanded, Ci.ptScreenPos))
                {
                    if (Ci.hCursor != DxgiCursor.CachedGdiCursor || DxgiCursor.Width == 0)
                    {
                        UINT W = 0;
                        UINT H = 0;
                        POINT Hot{0, 0};
                        if (ExtractGdiCursorPixels(Ci.hCursor, W, H, Hot, DxgiCursor.BgraPixels,
                                DxgiCursor.ModePixels))
                        {
                            DxgiCursor.Width = W;
                            DxgiCursor.Height = H;
                            DxgiCursor.Hotspot = Hot;
                            DxgiCursor.CachedGdiCursor = Ci.hCursor;
                            DxgiCursor.TextureDirty = true;
                            ++DxgiCursor.ShapeRevision;
                        }
                    }
                    if (DxgiCursor.Width > 0 && DxgiCursor.Height > 0)
                    {
                        DxgiCursor.Pos = {
                            Ci.ptScreenPos.x - CurrentMonitorRect.left - DxgiCursor.Hotspot.x,
                            Ci.ptScreenPos.y - CurrentMonitorRect.top - DxgiCursor.Hotspot.y
                        };
                        DxgiCursor.Visible = true;
                    }
                }
                else
                {
                    DxgiCursor.Visible = false;
                }
            }
            else
            {
                DxgiCursor.Visible = false;
            }
        }

        const bool WantVisible = CursorVisible.load(std::memory_order_acquire) && DxgiCursor.Visible &&
            DxgiCursor.Width > 0 && DxgiCursor.Height > 0;
        if (WantVisible != DxgiCursor.LastRenderedVisible)
        {
            return true;
        }
        return WantVisible && (DxgiCursor.Pos.x != DxgiCursor.LastRenderedPos.x ||
            DxgiCursor.Pos.y != DxgiCursor.LastRenderedPos.y ||
            DxgiCursor.ShapeRevision != DxgiCursor.LastRenderedRevision);
    }

    auto WgcCapture::CaptureState::SubmitCleanSlotWithCursorLocked(std::size_t Slot,
        std::uint64_t WaitFenceVal, Clock::time_point Now, std::chrono::nanoseconds GatePeriod,
        bool AdvanceClock)
        -> GstBuffer*
    {
        if (Stopped || !SharedDstRing[Slot])
        {
            return nullptr;
        }
        const bool DrawCursor = CursorVisible.load(std::memory_order_acquire) && DxgiCursor.Visible &&
            DxgiCursor.Width > 0 && DxgiCursor.Height > 0;
        auto Output = AcquireBuffer();
        if (!Output)
        {
            return nullptr;
        }
        GstMemory* Mem = gst_buffer_peek_memory(Output.get(), 0);
        if (!detail::WriteTexture(Mem,
                [&](ID3D11Texture2D* Target, UINT Index) noexcept
                {
                    if (WaitFenceVal != 0 && NvencCtx4 && NvencFence)
                    {
                        NvencCtx4->Wait(NvencFence.Get(), WaitFenceVal);
                    }
                    Context->CopySubresourceRegion(
                        Target, Index, 0, 0, 0, SharedDstRing[Slot].Get(), 0, nullptr);
                    if (DrawCursor && SharedDstSrv[Slot])
                    {
                        if (auto* TargetRtv =
                                gst_d3d11_memory_get_render_target_view(GST_D3D11_MEMORY_CAST(Mem), 0))
                        {
                            DrawDxgiCursorLocked(TargetRtv, SharedDstSrv[Slot].Get());
                        }
                    }
                }))
        {
            return nullptr;
        }
        DxgiCursor.LastRenderedVisible = DrawCursor;
        if (DrawCursor)
        {
            DxgiCursor.LastRenderedPos = DxgiCursor.Pos;
            DxgiCursor.LastRenderedRevision = DxgiCursor.ShapeRevision;
        }
        if (AdvanceClock)
        {
            Next = detail::AfterCapture(Next, Now, GatePeriod);
        }
        return FinishCapture(std::move(Output), Now);
    }

    auto WgcCapture::CaptureState::StartDxgiThread()
        -> void
    {
        if (!UsesDxgi)
        {
            return;
        }
        {
            std::scoped_lock Guard(Mutex);
            DxgiStarted = true;
        }
        SwitchCv.notify_all();
    }

    auto WgcCapture::CaptureState::StopDxgiThread()
        -> void
    {
        {
            std::scoped_lock Guard(Mutex);
            DxgiStarted = true;
        }
        DxgiThread.request_stop();
        SwitchCv.notify_all();
        if (DxgiThread.joinable())
        {
            DxgiThread.join();
        }
    }

    auto WgcCapture::CaptureState::RunDxgiLoop(std::stop_token Stop, HMONITOR InitialMonitor)
        -> void
    {
        using Microsoft::WRL::ComPtr;
        detail::AttachCurrentThreadToInputDesktop();
        // 使用 ABOVE_NORMAL + MMCSS "Games" + 1ms 时钟域：保证微秒级 DWM 唤醒同时绝不饿死 d3d11convert / NVENC。
        const detail::ScopedMmcssPriority Priority(
            L"Games", nullptr, true, THREAD_PRIORITY_ABOVE_NORMAL);
        const bool AllowFallback = (InitialMonitor == nullptr);
        {
            bool Ready = false;
            for (int Attempt = 0; Attempt < (AllowFallback ? 1 : 8) && !Stop.stop_requested() && !Stopped;
                 ++Attempt)
            {
                {
                    std::scoped_lock Guard(Mutex);
                    Ready = TryInitDxgiDuplication(InitialMonitor, AllowFallback);
                }
                if (Ready)
                {
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(25));
            }
            std::scoped_lock Guard(Mutex);
            DxgiInitOk = Ready;
            DxgiInitDone = true;
        }
        SwitchCv.notify_all();
        if (!DxgiInitOk)
        {
            return;
        }

        // 等待 Endpoint::Start() 将管线切入 PLAYING 并调用 WgcCapture::Start() 后再开始推帧
        {
            std::unique_lock Lock(Mutex);
            SwitchCv.wait(Lock,
                [this, &Stop] { return DxgiStarted || Stopped.load() || Stop.stop_requested(); });
            if (Stopped.load() || Stop.stop_requested())
            {
                return;
            }
        }

        std::vector<std::uint8_t> MetaBuf;
        MetaBuf.reserve(64 * 1024);
        auto FirstFrameWaitSince = Clock::now();
        Clock::time_point NextReplay{};
        // Acquire 成功但申请输出缓冲失败时，下一次脏区只相对于丢失的帧，必须整屏核对。
        bool PreviousSubmitted = false;

        while (!Stop.stop_requested() && !Stopped)
        {
            // 检查是否有热切显示器请求（<15ms 零重连切换桌面/副屏）
            if (const auto SwitchTo = PendingMonitor.exchange(0, std::memory_order_acq_rel);
                SwitchTo != 0)
            {
                PreviousSubmitted = false;
                bool Ok = false;
                GstBuffer* Immediate = nullptr;
                {
                    std::scoped_lock Guard(Mutex);
                    DxgiDupl.Reset();
                    LastFrame.reset();
                    Ok = TryInitDxgiDuplication(reinterpret_cast<HMONITOR>(SwitchTo), false);
                    if (Ok)
                    {
                        RebuildPoolAndCaps(nullptr);
                        // 切屏瞬间立即从新显示器注入首帧，确保新建静止扩展屏 <25ms 秒出画
                        Immediate = SeedStaticFrameLocked();
                        if (Immediate)
                        {
                            SeededStaticFrame = true;
                        }
                    }
                    else
                    {
                        (void)TryInitDxgiDuplication(CurrentMonitor, CurrentMonitor == nullptr);
                        if (DxgiDupl)
                        {
                            RebuildPoolAndCaps(nullptr);
                        }
                    }
                    FirstFrameWaitSince = Clock::now();
                    SwitchSucceeded = Ok;
                    SwitchDone = true;
                }
                SwitchCv.notify_all();
                if (Immediate)
                {
                    PushBufferSerialized(Immediate);
                }
            }

            if (!DxgiDupl)
            {
                PreviousSubmitted = false;
                std::this_thread::sleep_for(std::chrono::milliseconds(8));
                std::scoped_lock Guard(Mutex);
                if (!Stopped && !DxgiDupl)
                {
                    if (TryInitDxgiDuplication(CurrentMonitor, CurrentMonitor == nullptr))
                    {
                        RebuildPoolAndCaps(nullptr);
                        FirstFrameWaitSince = Clock::now();
                    }
                }
                continue;
            }

            // 仅在冷启动首帧尚未通过 appsrc src pad 期间主动让出 D3D11 设备锁；一旦首帧通过即全程零睡眠满血运行。
            if (!DownstreamReady.load(std::memory_order_acquire) && CanvasInitialized &&
                gst_app_src_get_current_level_buffers(Source.get()) >= 1)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                continue;
            }

            // 取帧后再丢弃会吞掉最后一次变化，也会让后续增量更新缺少前驱。
            // 先等待再取帧，期间不持有复制资源或设备锁；当收到新鼠标/点击输入时缩短前睡窗口抢抓 DWM 响应帧。
            std::chrono::nanoseconds GatePeriod;
            {
                std::unique_lock Guard(Mutex);
                GatePeriod = detail::CapturePeriod(Config.Fps, ThrottleFps.load());
                const bool InputWake = InputWakePending.exchange(false, std::memory_order_acq_rel);
                const auto Due = detail::CaptureDue(Next, GatePeriod);
                const auto NowGate = Clock::now();
                // 仅在 <=90Hz 桌面场景且已过半周期时允许输入提前唤醒；
                // 禁止 1000Hz 电竞鼠标在 120~165Hz 连续运动时绕过节拍触发 200+ FPS 乱序突发与丢帧卡顿。
                const bool AllowEarlyInputWake = InputWake &&
                    GatePeriod >= std::chrono::milliseconds(11) &&
                    (Next == Clock::time_point{} || NowGate >= Next - GatePeriod / 2);
                if (CanvasInitialized && !ReplayRequested && !AllowEarlyInputWake && NowGate < Due)
                {
                    PacerWake.wait_until(Guard, Stop, Due, [this, Due]
                        {
                            const auto Period = detail::CapturePeriod(Config.Fps, ThrottleFps.load());
                            const bool EarlyEligible = InputWakePending.load(std::memory_order_acquire) &&
                                Period >= std::chrono::milliseconds(11) &&
                                (Next == Clock::time_point{} || Clock::now() >= Next - Period / 2);
                            return Stopped || ReplayRequested || PendingMonitor.load() ||
                                EarlyEligible || detail::CaptureDue(Next, Period) != Due;
                        });
                    continue;
                }
            }
            DXGI_OUTDUPL_FRAME_INFO FrameInfo{};
            ComPtr<IDXGIResource> Resource;
            const bool ConstantActive = ConstantFps.load(std::memory_order_relaxed) && !DynamicSaver.load();
            const UINT WaitMs = CanvasInitialized ? (ConstantActive ? 1u : 2u) : 20u;
            const HRESULT AcquireHr = DxgiDupl->AcquireNextFrame(WaitMs, &FrameInfo,
                Resource.GetAddressOf());
            if (AcquireHr == DXGI_ERROR_WAIT_TIMEOUT)
            {
                if (!CanvasInitialized && !SeededStaticFrame &&
                    Clock::now() - FirstFrameWaitSince >= std::chrono::milliseconds(40))
                {
                    GstBuffer* Seed = nullptr;
                    {
                        std::scoped_lock Guard(Mutex);
                        if (!CanvasInitialized && !SeededStaticFrame)
                        {
                            Seed = SeedStaticFrameLocked();
                            SeededStaticFrame = true;
                        }
                    }
                    if (Seed)
                    {
                        PushBufferSerialized(Seed);
                    }
                    continue;
                }
                const bool NeedForcePush = ReplayRequested.exchange(false, std::memory_order_acq_rel);
                const bool ShowCursor = CursorVisible.load(std::memory_order_acquire);
                const auto NowPush = Clock::now();
                const bool HasCleanDesktop = CanvasInitialized || (SeededStaticFrame && SharedDstRing[LastSubmittedSlot]);
                // 无线副屏/锁鼠模式下即便是完全静止的桌面（含刚建好的空壁纸扩展屏），也要以 GDI 回退检查是否移动了鼠标指针，
                // 解决部分虚拟显卡驱动在指针移入扩展屏时不触发 AcquireNextFrame 的问题。
                bool CursorMovedStatic = false;
                if (HasCleanDesktop && (ShowCursor || DxgiCursor.LastRenderedVisible))
                {
                    std::scoped_lock Guard(Mutex);
                    CursorMovedStatic = UpdateDxgiCursorLocked(nullptr, ShowCursor);
                    if (CursorMovedStatic || NeedForcePush)
                    {
                        GstBuffer* CursorFrame = SubmitCleanSlotWithCursorLocked(
                            LastSubmittedSlot, 0, NowPush, GatePeriod, CursorMovedStatic);
                        if (CursorFrame)
                        {
                            NextReplay = NowPush + GatePeriod;
                            PushBufferSerialized(CursorFrame);
                            continue;
                        }
                    }
                }
                // 独立维护 NextReplay 节拍，绝不改写实帧限频 Next，彻底杜绝静态复推帧误杀随后到达的真实鼠标/拖拽帧！
                const bool ConstantDue = CanvasInitialized && ConstantActive &&
                    (NextReplay == Clock::time_point{} || NowPush >= NextReplay);
                if (NeedForcePush || ConstantDue)
                {
                    GstBuffer* Replay = nullptr;
                    {
                        std::scoped_lock Guard(Mutex);
                        Replay = TakeReplayFrameLocked();
                    }
                    if (Replay)
                    {
                        if (ConstantDue)
                        {
                            NextReplay = NextReplay == Clock::time_point{}
                                ? (NowPush + GatePeriod)
                                : std::max(NextReplay + GatePeriod, NowPush);
                        }
                        PushBufferSerialized(Replay);
                    }
                }
                continue;
            }
            if (FAILED(AcquireHr))
            {
                detail::AttachCurrentThreadToInputDesktop();
                {
                    std::scoped_lock Guard(Mutex);
                    DxgiDupl.Reset();
                    CanvasInitialized = false;
                    SeededStaticFrame = false;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(8));
                continue;
            }

            struct FrameGuard
            {
                ComPtr<IDXGIOutputDuplication> Dupl;

                auto ReleaseNow() noexcept -> void
                {
                    if (Dupl)
                    {
                        Dupl->ReleaseFrame();
                        Dupl.Reset();
                    }
                }

                ~FrameGuard()
                {
                    ReleaseNow();
                }
            } ReleaseGuard{DxgiDupl};

            const bool ShowCursorNow = CursorVisible.load(std::memory_order_acquire);
            bool CursorChanged = false;
            if (FrameInfo.LastMouseUpdateTime.QuadPart != 0 || FrameInfo.PointerShapeBufferSize != 0 ||
                ShowCursorNow || DxgiCursor.LastRenderedVisible)
            {
                std::scoped_lock Guard(Mutex);
                CursorChanged = UpdateDxgiCursorLocked(&FrameInfo, ShowCursorNow);
            }

            // LastPresentTime == 0 表示无桌面像素变化（仅硬件指针移动/变形）；
            // 普通桌面模式（CursorVisible=false）直接跳过，无线副屏/锁鼠模式（CursorVisible=true）基于干净纹理槽即时合成光标！
            if (FrameInfo.LastPresentTime.QuadPart == 0)
            {
                ReleaseGuard.ReleaseNow();
                const bool HasCleanDesktop =
                    CanvasInitialized || (SeededStaticFrame && SharedDstRing[LastSubmittedSlot]);
                if (HasCleanDesktop)
                {
                    const bool ForcePush = ReplayRequested.exchange(false, std::memory_order_acq_rel);
                    if (CursorChanged || (ForcePush && (ShowCursorNow || DxgiCursor.LastRenderedVisible)))
                    {
                        GstBuffer* CursorFrame = nullptr;
                        const auto NowCursor = Clock::now();
                        {
                            std::scoped_lock Guard(Mutex);
                            CursorFrame = SubmitCleanSlotWithCursorLocked(
                                LastSubmittedSlot, 0, NowCursor, GatePeriod, true);
                        }
                        if (CursorFrame)
                        {
                            NextReplay = NowCursor + GatePeriod;
                            PushBufferSerialized(CursorFrame);
                        }
                    }
                    else if (ForcePush)
                    {
                        GstBuffer* Replay = nullptr;
                        {
                            std::scoped_lock Guard(Mutex);
                            Replay = TakeReplayFrameLocked();
                        }
                        if (Replay)
                        {
                            PushBufferSerialized(Replay);
                        }
                    }
                }
                continue;
            }

            const bool Continuous = std::exchange(PreviousSubmitted, false) && CanvasInitialized &&
                DxgiSameAdapter && DxgiUnrotated && !DxgiUseStagingBridge &&
                FrameInfo.AccumulatedFrames == 1 && !FrameInfo.ProtectedContentMaskedOut;
            ComPtr<ID3D11Texture2D> AcquiredTex;
            if (FAILED(Resource.As(&AcquiredTex)))
            {
                continue;
            }

            D3D11_TEXTURE2D_DESC TexDesc{};
            AcquiredTex->GetDesc(&TexDesc);
            if (static_cast<int>(TexDesc.Width) != Dimensions.Width ||
                static_cast<int>(TexDesc.Height) != Dimensions.Height)
            {
                AcquiredTex.Reset();
                Resource.Reset();
                ReleaseGuard.ReleaseNow();
                std::scoped_lock Guard(Mutex);
                DxgiDupl.Reset();
                CanvasInitialized = false;
                continue;
            }

            const auto GateNow = Clock::now();
            ReplayRequested.exchange(false, std::memory_order_acq_rel);

            UINT MoveCount = 0;
            UINT DirtyCount = 0;
            const DXGI_OUTDUPL_MOVE_RECT* Moves = nullptr;
            const RECT* Dirties = nullptr;
            detail::ScreenBox Dirty;
            std::uint64_t DirtyArea = 0;
            const std::uint64_t FrameArea = std::uint64_t{static_cast<unsigned>(Dimensions.Width)} *
                static_cast<unsigned>(Dimensions.Height);
            if ((!DxgiSameAdapter || DynamicSaver.load()) && CanvasInitialized && FrameInfo.TotalMetadataBufferSize > 0)
            {
                if (MetaBuf.size() < FrameInfo.TotalMetadataBufferSize)
                {
                    MetaBuf.resize(FrameInfo.TotalMetadataBufferSize);
                }
                UINT MoveBytes = 0;
                const bool HaveMoves = SUCCEEDED(DxgiDupl->GetFrameMoveRects(static_cast<UINT>(MetaBuf.size()),
                    reinterpret_cast<DXGI_OUTDUPL_MOVE_RECT*>(MetaBuf.data()), &MoveBytes));
                if (HaveMoves)
                {
                    MoveCount = MoveBytes / sizeof(DXGI_OUTDUPL_MOVE_RECT);
                    Moves = reinterpret_cast<const DXGI_OUTDUPL_MOVE_RECT*>(MetaBuf.data());
                }
                UINT DirtyBytes = 0;
                const UINT Offset = MoveBytes;
                if (Offset < MetaBuf.size() &&
                    SUCCEEDED(DxgiDupl->GetFrameDirtyRects(static_cast<UINT>(MetaBuf.size() - Offset),
                        reinterpret_cast<RECT*>(MetaBuf.data() + Offset), &DirtyBytes)))
                {
                    DirtyCount = DirtyBytes / sizeof(RECT);
                    Dirties = reinterpret_cast<const RECT*>(MetaBuf.data() + Offset);
                }
                const bool TrustBounds = Continuous && HaveMoves && !MoveBytes && DirtyCount &&
                    DirtyBytes == FrameInfo.TotalMetadataBufferSize && DirtyBytes % sizeof(RECT) == 0;
                RECT Bounds{Dimensions.Width, Dimensions.Height, 0, 0};
                bool ValidRects = TrustBounds;
                for (UINT I = 0; I < DirtyCount; ++I)
                {
                    const int L = std::clamp<int>(Dirties[I].left, 0, Dimensions.Width);
                    const int T = std::clamp<int>(Dirties[I].top, 0, Dimensions.Height);
                    const int R = std::clamp<int>(Dirties[I].right, L, Dimensions.Width);
                    const int B = std::clamp<int>(Dirties[I].bottom, T, Dimensions.Height);
                    DirtyArea += static_cast<std::uint64_t>(R - L) * static_cast<std::uint64_t>(B - T);
                    if (ValidRects)
                    {
                        const auto& Input = Dirties[I];
                        ValidRects = L == Input.left && T == Input.top && R == Input.right &&
                            B == Input.bottom && R > L && B > T;
                        Bounds.left = std::min(Bounds.left, Input.left);
                        Bounds.top = std::min(Bounds.top, Input.top);
                        Bounds.right = std::max(Bounds.right, Input.right);
                        Bounds.bottom = std::max(Bounds.bottom, Input.bottom);
                    }
                }
                if (ValidRects)
                {
                    Dirty = {static_cast<unsigned>(Bounds.left), static_cast<unsigned>(Bounds.top),
                        static_cast<unsigned>(Bounds.right - Bounds.left),
                        static_cast<unsigned>(Bounds.bottom - Bounds.top)};
                }
            }

            GstBuffer* ToPush = nullptr;
            {
                std::scoped_lock Guard(Mutex);
                if (Stopped)
                {
                    break;
                }
                const auto Now = Clock::now();
                const bool FullCopy = DxgiSameAdapter || !CanvasInitialized ||
                    (MoveCount == 0 && DirtyCount == 0) || DirtyArea * 100ull >= FrameArea * 65ull;

                const std::size_t Slot =
                    DxgiUseStagingBridge ? 0u : (SharedRingIndex++ % SharedSrcRing.size());
                std::uint64_t WaitFenceVal = 0;
                auto* CapCtx = DxgiCapCtx.Get();
                if (DxgiSameAdapter && !DxgiUseStagingBridge)
                {
                    // 同显卡独立采集设备：写入双缓冲共享纹理槽 + GPU 异步围栏 Signal + 立刻释放 DWM 帧锁。
                    CapCtx->CopyResource(SharedSrcRing[Slot].Get(), AcquiredTex.Get());
                    if (CapCtx4 && CapFence)
                    {
                        WaitFenceVal = ++SharedFenceValue;
                        CapCtx4->Signal(CapFence.Get(), WaitFenceVal);
                    }
                    CapCtx->Flush();
                    AcquiredTex.Reset();
                    Resource.Reset();
                    ReleaseGuard.ReleaseNow();
                    CanvasInitialized = true;
                }
                else
                {
                    ApplyDxgiDirtyAndMoveRectsLocked(
                        AcquiredTex.Get(), FullCopy, Moves, MoveCount, Dirties, DirtyCount);
                    // 脏区已拷贝到 CanvasTex，立刻释放 DWM 桌面帧锁再做共享/暂存传输
                    AcquiredTex.Reset();
                    Resource.Reset();
                    ReleaseGuard.ReleaseNow();
                    if (!DxgiUseStagingBridge)
                    {
                        CapCtx->CopyResource(SharedSrcRing[Slot].Get(), CanvasTex.Get());
                        if (CapCtx4 && CapFence)
                        {
                            WaitFenceVal = ++SharedFenceValue;
                            CapCtx4->Signal(CapFence.Get(), WaitFenceVal);
                        }
                        CapCtx->Flush();
                    }
                    else
                    {
                        TransferDxgiStagingBridgeLocked(FullCopy, Moves, MoveCount, Dirties, DirtyCount);
                    }
                }

                LastSubmittedSlot = Slot;
                const bool DrawCursor = ShowCursorNow && DxgiCursor.Visible && DxgiCursor.Width > 0 &&
                    DxgiCursor.Height > 0;
                auto Output = AcquireBuffer();
                GstMemory* OutMem = Output ? gst_buffer_peek_memory(Output.get(), 0) : nullptr;
                if (!Output || !detail::WriteTexture(OutMem,
                    [&](ID3D11Texture2D* Target, UINT Index) noexcept
                    {
                        if (WaitFenceVal != 0 && NvencCtx4 && NvencFence)
                            NvencCtx4->Wait(NvencFence.Get(), WaitFenceVal);
                        // 复制和后续 d3d11convert 共用同一上下文，无需单独 Flush。
                        Context->CopySubresourceRegion(Target, Index, 0, 0, 0, SharedDstRing[Slot].Get(), 0, nullptr);
                        if (DrawCursor && SharedDstSrv[Slot])
                        {
                            if (auto* TargetRtv =
                                    gst_d3d11_memory_get_render_target_view(GST_D3D11_MEMORY_CAST(OutMem), 0))
                            {
                                DrawDxgiCursorLocked(TargetRtv, SharedDstSrv[Slot].Get());
                            }
                        }
                    }))
                    continue;
                DxgiCursor.LastRenderedVisible = DrawCursor;
                if (DrawCursor)
                {
                    DxgiCursor.LastRenderedPos = DxgiCursor.Pos;
                    DxgiCursor.LastRenderedRevision = DxgiCursor.ShapeRevision;
                }
                GatePeriod = detail::CapturePeriod(Config.Fps, ThrottleFps.load());
                Next = detail::AfterCapture(Next, GateNow, GatePeriod);
                ToPush = FinishCapture(std::move(Output), Now);
                if (ToPush && LatencyLab().Enabled())
                {
                    LatencyLab().Record(LatencyStage::T3CaptureFrame,
                        static_cast<std::uint64_t>(GST_BUFFER_OFFSET(ToPush)));
                }
                PreviousSubmitted = ToPush && !FrameInfo.ProtectedContentMaskedOut;
                if ((MoveCount || Dirty.W) && DynamicSaver.load())
                {
                    // 只建议复用最大的一块。其余移动和新露出的像素也必须通过完整纹理比较。
                    detail::ScreenMove Best;
                    for (UINT I = 0; I < MoveCount; ++I)
                    {
                        const auto& M = Moves[I];
                        const auto& R = M.DestinationRect;
                        if (R.left < 0 || R.top < 0 || R.right <= R.left || R.bottom <= R.top ||
                            M.SourcePoint.x < 0 || M.SourcePoint.y < 0) continue;
                        const detail::ScreenMove Candidate{{static_cast<unsigned>(M.SourcePoint.x),
                            static_cast<unsigned>(M.SourcePoint.y), static_cast<unsigned>(R.right - R.left),
                            static_cast<unsigned>(R.bottom - R.top)}, static_cast<unsigned>(R.left),
                            static_cast<unsigned>(R.top)};
                        if (Candidate.Fits(Dimensions.Width, Dimensions.Height) &&
                            Candidate.From.W * Candidate.From.H > Best.From.W * Best.From.H)
                        {
                            Best = Candidate;
                        }
                    }
                    std::scoped_lock DamageGuard(DamageMutex);
                    LastDamage = {Best, Dirty};
                    DamageSequence = CaptureSequence;
                }
            }
            if (ToPush)
            {
                NextReplay = Clock::now() + GatePeriod;
                PushBufferSerialized(ToPush);
            }
        }
    }
} // namespace lr::media
#endif
