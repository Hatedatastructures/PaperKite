#include <media/CodecQuirks.hpp>
#include <media/DeviceCaps.hpp>
#include <media/Endpoint.hpp>
#include <media/detail/EncoderControl.hpp>
#include <media/detail/EndpointState.hpp>
#include <media/detail/GstHelpers.hpp>
#include <media/detail/PrewarmPool.hpp>

#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#else
#include <gst/video/gstvideodecoder.h>
#endif

#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>

namespace lr::media
{
    namespace
    {
        std::once_flag GstInitialized;

#ifdef _WIN32
        struct CachedQuirkState
        {
            std::string PrimaryGpu;
            std::vector<CodecQuirkRule> Rules;
        };

        [[nodiscard]] auto ResolveQuirksPath() -> std::filesystem::path
        {
            wchar_t ModulePath[MAX_PATH]{};
            const DWORD Len = GetModuleFileNameW(nullptr, ModulePath, MAX_PATH);
            if (Len > 0 && Len < MAX_PATH)
            {
                const auto Adjacent = std::filesystem::path(ModulePath).parent_path() / L"codec_quirks.json";
                if (std::filesystem::is_regular_file(Adjacent))
                {
                    return Adjacent;
                }
            }
            const auto Packaged = std::filesystem::path(L"packaging") / L"Windows" / L"codec_quirks.json";
            if (std::filesystem::is_regular_file(Packaged))
            {
                return Packaged;
            }
            return {};
        }

        [[nodiscard]] auto ResolveDeviceCapsCachePath() -> std::filesystem::path
        {
            wchar_t LocalAppData[MAX_PATH]{};
            const DWORD Len = GetEnvironmentVariableW(L"LOCALAPPDATA", LocalAppData, MAX_PATH);
            if (Len > 0 && Len < MAX_PATH)
            {
                return std::filesystem::path(LocalAppData) / L"LanRemote" / L"device_caps.json";
            }
            return {};
        }

        [[nodiscard]] auto GetCachedQuirkState() -> const CachedQuirkState&
        {
            static const CachedQuirkState State = []() -> CachedQuirkState
            {
                CachedQuirkState Out{};
                try
                {
                    const auto CachePath = ResolveDeviceCapsCachePath();
                    const auto Caps = CachePath.empty() ? ProbeLocalDeviceCaps() : LoadOrProbeDeviceCaps(CachePath);
                    if (!Caps.Adapters.empty())
                    {
                        Out.PrimaryGpu = Caps.Adapters.front().Name;
                    }
                    const auto QuirksPath = ResolveQuirksPath();
                    Out.Rules = QuirksPath.empty() ? DefaultCodecQuirks() : LoadCodecQuirks(QuirksPath);
                }
                catch (...)
                {
                    Out.Rules = DefaultCodecQuirks();
                }
                return Out;
            }();
            return State;
        }
#endif
    } // namespace

    void Initialize(const std::filesystem::path& Runtime)
    {
        std::call_once(GstInitialized,
            [&]
            {
#ifdef _WIN32
                struct NetworkRuntime
                {
                    NetworkRuntime()
                    {
                        WSADATA WsaState{};
                        if (WSAStartup(MAKEWORD(2, 2), &WsaState) != 0)
                        {
                            throw std::runtime_error("Winsock initialization failed");
                        }
                    }

                    ~NetworkRuntime()
                    {
                        WSACleanup();
                    }
                };
                static const NetworkRuntime Network;
                if (!Runtime.empty())
                {
                    const auto Plugins = Runtime / "lib" / "gstreamer-1.0";
                    if (!std::filesystem::is_directory(Plugins))
                    {
                        throw std::runtime_error("GStreamer plugin directory is missing");
                    }
                    SetEnvironmentVariableW(L"GST_PLUGIN_PATH", nullptr);
                    SetEnvironmentVariableW(L"GST_PLUGIN_PATH_1_0", nullptr);
                    SetEnvironmentVariableW(L"GST_PLUGIN_SYSTEM_PATH_1_0", Plugins.c_str());
                    SetEnvironmentVariableW(L"GST_REGISTRY_UPDATE", L"yes");
                    SetEnvironmentVariableW(L"GST_REGISTRY_FORK", L"no");
                    // The application directory supplies the matching DLLs. Do not load a user's global plugins.
                }
#else
                (void)Runtime; // Linux uses the system GStreamer registry and plugin search paths.
#endif
                GError* Error = nullptr;
                if (!gst_init_check(nullptr, nullptr, &Error))
                {
                    const std::string Message = Error ? Error->message : "GStreamer initialization failed";
                    g_clear_error(&Error);
                    throw std::runtime_error(Message);
                }
            });
    }

#ifdef _WIN32
    namespace detail
    {
        auto SelectSenderVideoFactory(const VideoConfig& Video, bool NvencH264, bool Hardware) noexcept
            -> const char*;
    } // namespace detail

