#include "PreviewSnapshot.hpp"

#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wtsapi32.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>

namespace lr::windows
{
    namespace
    {
        using Microsoft::WRL::ComPtr;

        auto EpochNowMs() -> std::uint64_t
        {
            const auto Now = std::chrono::system_clock::now();
            return static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(Now.time_since_epoch()).count());
        }

        /** @brief 在调用线程配对 COM 初始化和释放，已有不同公寓时沿用调用方的公寓。 */
        struct ComScope
        {
            const HRESULT Status = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

            ~ComScope()
            {
                if (SUCCEEDED(Status))
                {
                    CoUninitialize();
                }
            }
        };

        /** @brief 桌面和壁纸共用 WIC 编码配置，写入回调在当前线程同步执行一次。 */
        template<class Writer>
        auto EncodeJpeg(IWICImagingFactory* Factory, UINT Width, UINT Height, float Quality, Writer Write,
            bool Png = false)
            -> Bytes
        {
            ComPtr<IStream> Stream;
            if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &Stream)))
                return {};
            ComPtr<IWICBitmapEncoder> Encoder;
            if (FAILED(Factory->CreateEncoder(Png ? GUID_ContainerFormatPng : GUID_ContainerFormatJpeg, nullptr, &Encoder)))
                return {};
            if (FAILED(Encoder->Initialize(Stream.Get(), WICBitmapEncoderNoCache)))
                return {};
            ComPtr<IWICBitmapFrameEncode> Frame;
            ComPtr<IPropertyBag2> Options;
            if (FAILED(Encoder->CreateNewFrame(&Frame, &Options)))
                return {};

            PROPBAG2 Prop{};
            Prop.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
            VARIANT Value;
            VariantInit(&Value);
            Value.vt = VT_R4;
            Value.fltVal = Quality;
            if (!Png) Options->Write(1, &Prop, &Value);

            if (FAILED(Frame->Initialize(Options.Get())))
                return {};
            if (FAILED(Frame->SetSize(Width, Height)))
                return {};
            WICPixelFormatGUID PixelFormat = GUID_WICPixelFormat24bppBGR;
            if (FAILED(Frame->SetPixelFormat(&PixelFormat)))
                return {};
            if (FAILED(Write(Frame.Get())))
            {
                return {};
            }
            if (FAILED(Frame->Commit()) || FAILED(Encoder->Commit()))
                return {};

            STATSTG Stat{};
            if (FAILED(Stream->Stat(&Stat, STATFLAG_NONAME)) || Stat.cbSize.QuadPart == 0 ||
                Stat.cbSize.QuadPart > PreviewSampler::NativeBytes)
                return {};
            const auto Size = static_cast<std::size_t>(Stat.cbSize.QuadPart);
            Bytes Out(Size);
            LARGE_INTEGER Zero{};
            Stream->Seek(Zero, STREAM_SEEK_SET, nullptr);
            ULONG Read = 0;
            if (FAILED(Stream->Read(Out.data(), static_cast<ULONG>(Size), &Read)))
                return {};
            Out.resize(Read);
            return Out;
        }

        auto EncodeBgraToJpeg(std::span<const std::uint8_t> Bgra, UINT Width, UINT Height, float Quality) -> Bytes
        {
            const ComScope Apartment;
            ComPtr<IWICImagingFactory> Factory;
            if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                    IID_PPV_ARGS(&Factory))))
            {
                return {};
            }
            const std::size_t PixelCount = static_cast<std::size_t>(Width) * Height;
            if (Bgra.size() < PixelCount * 4)
                return {};
            std::vector<std::uint8_t> Bgr(PixelCount * 3);
            for (std::size_t I = 0; I < PixelCount; ++I)
            {
                Bgr[I * 3 + 0] = Bgra[I * 4 + 0];
                Bgr[I * 3 + 1] = Bgra[I * 4 + 1];
                Bgr[I * 3 + 2] = Bgra[I * 4 + 2];
            }
            const UINT Stride = Width * 3;
            return EncodeJpeg(Factory.Get(), Width, Height, Quality,
                [&](IWICBitmapFrameEncode* Frame)
                {
                    return Frame->WritePixels(Height, Stride, static_cast<UINT>(Bgr.size()), Bgr.data());
                });
        }

        using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
        using ShellString = std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)>;

        // 仅在普通用户身份下调用。多屏和幻灯片下 GetWallpaper(nullptr) 可返回 S_FALSE。
        auto CurrentWallpaper(PreviewSampler& Sampler) -> std::optional<PreviewFrame>
        {
            ComPtr<IDesktopWallpaper> Desktop;
            if (SUCCEEDED(CoCreateInstance(CLSID_DesktopWallpaper, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&Desktop))))
            {
                UINT Count = 0;
                Desktop->GetMonitorDevicePathCount(&Count);
                for (UINT Index = 0; Index < Count; ++Index)
                {
                    PWSTR RawId = nullptr;
                    const auto Status = Desktop->GetMonitorDevicePathAt(Index, &RawId);
                    const ShellString Id(RawId, CoTaskMemFree);
                    RECT Bounds{};
                    if (Status != S_OK || !Id || Desktop->GetMonitorRECT(Id.get(), &Bounds) != S_OK ||
                        Bounds.left != 0 || Bounds.top != 0 || IsRectEmpty(&Bounds))
                        continue;
                    PWSTR RawPath = nullptr;
                    const auto Read = Desktop->GetWallpaper(Id.get(), &RawPath);
                    const ShellString Path(RawPath, CoTaskMemFree);
                    if (Read != S_OK || !Path) break;
                    if (!*Path)
                    {
                        COLORREF Color{};
                        if (SUCCEEDED(Desktop->GetBackgroundColor(&Color)))
                            return PreviewSampler::SolidWallpaper(Color);
                        return std::nullopt;
                    }
                    if (auto Frame = Sampler.LoadWallpaper(Path.get())) return Frame;
                    break;
                }
            }
            wchar_t Buffer[MAX_PATH * 2]{};
            if (!SystemParametersInfoW(SPI_GETDESKWALLPAPER, static_cast<UINT>(std::size(Buffer)), Buffer, 0))
                return std::nullopt;
            if (!Buffer[0]) return PreviewSampler::SolidWallpaper(GetSysColor(COLOR_DESKTOP));
            return Sampler.LoadWallpaper(Buffer);
        }

        // 受管代理的 APPDATA 指向独立服务目录。文件打开和解码全程使用活动控制台用户的权限。
        auto ConsoleWallpaper(PreviewSampler& Sampler, bool Native) -> std::optional<PreviewFrame>
        {
            DWORD Session = 0;
            HANDLE RawUser = nullptr;
            if (!ProcessIdToSessionId(GetCurrentProcessId(), &Session) || !Session ||
                Session != WTSGetActiveConsoleSessionId() || !WTSQueryUserToken(Session, &RawUser))
                return std::nullopt;
            const Handle User(RawUser, CloseHandle);
            if (!ImpersonateLoggedOnUser(User.get())) return std::nullopt;
            struct Revert
            {
                ~Revert() { if (!RevertToSelf()) std::terminate(); }
            } RestoreUser;

            // 注册表的空壁纸表示纯色。此时不能复用已过期的 TranscodedWallpaper。
            HKEY RawKey = nullptr;
            if (RegOpenCurrentUser(KEY_READ, &RawKey) != ERROR_SUCCESS) return std::nullopt;
            const std::unique_ptr<std::remove_pointer_t<HKEY>, decltype(&RegCloseKey)> Key(RawKey, RegCloseKey);
            wchar_t Configured[32768]{};
            DWORD Size = sizeof(Configured);
            const bool Known = RegGetValueW(Key.get(), L"Control Panel\\Desktop", L"WallPaper",
                RRF_RT_REG_SZ, nullptr, Configured, &Size) == ERROR_SUCCESS;
            if (Known && !Configured[0])
            {
                wchar_t Background[48]{};
                unsigned R = 0, G = 0, B = 0;
                Size = sizeof(Background);
                if (RegGetValueW(Key.get(), L"Control Panel\\Colors", L"Background", RRF_RT_REG_SZ,
                        nullptr, Background, &Size) == ERROR_SUCCESS &&
                    swscanf_s(Background, L"%u %u %u", &R, &G, &B) == 3 && R <= 255 && G <= 255 && B <= 255)
                {
                    return PreviewSampler::SolidWallpaper(RGB(R, G, B));
                }
                return std::nullopt;
            }
            PWSTR Raw = nullptr;
            const auto Status = SHGetKnownFolderPath(FOLDERID_RoamingAppData, KF_FLAG_DONT_VERIFY, User.get(), &Raw);
            const ShellString Roaming(Raw, CoTaskMemFree);
            std::optional<PreviewFrame> Frame;
            // 受管端优先读取当前控制台用户配置的原图。旧档仍沿用系统转码缓存。
            if (Native && Known) Frame = Sampler.LoadWallpaper(Configured);
            if (!Frame && SUCCEEDED(Status) && Roaming)
            {
                const auto Path = std::filesystem::path(Roaming.get()) / L"Microsoft\\Windows\\Themes\\TranscodedWallpaper";
                Frame = Sampler.LoadWallpaper(Path.native());
            }
            if (!Frame && !Native && Known) Frame = Sampler.LoadWallpaper(Configured);
            return Session == WTSGetActiveConsoleSessionId() ? Frame : std::nullopt;
        }

        // 对普通单次扫描 JPEG 仅复制图像段。APPn、注释、缩略图和 EOI 之后的字节均不发送。
        auto CleanJpeg(std::span<const std::uint8_t> Input) -> Bytes
        {
            if (Input.size() > PreviewSampler::NativeBytes || Input.size() < 4 ||
                Input[0] != 0xff || Input[1] != 0xd8) return {};
            Bytes Result{0xff, 0xd8};
            bool Baseline = false;
            for (std::size_t I = 2; I + 4 <= Input.size();)
            {
                if (Input[I] != 0xff) return {};
                const auto Type = Input[I + 1];
                const auto Size = std::size_t{Input[I + 2]} * 256 + Input[I + 3];
                if (Size < 2 || Size > Input.size() - I - 2) return {};
                const auto After = I + Size + 2;
                if (Type == 0xc0)
                {
                    if (Baseline || Size < 8 || (Input[I + 9] != 3 && Input[I + 9] != 1) ||
                        Size != 8u + 3u * Input[I + 9]) return {};
                    Baseline = true;
                }
                if (Type == 0xda)
                {
                    if (!Baseline || Size < 6 || Size != 6u + 2u * Input[I + 4]) return {};
                    for (auto End = After; End + 1 < Input.size(); ++End)
                    {
                        if (Input[End] != 0xff) continue;
                        const auto Marker = Input[End + 1];
                        if (Marker == 0xff) continue;
                        if (!Marker || (Marker >= 0xd0 && Marker <= 0xd7)) { ++End; continue; }
                        if (Marker != 0xd9) return {};
                        Result.insert(Result.end(), Input.begin() + I, Input.begin() + End + 2);
                        return Result;
                    }
                    return {};
                }
                if (Type == 0xdb || Type == 0xc4 || Type == 0xc0 || (Type == 0xdd && Size == 4))
                    Result.insert(Result.end(), Input.begin() + I, Input.begin() + After);
                else if (Type != 0xfe && (Type < 0xe0 || Type > 0xef)) return {};
                I = After;
            }
            return {};
        }

        auto LoadScaledWallpaperJpeg(Bytes& Data, WallpaperSize Size,
            std::uint16_t& OutW, std::uint16_t& OutH) -> Bytes
        {
            const ComScope Apartment;
            ComPtr<IWICImagingFactory> Factory;
            if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                    IID_PPV_ARGS(&Factory))))
            {
                return {};
            }
            ComPtr<IWICStream> Stream;
            ComPtr<IWICBitmapDecoder> Decoder;
            if (FAILED(Factory->CreateStream(&Stream)) ||
                FAILED(Stream->InitializeFromMemory(Data.data(), static_cast<DWORD>(Data.size()))) ||
                FAILED(Factory->CreateDecoderFromStream(Stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &Decoder)))
            {
                return {};
            }
            ComPtr<IWICBitmapFrameDecode> SourceFrame;
            if (FAILED(Decoder->GetFrame(0, &SourceFrame)))
                return {};
            UINT SrcW = 0;
            UINT SrcH = 0;
            if (FAILED(SourceFrame->GetSize(&SrcW, &SrcH)) || !SrcW || !SrcH ||
                SrcW > 16384 || SrcH > 16384 || std::uint64_t{SrcW} * SrcH > 64 * 1024 * 1024)
                return {};

            const bool Native = Size == WallpaperSize::Native;
            const bool Detail = Size == WallpaperSize::Detail;
            const auto Budget = Detail ? PreviewSampler::DetailBytes : PreviewSampler::MaxPayloadBytes;
            // 先取封面实际显示的区域再缩小，避免竖屏按高度缩小后再横向放大。
            ComPtr<IWICBitmapClipper> Clipper;
            IWICBitmapSource* Source = SourceFrame.Get();
            if (Native)
            {
                GUID Format{};
                if (FAILED(Decoder->GetContainerFormat(&Format))) return {};
                const auto MaxPixels = PreviewSampler::NativePixels;
                const auto Pixels = std::uint64_t{SrcW} * SrcH;
                const auto Scale = std::min({1.0, double(PreviewSampler::NativeWidth) / SrcW,
                    double(PreviewSampler::NativeHeight) / SrcH, std::sqrt(double(MaxPixels) / Pixels)});
                if (Scale == 1.0 && Format == GUID_ContainerFormatJpeg)
                {
                    auto Clean = CleanJpeg(Data);
                    if (!Clean.empty())
                    {
                        OutW = static_cast<std::uint16_t>(SrcW);
                        OutH = static_cast<std::uint16_t>(SrcH);
                        return Clean;
                    }
                }
                for (const auto Ratio : {1.0, 0.75, 0.5, 0.25})
                {
                    OutW = static_cast<std::uint16_t>(std::max(1.0, SrcW * Scale * Ratio));
                    OutH = static_cast<std::uint16_t>(std::max(1.0, SrcH * Scale * Ratio));
                    ComPtr<IWICBitmapScaler> Scaled;
                    if (SrcW != OutW || SrcH != OutH)
                    {
                        if (FAILED(Factory->CreateBitmapScaler(&Scaled)) ||
                            FAILED(Scaled->Initialize(SourceFrame.Get(), OutW, OutH, WICBitmapInterpolationModeFant)))
                            return {};
                        Source = Scaled.Get();
                    }
                    ComPtr<IWICFormatConverter> Color;
                    if (FAILED(Factory->CreateFormatConverter(&Color)) ||
                        FAILED(Color->Initialize(Source, GUID_WICPixelFormat24bppBGR,
                            WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeMedianCut))) return {};
                    // 从显式解码的像素重建，绝不复制 PNG 注释、源路径或色彩配置等私有块。
                    const auto Write = [&](IWICBitmapFrameEncode* Frame) { return Frame->WriteSource(Color.Get(), nullptr); };
                    if (Format == GUID_ContainerFormatPng && Scale == 1.0 && Ratio == 1.0 &&
                        Data.size() <= PreviewSampler::NativeBytes)
                    {
                        auto Png = EncodeJpeg(Factory.Get(), OutW, OutH, 1.0f, Write, true);
                        if (!Png.empty()) return Png;
                    }
                    for (const auto Quality : {0.97f, 0.92f, 0.85f})
                    {
                        auto Encoded = EncodeJpeg(Factory.Get(), OutW, OutH, Quality, Write);
                        if (!Encoded.empty()) return Encoded;
                    }
                }
                return {};
            }
            if (Detail && (SrcW > PreviewSampler::DetailWidth || SrcH > PreviewSampler::DetailHeight))
            {
                const UINT W = std::min(SrcW, std::max(1u, SrcH * 16 / 9));
                const UINT H = std::min(SrcH, std::max(1u, SrcW * 9 / 16));
                const WICRect Crop{static_cast<INT>((SrcW - W) / 2), static_cast<INT>((SrcH - H) / 2),
                    static_cast<INT>(W), static_cast<INT>(H)};
                if (FAILED(Factory->CreateBitmapClipper(&Clipper)) || FAILED(Clipper->Initialize(Source, &Crop)))
                    return {};
                Source = Clipper.Get();
                SrcW = W;
                SrcH = H;
            }
            constexpr std::array<float, 4> CompactQuality{0.86f, 0.70f, 0.50f, 0.32f};
            constexpr std::array<float, 4> DetailQuality{0.94f, 0.89f, 0.83f, 0.76f};
            for (unsigned Step = 0; Step < (Detail ? 3u : 2u); ++Step)
            {
                constexpr std::array<unsigned, 3> Widths{PreviewSampler::DetailWidth, 1280, 960};
                constexpr std::array<unsigned, 3> Heights{PreviewSampler::DetailHeight, 720, 540};
                const unsigned MaxW = Detail ? Widths[Step]
                    : (Step ? PreviewSampler::MaxWidth : PreviewSampler::WallpaperWidth);
                const unsigned MaxH = Detail ? Heights[Step]
                    : (Step ? PreviewSampler::MaxHeight : PreviewSampler::WallpaperHeight);
                if (Step && OutW <= MaxW && OutH <= MaxH) break;
                const double Scale = std::min({1.0, double(MaxW) / SrcW, double(MaxH) / SrcH});
                OutW = static_cast<std::uint16_t>(std::max(1.0, SrcW * Scale));
                OutH = static_cast<std::uint16_t>(std::max(1.0, SrcH * Scale));
                ComPtr<IWICBitmapScaler> Scaler;
                if (FAILED(Factory->CreateBitmapScaler(&Scaler)) ||
                    FAILED(Scaler->Initialize(Source, OutW, OutH, WICBitmapInterpolationModeFant)))
                    return {};
                ComPtr<IWICFormatConverter> Bgr;
                if (FAILED(Factory->CreateFormatConverter(&Bgr)) ||
                    FAILED(Bgr->Initialize(Scaler.Get(), GUID_WICPixelFormat24bppBGR,
                        WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeMedianCut)))
                    return {};
                // 重试 JPEG 品质时复用本档像素，最多暂存约 6 MiB。
                const UINT Stride = OutW * 3u;
                const UINT Count = Stride * OutH;
                Bytes Pixels(Count);
                if (FAILED(Bgr->CopyPixels(nullptr, Stride, Count, Pixels.data()))) return {};
                for (const auto Quality : Detail ? DetailQuality : CompactQuality)
                {
                    auto Jpeg = EncodeJpeg(Factory.Get(), OutW, OutH, Quality,
                        [&](IWICBitmapFrameEncode* Frame)
                        {
                            return Frame->WritePixels(OutH, Stride, Count, Pixels.data());
                        });
                    if (!Jpeg.empty() && Jpeg.size() <= Budget) return Jpeg;
                }
            }
            return {};
        }

        auto CaptureScaledBgra(std::uint16_t MaxW, std::uint16_t MaxH, std::uint16_t& OutW, std::uint16_t& OutH)
            -> std::vector<std::uint8_t>
        {
            const int SrcX = 0;
            const int SrcY = 0;
            const int SrcW = GetSystemMetrics(SM_CXSCREEN);
            const int SrcH = GetSystemMetrics(SM_CYSCREEN);
            if (SrcW <= 0 || SrcH <= 0)
                return {};

            const double ScaleW = static_cast<double>(MaxW) / static_cast<double>(SrcW);
            const double ScaleH = static_cast<double>(MaxH) / static_cast<double>(SrcH);
            const double Scale = std::min({1.0, ScaleW, ScaleH});
            OutW = static_cast<std::uint16_t>(std::max(16, static_cast<int>(SrcW * Scale)));
            OutH = static_cast<std::uint16_t>(std::max(16, static_cast<int>(SrcH * Scale)));

            HDC ScreenDc = GetDC(nullptr);
            if (!ScreenDc)
                return {};
            HDC MemDc = CreateCompatibleDC(ScreenDc);
            BITMAPINFO Info{};
            Info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            Info.bmiHeader.biWidth = OutW;
            Info.bmiHeader.biHeight = -static_cast<LONG>(OutH);
            Info.bmiHeader.biPlanes = 1;
            Info.bmiHeader.biBitCount = 32;
            Info.bmiHeader.biCompression = BI_RGB;

            void* Bits = nullptr;
            HBITMAP Dib = CreateDIBSection(ScreenDc, &Info, DIB_RGB_COLORS, &Bits, nullptr, 0);
            std::vector<std::uint8_t> Pixels;
            if (MemDc && Dib && Bits)
            {
                const HGDIOBJ Old = SelectObject(MemDc, Dib);
                SetStretchBltMode(MemDc, HALFTONE);
                SetBrushOrgEx(MemDc, 0, 0, nullptr);
                if (StretchBlt(MemDc, 0, 0, OutW, OutH, ScreenDc, SrcX, SrcY, SrcW, SrcH, SRCCOPY))
                {
                    const std::size_t Total = static_cast<std::size_t>(OutW) * OutH * 4;
                    Pixels.resize(Total);
                    std::memcpy(Pixels.data(), Bits, Total);
                }
                SelectObject(MemDc, Old);
            }
            if (Dib)
                DeleteObject(Dib);
            if (MemDc)
                DeleteDC(MemDc);
            ReleaseDC(nullptr, ScreenDc);
            return Pixels;
        }
    }

    auto PreviewSampler::Capture(bool PrivacyActive, bool DesktopReady) -> std::optional<PreviewFrame>
    {
        if (PrivacyActive || !DesktopReady)
        {
            Cached_.reset();
            return std::nullopt;
        }
        const auto Now = std::chrono::steady_clock::now();
        if (Cached_ && LastSample_ != std::chrono::steady_clock::time_point{} && (Now - LastSample_) < MinInterval)
        {
            return Cached_;
        }

        std::uint16_t Width = 0;
        std::uint16_t Height = 0;
        const auto Bgra = CaptureScaledBgra(MaxWidth, MaxHeight, Width, Height);
        if (Bgra.empty())
            return Cached_;

        Bytes Jpeg = EncodeBgraToJpeg(Bgra, Width, Height, 0.55f);
        if (Jpeg.size() > MaxPayloadBytes)
            Jpeg = EncodeBgraToJpeg(Bgra, Width, Height, 0.32f);
        if (Jpeg.empty() || Jpeg.size() > MaxPayloadBytes)
            return Cached_;

        PreviewFrame Result;
        Result.CapturedAtEpochMs = EpochNowMs();
        Result.Width = Width;
        Result.Height = Height;
        Result.JpegBytes = std::move(Jpeg);
        Cached_ = Result;
        LastSample_ = Now;
        return Cached_;
    }

    auto PreviewSampler::CaptureWallpaper() -> std::optional<PreviewFrame>
    {
        const ComScope Apartment;
        HANDLE Raw = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &Raw)) return std::nullopt;
        const Handle Process(Raw, CloseHandle);
        alignas(TOKEN_USER) std::array<BYTE, sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE> Buffer{};
        DWORD Read = 0;
        if (!GetTokenInformation(Process.get(), TokenUser, Buffer.data(), static_cast<DWORD>(Buffer.size()), &Read))
            return std::nullopt;
        const auto Sid = reinterpret_cast<const TOKEN_USER*>(Buffer.data())->User.Sid;
        return IsWellKnownSid(Sid, WinLocalSystemSid) ? ConsoleWallpaper(*this, WallpaperSize_ == WallpaperSize::Native)
                                                      : CurrentWallpaper(*this);
    }

    auto PreviewSampler::SolidWallpaper(std::uint32_t Color) -> std::optional<PreviewFrame>
    {
        std::array<BYTE, 16 * 16 * 4> Pixels{};
        for (std::size_t I = 0; I < Pixels.size(); I += 4)
        {
            Pixels[I] = GetBValue(Color);
            Pixels[I + 1] = GetGValue(Color);
            Pixels[I + 2] = GetRValue(Color);
        }
        auto Jpeg = EncodeBgraToJpeg(Pixels, 16, 16, 0.95f);
        if (Jpeg.empty()) return std::nullopt;
        return PreviewFrame{EpochNowMs(), 16, 16, std::move(Jpeg)};
    }

    auto PreviewSampler::LoadWallpaper(const std::wstring& Path) -> std::optional<PreviewFrame>
    {
        // 不让自动封面请求触发 UNC、映射网络盘或云端占位文件的下载。
        if (Path.size() < 4 || Path[1] != L':' || Path[2] != L'\\' ||
            Path.find(L':', 2) != Path.npos || GetDriveTypeW(Path.substr(0, 3).c_str()) != DRIVE_FIXED)
            return std::nullopt;
        const auto Raw = CreateFileW(Path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (Raw == INVALID_HANDLE_VALUE) return std::nullopt;
        const Handle File(Raw, CloseHandle);
        BY_HANDLE_FILE_INFORMATION Info{};
        if (GetFileType(Raw) != FILE_TYPE_DISK || !GetFileInformationByHandle(Raw, &Info) ||
            (Info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE)) ||
            Info.nFileSizeHigh || !Info.nFileSizeLow || Info.nFileSizeLow > 64 * 1024 * 1024)
            return std::nullopt;
        const auto Mtime = (std::uint64_t{Info.ftLastWriteTime.dwHighDateTime} << 32) | Info.ftLastWriteTime.dwLowDateTime;
        const auto FileId = (std::uint64_t{Info.nFileIndexHigh} << 32) | Info.nFileIndexLow;
        if (CachedWallpaper_ && CachedWallpaperKey_ == Path && CachedWallpaperMtime_ == Mtime &&
            CachedFileId_ == FileId && CachedFileSize_ == Info.nFileSizeLow)
            return CachedWallpaper_;

        Bytes Data(Info.nFileSizeLow);
        DWORD Read = 0;
        if (!ReadFile(Raw, Data.data(), Info.nFileSizeLow, &Read, nullptr) || Read != Info.nFileSizeLow)
            return std::nullopt;
        std::uint16_t Width = 0;
        std::uint16_t Height = 0;
        auto Jpeg = LoadScaledWallpaperJpeg(Data, WallpaperSize_, Width, Height);
        if (Jpeg.empty())
            return std::nullopt;

        PreviewFrame Result;
        Result.CapturedAtEpochMs = EpochNowMs();
        Result.Width = Width;
        Result.Height = Height;
        Result.JpegBytes = std::move(Jpeg);
        CachedWallpaper_ = Result;
        CachedWallpaperKey_ = Path;
        CachedWallpaperMtime_ = Mtime;
        CachedFileId_ = FileId;
        CachedFileSize_ = Info.nFileSizeLow;
        return CachedWallpaper_;
    }

    auto PreviewSampler::Clear() -> void
    {
        Cached_.reset();
        LastSample_ = {};
        CachedWallpaper_.reset();
        CachedWallpaperKey_.clear();
        CachedWallpaperMtime_ = 0;
        CachedFileId_ = 0;
        CachedFileSize_ = 0;
    }

    auto EncodePreviewFrame(const PreviewFrame& Frame) -> Bytes
    {
        Bytes Out;
        Out.reserve(12 + Frame.JpegBytes.size());
        for (int Shift = 56; Shift >= 0; Shift -= 8)
            Out.push_back(static_cast<std::uint8_t>((Frame.CapturedAtEpochMs >> Shift) & 0xffu));
        Out.push_back(static_cast<std::uint8_t>((Frame.Width >> 8) & 0xffu));
        Out.push_back(static_cast<std::uint8_t>(Frame.Width & 0xffu));
        Out.push_back(static_cast<std::uint8_t>((Frame.Height >> 8) & 0xffu));
        Out.push_back(static_cast<std::uint8_t>(Frame.Height & 0xffu));
        Out.insert(Out.end(), Frame.JpegBytes.begin(), Frame.JpegBytes.end());
        return Out;
    }
}