    auto ActiveCodecQuirkReasons(std::string_view Role)
        -> std::vector<std::string>
    {
        const auto& State = GetCachedQuirkState();
        if (State.PrimaryGpu.empty())
        {
            return {};
        }
        return EvaluateCodecQuirks({State.PrimaryGpu, std::string(Role), "windows", ""}, State.Rules).Reasons;
    }

    void PreloadVideoPlugins(bool Sending, std::stop_token Stop, const std::function<void()>& BeforeHardware)
    {
        detail::MediaPrewarmPool::Shared().WarmUp(Sending, Stop, BeforeHardware);
    }

    bool SupportsVideoFormat(bool Sending, const VideoConfig& Video, bool PreferUnifiedNvenc)
    {
        Initialize({});
        const bool Av1 = Video.Codec == VideoCodec::Av1;
        const bool Hevc = Video.Codec == VideoCodec::Hevc;
        const bool TrueColor = Video.Chroma == VideoChroma::Yuv444;
        const auto& QuirkState = GetCachedQuirkState();
        if (!QuirkState.PrimaryGpu.empty())
        {
            const auto Decision = EvaluateCodecQuirks(
                {QuirkState.PrimaryGpu, Sending ? "host" : "controller", "windows", ""},
                QuirkState.Rules);
            if ((Hevc && Decision.DisableHevc) || (Av1 && Decision.DisableAv1) ||
                (TrueColor && Decision.Disable444))
            {
                return false;
            }
        }
        if (Av1 && (TrueColor || !detail::HasFactory("av1parse") ||
                       !detail::HasFactory(Sending ? "rtpav1pay" : "rtpav1depay")))
        {
            return false;
        }
        if (Hevc && (!detail::HasFactory("h265parse") ||
                        !detail::HasFactory(Sending ? "rtph265pay" : "rtph265depay")))
        {
            return false;
        }
        const bool NvencH264 = !Av1 && !Hevc && Sending && !Video.Software &&
            (TrueColor || UseNvencH264(PreferUnifiedNvenc));
        const char* HardwareFactory = nullptr;
        if (Sending)
        {
            HardwareFactory = detail::SelectSenderVideoFactory(Video, NvencH264, !Video.Software);
        }
        else if (Av1)
        {
            HardwareFactory = detail::HasFactory("d3d11av1dec") ? "d3d11av1dec" : "dav1ddec";
        }
        else if (Hevc)
        {
            if (TrueColor)
            {
                HardwareFactory = detail::HasFactory("nvh265dec") ? "nvh265dec" : "avdec_h265";
            }
            else
            {
                HardwareFactory = detail::HasFactory("d3d11h265dec") ? "d3d11h265dec"
                    : detail::HasFactory("nvh265dec")                ? "nvh265dec"
                                                                     : "avdec_h265";
            }
        }
        else
        {
            if (TrueColor)
            {
                HardwareFactory = detail::HasFactory("nvh264dec") ? "nvh264dec" : "avdec_h264";
            }
            else
            {
                HardwareFactory = !Video.Software && detail::HasFactory("d3d11h264dec") ? "d3d11h264dec"
                    : !Video.Software && detail::HasFactory("nvh264dec")                ? "nvh264dec"
                                                                                        : "openh264dec";
            }
        }
        const bool Hardware = Av1 || Hevc || TrueColor ||
            (!Video.Software && std::string_view(HardwareFactory) != "openh264enc" &&
                std::string_view(HardwareFactory) != "openh264dec");
        const auto Factory = detail::Object(gst_element_factory_find(Hardware ? HardwareFactory
                : Sending                                                     ? "openh264enc"
                                                                              : "openh264dec"));
        if (!Factory)
        {
            return false;
        }
        const auto Direction = Sending ? GST_PAD_SINK : GST_PAD_SRC;
        const bool UsesSystemFallback =
            !Hardware || std::string_view(HardwareFactory).starts_with("avdec_");
        std::string Description;
        if (TrueColor)
        {
            const auto* Fmt = (Hevc && Video.Color == VideoColor::Hdr10) ? "Y444_16LE" : "Y444";
            const bool NvdecUpload = !Sending && std::string_view(HardwareFactory).starts_with("nv") &&
                Video.Color == VideoColor::Sdr && detail::HasFactory("d3d11upload") && detail::HasFactory("d3d11convert");
            Description = UsesSystemFallback || NvdecUpload
                ? std::string("video/x-raw,format=") + Fmt
                : std::string("video/x-raw(memory:D3D11Memory),format=") + Fmt;
        }
        else
        {
            Description = (Av1 || (Hevc && Video.Color == VideoColor::Hdr10))
                ? "video/x-raw(memory:D3D11Memory),format=P010_10LE"
                : Hardware ? "video/x-raw(memory:D3D11Memory),format=NV12"
                           : "video/x-raw,format=I420";
        }
        Description +=
            ",width=" + std::to_string(Video.MaxWidth) + ",height=" + std::to_string(Video.MaxHeight);
        if (Video.Fps)
        {
            Description += ",framerate=" + std::to_string(Video.Fps) + "/1";
        }
        const auto Requested = detail::CapsFromString(Description.c_str());
        if (!Requested)
        {
            return false;
        }
        for (auto* Entry = gst_element_factory_get_static_pad_templates(Factory.get()); Entry;
            Entry = Entry->next)
        {
            auto* Pad = static_cast<GstStaticPadTemplate*>(Entry->data);
            if (Pad->direction != Direction)
            {
                continue;
            }
            const auto Supported = detail::CapsPtr(gst_static_pad_template_get_caps(Pad));
            if (Supported && gst_caps_can_intersect(Requested.get(), Supported.get()))
            {
                return true;
            }
        }
        return false;
    }

    bool SupportsAv1Video(bool Sending, unsigned Width, unsigned Height)
    {
        auto Video = AutomaticVideo;
        Video.Codec = VideoCodec::Av1;
        Video.MaxWidth = Width;
        Video.MaxHeight = Height;
        Video.Fps = 0;
        return SupportsVideoFormat(Sending, Video);
    }

    bool SupportsHevcVideo(bool Sending, unsigned Width, unsigned Height, bool TrueColor444)
    {
        auto Video = AutomaticVideo;
        Video.Codec = VideoCodec::Hevc;
        Video.MaxWidth = Width;
        Video.MaxHeight = Height;
        Video.Fps = 0;
        Video.Chroma = TrueColor444 ? VideoChroma::Yuv444 : VideoChroma::Yuv420;
        return SupportsVideoFormat(Sending, Video);
    }

    bool UseNvencH264(bool PreferUnifiedNvenc)
    {
        Initialize({});
        // 只要本机存在 NVENC D3D11 编码器就默认优先使用，显著降低编码延迟并支持无限 GOP 与超低延迟调优。
        (void)PreferUnifiedNvenc;
        return detail::HasFactory("nvd3d11h264enc");
    }

    bool SupportsSystemAudio(bool Sending)
    {
        Initialize({});
        return detail::HasFactory("audioconvert") && detail::HasFactory("audioresample") &&
            (Sending ? detail::HasFactory("wasapi2src") && detail::HasFactory("opusenc") &&
                       detail::HasFactory("rtpopuspay")
                     : detail::HasFactory("wasapi2sink") && detail::HasFactory("opusdec") &&
                       detail::HasFactory("rtpopusdepay"));
    }
#else
    void PreloadVideoPlugins(bool, std::stop_token, const std::function<void()>&)
    {
        Initialize({});
    }

    bool SupportsAv1Video(bool, unsigned, unsigned)
    {
        return false;
    }

    bool SupportsHevcVideo(bool, unsigned, unsigned, bool)
    {
        return false;
    }

    bool SupportsSystemAudio(bool)
    {
        return false;
    }
#endif

    namespace detail
    {
        auto ValidateEndpointCapabilities(const Options& Config)
            -> void
        {
#ifdef _WIN32
            if (Config.Video.Codec == VideoCodec::Av1 &&
                !SupportsAv1Video(Config.Sending, Config.Video.MaxWidth, Config.Video.MaxHeight))
            {
                throw std::runtime_error("the AV1 hardware backend is unavailable");
            }
            if (Config.Video.Codec == VideoCodec::Hevc &&
                !SupportsHevcVideo(Config.Sending, Config.Video.MaxWidth, Config.Video.MaxHeight,
                    Config.Video.Chroma == VideoChroma::Yuv444))
            {
                throw std::runtime_error("the HEVC hardware backend is unavailable");
            }
#else
            if (Config.Sending && !Config.TestPattern)
            {
                throw std::runtime_error("Linux sending requires a test pattern");
            }
            if (Config.Ice.Route != MediaRoute::Lan || Config.Video.Codec != VideoCodec::H264 ||
                Config.Video.Color == VideoColor::Hdr10 || Config.Audio)
            {
                throw std::runtime_error(
                    "the Linux endpoint supports LAN SDR H.264 video with a DataChannel");
            }
#endif
            for (const auto* Name : {"webrtcbin", "nicesrc", "nicesink", "rtpbin", "sctpenc",
                     "sctpdec", "dtlssrtpenc", "dtlssrtpdec", "appsrc", "appsink"})
            {
                if (!HasFactory(Name))
                {
                    throw std::runtime_error(std::string("required GStreamer element missing: ") + Name);
                }
            }
        }

#ifdef _WIN32
        [[nodiscard]] auto FactorySupportsY444Input(const char* FactoryName) noexcept -> bool
        {
            const auto Factory = Object(gst_element_factory_find(FactoryName));
            if (!Factory)
            {
                return false;
            }
            const auto Wanted = CapsFromString("video/x-raw(memory:D3D11Memory),format=Y444");
            const auto WantedSys = CapsFromString("video/x-raw,format=Y444");
            for (auto* Entry = gst_element_factory_get_static_pad_templates(Factory.get()); Entry;
                Entry = Entry->next)
            {
                auto* Pad = static_cast<GstStaticPadTemplate*>(Entry->data);
                if (Pad->direction != GST_PAD_SINK)
                {
                    continue;
                }
                const auto Supported = CapsPtr(gst_static_pad_template_get_caps(Pad));
                if (Supported &&
                    ((Wanted && gst_caps_can_intersect(Wanted.get(), Supported.get())) ||
                        (WantedSys && gst_caps_can_intersect(WantedSys.get(), Supported.get()))))
                {
                    return true;
                }
            }
            return false;
        }

        auto SelectSenderVideoFactory(const VideoConfig& Video, bool NvencH264, bool Hardware) noexcept
            -> const char*
        {
            const bool TrueColor = Video.Chroma == VideoChroma::Yuv444;
            if (Video.Codec == VideoCodec::Av1)
            {
                if (HasFactory("nvd3d11av1enc"))
                {
                    return "nvd3d11av1enc";
                }
                if (HasFactory("amfav1enc"))
                {
                    return "amfav1enc";
                }
                if (HasFactory("qsvav1enc"))
                {
                    return "qsvav1enc";
                }
                return "nvd3d11av1enc";
            }
            if (Video.Codec == VideoCodec::Hevc)
            {
                if (HasFactory("nvd3d11h265enc"))
                {
                    return "nvd3d11h265enc";
                }
                if (TrueColor)
                {
                    if (FactorySupportsY444Input("amfh265enc"))
                    {
                        return "amfh265enc";
                    }
                    if (FactorySupportsY444Input("qsvh265enc"))
                    {
                        return "qsvh265enc";
                    }
                }
                if (HasFactory("amfh265enc"))
                {
                    return "amfh265enc";
                }
                if (HasFactory("qsvh265enc"))
                {
                    return "qsvh265enc";
                }
                if (HasFactory("mfh265enc"))
                {
                    return "mfh265enc";
                }
                return "nvd3d11h265enc";
            }
            if (NvencH264 || TrueColor)
            {
                if (HasFactory("nvd3d11h264enc"))
                {
                    return "nvd3d11h264enc";
                }
                if (TrueColor)
                {
                    if (FactorySupportsY444Input("amfh264enc"))
                    {
                        return "amfh264enc";
                    }
                    if (FactorySupportsY444Input("qsvh264enc"))
                    {
                        return "qsvh264enc";
                    }
                }
                return "nvd3d11h264enc";
            }
            if (!Hardware)
            {
                return "openh264enc";
            }
            if (HasFactory("amfh264enc"))
            {
                return "amfh264enc";
            }
            if (HasFactory("qsvh264enc"))
            {
                return "qsvh264enc";
            }
            return HasFactory("mfh264enc") ? "mfh264enc" : "openh264enc";
        }

        auto SelectReceiverVideoFactory(const VideoConfig& Video) noexcept
            -> const char*
        {
            const bool TrueColor = Video.Chroma == VideoChroma::Yuv444;
            if (Video.Codec == VideoCodec::Av1)
            {
                return "d3d11av1dec";
            }
            if (Video.Codec == VideoCodec::Hevc)
            {
                if (TrueColor)
                {
                    return HasFactory("nvh265dec") ? "nvh265dec" : "avdec_h265";
                }
                if (HasFactory("d3d11h265dec"))
                {
                    return "d3d11h265dec";
                }
                return HasFactory("nvh265dec") ? "nvh265dec" : "avdec_h265";
            }
            if (TrueColor)
            {
                return HasFactory("nvh264dec") ? "nvh264dec" : "avdec_h264";
            }
            return !Video.Software && HasFactory("d3d11h264dec") ? "d3d11h264dec" : "openh264dec";
        }

        auto BuildReceiverChainPlan(const Options& Config)
            -> ReceiverChainPlan
        {
            ReceiverChainPlan Plan{};
            const bool Av1 = Config.Video.Codec == VideoCodec::Av1;
            const bool Hevc = Config.Video.Codec == VideoCodec::Hevc;
            const bool TrueColor = Config.Video.Chroma == VideoChroma::Yuv444;
            const bool Hdr = Config.Video.Color == VideoColor::Hdr10;
            Plan.Factory = SelectReceiverVideoFactory(Config.Video);
            Plan.DirectVideo = Config.DirectLanKey.has_value() && Config.DirectLanPeer.has_value();

            if (Plan.DirectVideo)
            {
                Plan.Chain =
                    std::string("appsrc name=direct_src is-live=true do-timestamp=true emit-signals=false "
                                "format=time max-buffers=1 max-bytes=0 stream-type=stream caps=\"") +
                    DirectStreamCaps(Config.Video.Codec) + "\" ! " +
                    CodecParserName(Config.Video.Codec) + " ! ";
            }
            else
            {
                Plan.Chain = Av1
                    ? "rtpav1depay wait-for-keyframe=true request-keyframe=true ! av1parse ! "
                    : Hevc
                    ? "rtph265depay wait-for-keyframe=true request-keyframe=true ! h265parse ! "
                    : "rtph264depay wait-for-keyframe=true request-keyframe=true ! h264parse ! ";
            }
            if (Av1 || Hevc || Config.ExactVideo)
            {
                Plan.ReceiveWidthLimit = Config.Video.MaxWidth;
                Plan.ReceiveHeightLimit = Config.Video.MaxHeight;
                Plan.Chain += std::string("capsfilter name=receive_format caps=\"") +
                    CodecMediaMime(Config.Video.Codec) +
                    ",width=" + std::to_string(Plan.ReceiveWidthLimit) +
                    ",height=" + std::to_string(Plan.ReceiveHeightLimit) + "\" ! ";
            }

            const bool IsD3d11HwDec = std::string_view(Plan.Factory).starts_with("d3d11");
            const bool IsNvHwDec = std::string_view(Plan.Factory).starts_with("nv");
            Plan.Chain += std::string(Plan.Factory) + " name=decoder qos=false";
            if (IsD3d11HwDec || IsNvHwDec)
            {
                Plan.Chain += " automatic-request-sync-points=true";
            }
            if (IsNvHwDec)
            {
                Plan.Chain += " max-display-delay=0";
            }
            Plan.Chain += " ! ";
            // 4:4:4 图像保留每个像素的色度；Windows NVDEC 4:4:4 优先直出 CUDAMemory Y444，
            // 由 DxgiSurface 经驱动内置 nvcuda.dll 纯显存零拷贝至 D3D11 平面纹理并在单 Pass 着色器渲染，
            // 彻底省去 25MB/帧 PCIe 内存往返与 d3d11convert 3D 占用（4K 4:4:4 从 18.4ms/54fps 提至 ~7.8ms/128fps）。
            const bool TrueColorGpu = TrueColor && Hevc && !Hdr && IsNvHwDec && Config.VideoWindow;
            const bool CanCudaZeroCopy = TrueColorGpu &&
                (GetModuleHandleW(L"nvcuda.dll") != nullptr || LoadLibraryW(L"nvcuda.dll") != nullptr);
            if (CanCudaZeroCopy)
            {
                Plan.Chain += "video/x-raw(memory:CUDAMemory),format=Y444 ! ";
            }
            else if (TrueColorGpu && HasFactory("d3d11upload"))
            {
                // 非 CUDA 驱动环境退回 d3d11upload 上传 3 平面 Y444，仍跳过 d3d11convert 交给 DxgiSurface 直出。
                Plan.Chain += "video/x-raw(ANY),format=Y444 ! d3d11upload ! "
                              "video/x-raw(memory:D3D11Memory),format=Y444 ! ";
            }
            else if (TrueColor && IsNvHwDec)
            {
                // NVDEC 硬件解码 Y444/Y444_16LE 直送 d3d11videosink。
                Plan.Chain += std::string("video/x-raw(ANY),format=") +
                    (Hevc && Hdr ? "Y444_16LE" : "Y444") + " ! ";
            }
            else if (Hdr)
            {
                Plan.Chain += "video/x-raw(memory:D3D11Memory),format=P010_10LE,colorimetry=bt2100-pq ! ";
            }
            const bool Upload = Config.RegionPresentation && std::string_view(Plan.Factory) == "openh264dec" &&
                HasFactory("d3d11upload") && HasFactory("videoconvert");
            // 真彩只有走原生合成器时才能叠加区域增量，其余情况沿用常规视频路径。
            const bool NativePresent = Config.VideoWindow && !Hdr &&
                ((!TrueColor && (IsD3d11HwDec || Upload)) ||
                    (TrueColorGpu && (CanCudaZeroCopy || HasFactory("d3d11upload"))));
            if (NativePresent)
            {
                // 原生零队列 DXGI FLIP_DISCARD 硬件呈现器：省去解码器到呈现器之间的冗余 queue 线程跳变与缓冲槽，
                // 解码出帧同线程 0ms 直调着色器/硬件合成 + Present(0)，将鼠标操作到上屏延迟压到物理极限。
                Plan.NativePresenter = true;
                if (Upload) Plan.Chain += "videoconvert ! video/x-raw,format=NV12 ! d3d11upload ! ";
                Plan.Chain += "appsink name=render "
                              "caps=\"video/x-raw(memory:CUDAMemory),format=Y444;"
                              "video/x-raw(memory:D3D11Memory),format={NV12,BGRA,P010_10LE,Y444}\" "
                              "sync=false async=false qos=false emit-signals=false "
                              "enable-last-sample=true max-buffers=1 drop=true";
            }
            else if (Config.VideoWindow)
            {
                Plan.Chain += "queue max-size-buffers=1 max-size-bytes=0 max-size-time=0 leaky=downstream ! ";
                // 关闭 qos 并将 processing-deadline 与 throttle-time 压至 0，消除 GstBaseSink 默认 20ms 隐式处理余量。
                Plan.Chain += "d3d11videosink name=render sync=false async=false qos=false "
                              "processing-deadline=0 max-lateness=-1 throttle-time=0 force-aspect-ratio=true "
                              "enable-navigation-events=false";
                if (Hdr)
                {
                    Plan.Chain += Config.HdrOutput
                        ? " display-format=r10g10b10a2-unorm"
                        : " display-format=b8g8r8a8-unorm gamma-mode=remap primaries-mode=fast";
                }
            }
            else
            {
                Plan.Chain += "queue max-size-buffers=1 max-size-bytes=0 max-size-time=0 leaky=downstream ! ";
                Plan.Chain += "fakesink name=render sync=false async=false qos=false processing-deadline=0";
            }
            return Plan;
        }
#else
        auto BuildLinuxReceiveChain(const Options& Config, bool HasRenderSink)
            -> std::string
        {
            // OpenH264 needs Annex B even when a hardware decoder also advertises AVC input.
            std::string Chain =
                "rtph264depay name=depay wait-for-keyframe=true request-keyframe=true ! h264parse "
                "! video/x-h264,stream-format=byte-stream,alignment=au";
            if (Config.ExactVideo)
            {
                Chain += ",width=" + std::to_string(Config.Video.MaxWidth) +
                    ",height=" + std::to_string(Config.Video.MaxHeight);
            }
            Chain +=
                " ! decodebin name=decoder caps=\"video/x-raw(ANY)\" expose-all-streams=false ! "
                "queue name=decoded max-size-buffers=2 max-size-bytes=0 max-size-time=0 leaky=downstream ! ";
            Chain += HasRenderSink ? "videoconvert name=output" : "fakesink name=render sync=false async=false";
            return Chain;
        }

        auto ResolveLinuxDecoderName(GstElement* VideoBin)
            -> std::string
        {
            const auto Decoder = Object(FindElementByType(VideoBin, GST_TYPE_VIDEO_DECODER));
            if (Decoder)
            {
                if (const auto* Name = gst_element_get_metadata(Decoder.get(), GST_ELEMENT_METADATA_LONGNAME))
                {
                    return Name;
                }
            }
            return {};
        }

        auto AttachLinuxBaseSink(void* VideoWindow) noexcept
            -> GstElement*
        {
            auto* Render = static_cast<GstElement*>(VideoWindow);
            if (!Render)
            {
                return nullptr;
            }
            // A composed sink can create its actual video sink during NULL -> READY.
            auto* Found = FindElementByType(Render, GST_TYPE_BASE_SINK);
            if (Found)
            {
                g_object_set(Found, "sync", FALSE, "async", FALSE, nullptr);
            }
            return Found;
        }

        auto DetachLinuxRenderSink(const Options& Config, GstElement* VideoBin) noexcept
            -> void
        {
            auto* Render = static_cast<GstElement*>(Config.VideoWindow);
            if (!Config.Sending && VideoBin && GST_IS_ELEMENT(Render) &&
                gst_object_has_as_parent(GST_OBJECT(Render), GST_OBJECT(VideoBin)))
            {
                gst_bin_remove(GST_BIN(VideoBin), Render);
            }
        }

        // decodebin's autoplug-sort signal uses GValueArray. Keep registry rank order within each group.
        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        auto PreferHardwareFactories(GstElement*, GstPad*, GstCaps*, GValueArray* Factories, gpointer)
            -> GValueArray*
        {
            auto* Ordered = g_value_array_new(Factories->n_values);
            for (const bool Hardware : {true, false})
            {
                for (guint I = 0; I < Factories->n_values; ++I)
                {
                    const auto* Value = &Factories->values[I];
                    auto* Factory = GST_ELEMENT_FACTORY(g_value_get_object(Value));
                    const bool Accelerated =
                        gst_element_factory_list_is_type(Factory, GST_ELEMENT_FACTORY_TYPE_HARDWARE);
                    if (Accelerated == Hardware)
                    {
                        g_value_array_append(Ordered, Value);
                    }
                }
            }
            return Ordered;
        }
        G_GNUC_END_IGNORE_DEPRECATIONS

        // A GL sink can wrap a GstBaseSink, and decodebin creates its concrete decoder after negotiation.
        auto FindElementByType(GstElement* Root, GType Type)
            -> GstElement*
        {
            if (g_type_is_a(G_OBJECT_TYPE(Root), Type))
            {
                return GST_ELEMENT(gst_object_ref(Root));
            }
            if (!GST_IS_BIN(Root))
            {
                return nullptr;
            }
            auto* Children = gst_bin_iterate_recurse(GST_BIN(Root));
            GValue Match = G_VALUE_INIT;
            const auto Found = gst_iterator_find_custom(
                Children,
                [](gconstpointer Item, gconstpointer Wanted) -> gint
                {
                    auto* Child = g_value_get_object(static_cast<const GValue*>(Item));
                    return g_type_is_a(G_OBJECT_TYPE(Child), *static_cast<const GType*>(Wanted)) ? 0 : 1;
                },
                &Match, &Type);
            gst_iterator_free(Children);
            if (!Found)
            {
                return nullptr;
            }
            auto* Matched = GST_ELEMENT(g_value_dup_object(&Match));
            g_value_unset(&Match);
            return Matched;
        }
#endif
    } // namespace detail

#ifndef _WIN32
    auto Endpoint::EndpointState::ConfigureLinuxVideo()
        -> void
    {
        auto* Render = static_cast<GstElement*>(Options.VideoWindow);
        const std::string Chain = detail::BuildLinuxReceiveChain(Options, Render != nullptr);
        const auto Branch = detail::Object(GST_ELEMENT(gst_object_ref_sink(detail::ParseBin(Chain, FALSE))));
        if (!gst_bin_add(GST_BIN(Pipeline), Branch.get()))
        {
            throw std::runtime_error("cannot add video receive bin");
        }
        Video = Branch.get();

        // The queue also has an unlinked sink until decodebin exposes raw video. Ghost only the RTP input.
        const auto Depay = detail::BinElement(Video, "depay");
        const auto RtpInput = detail::StaticPad(Depay.get(), "sink");
        const auto InputPad = detail::Object(GST_PAD(gst_object_ref_sink(gst_ghost_pad_new("sink", RtpInput.get()))));
        if (!gst_element_add_pad(Video, InputPad.get()))
        {
            throw std::runtime_error("cannot expose the H.264 RTP input");
        }

        const auto Decoder = detail::BinElement(Video, "decoder");
        if (Options.Video.Software)
        {
            g_object_set(Decoder.get(), "force-sw-decoders", TRUE, nullptr);
        }
        else
        {
            g_signal_connect(
                Decoder.get(), "autoplug-sort", G_CALLBACK(detail::PreferHardwareFactories), nullptr);
        }
        MediaElement = gst_bin_get_by_name(GST_BIN(Video), "decoded");
        Watch(Video, "sink", true);
        detail::WatchFirstBufferTick<Clock>(MediaElement, "sink", DecodeTick);
        if (Render)
        {
            if (!GST_IS_ELEMENT(Render))
            {
                throw std::runtime_error("Linux videoWindow must be a GStreamer element");
            }
            // Keep GTK's creation reference even if it is still floating. The bin acquires its own.
            if (g_object_is_floating(Render))
            {
                gst_object_ref_sink(Render);
            }
            if (!gst_bin_add(GST_BIN(Video), Render))
            {
                throw std::runtime_error("cannot add the GTK video sink");
            }
            const auto Output = detail::BinElement(Video, "output");
            if (!gst_element_link(Output.get(), Render))
            {
                throw std::runtime_error("cannot link the GTK video sink");
            }
            // GTK can reuse its sink after disconnect. Keep the session probe on our side of the link.
            Watch(Output.get(), "src", false);
        }
        else
        {
            Sink = gst_bin_get_by_name(GST_BIN(Video), "render");
            Watch(Sink, "sink", false);
        }
    }
#endif
} // namespace lr::media
