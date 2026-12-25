#include <media/detail/EncoderControl.hpp>
#include <media/detail/EndpointState.hpp>

#include <gst/video/video-event.h>

#include <algorithm>
#include <array>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace lr::media::detail
{
    namespace
    {
        constexpr char PlayoutDelayUri[] =
            "http://www.webrtc.org/experiments/rtp-hdrext/playout-delay";
        constexpr char H264RtpOutput[] =
            " ! h264parse name=encoded ! "
            "video/x-h264,alignment=au,profile=constrained-baseline "
            "! rtph264pay name=pay config-interval=-1 pt=96 aggregate-mode=zero-latency "
            "! capsfilter "
            "caps=\"application/x-rtp,media=video,encoding-name=H264,payload=96,clock-rate=90000\"";

        // 标准 WebRTC playout-delay RTP 头扩展（min=0, max=0），触发 Chromium/Android MediaCodec 低延迟模式并压低抖动缓冲。
        struct LrPlayoutDelayExt
        {
            GstRTPHeaderExtension Parent;
        };

        struct LrPlayoutDelayExtClass
        {
            GstRTPHeaderExtensionClass ParentClass;
        };

        G_DEFINE_TYPE(LrPlayoutDelayExt, lr_playout_delay_ext, GST_TYPE_RTP_HEADER_EXTENSION)

        auto LrPlayoutDelaySupportedFlags(GstRTPHeaderExtension*) -> GstRTPHeaderExtensionFlags
        {
            return static_cast<GstRTPHeaderExtensionFlags>(
                GST_RTP_HEADER_EXTENSION_ONE_BYTE | GST_RTP_HEADER_EXTENSION_TWO_BYTE);
        }

        auto LrPlayoutDelayMaxSize(GstRTPHeaderExtension*, const GstBuffer*) -> gsize
        {
            return 3;
        }

        auto LrPlayoutDelayWrite(GstRTPHeaderExtension*, const GstBuffer*, GstRTPHeaderExtensionFlags,
            GstBuffer*, guint8* Data, gsize Size) -> gssize
        {
            if (!Data || Size < 3)
            {
                return -1;
            }
            Data[0] = 0;
            Data[1] = 0;
            Data[2] = 0;
            return 3;
        }

        auto LrPlayoutDelayRead(GstRTPHeaderExtension*, GstRTPHeaderExtensionFlags, const guint8*,
            gsize, GstBuffer*) -> gboolean
        {
            return TRUE;
        }

        auto LrPlayoutDelaySetCapsFromAttributes(GstRTPHeaderExtension* Ext, GstCaps* Caps)
            -> gboolean
        {
            return gst_rtp_header_extension_set_caps_from_attributes_helper(Ext, Caps, "");
        }

        auto lr_playout_delay_ext_class_init(LrPlayoutDelayExtClass* Klass) -> void
        {
            auto* ExtClass = GST_RTP_HEADER_EXTENSION_CLASS(Klass);
            ExtClass->get_supported_flags = LrPlayoutDelaySupportedFlags;
            ExtClass->get_max_size = LrPlayoutDelayMaxSize;
            ExtClass->write = LrPlayoutDelayWrite;
            ExtClass->read = LrPlayoutDelayRead;
            ExtClass->set_caps_from_attributes = LrPlayoutDelaySetCapsFromAttributes;
            gst_rtp_header_extension_class_set_uri(ExtClass, PlayoutDelayUri);
        }

        auto lr_playout_delay_ext_init(LrPlayoutDelayExt*) -> void
        {
        }
    } // namespace

    auto ApplyEncoderBitrate(GstElement* Encoder, unsigned NextKbps, unsigned CurrentKbps,
        bool BitrateInBps) noexcept
        -> bool
    {
        if (!NextKbps || NextKbps == CurrentKbps || !Encoder)
        {
            return false;
        }
        const unsigned PeakKbps = std::min(500000u, NextKbps + NextKbps / 4u);
        const guint Scaled = static_cast<guint>(NextKbps * (BitrateInBps ? 1000u : 1u));
        const guint ScaledPeak = static_cast<guint>(PeakKbps * (BitrateInBps ? 1000u : 1u));
        // 升码率时先升 max-bitrate 再升 bitrate，降码率时先降 bitrate 再降 max-bitrate，
        // 保留 25% VBR 瞬态爆发余量，且不再动态改写 vbv-buffer-size，避免 NvEncReconfigureEncoder 重建卡顿。
        if (HasProperty(Encoder, "max-bitrate"))
        {
            if (NextKbps >= CurrentKbps)
            {
                g_object_set(Encoder, "max-bitrate", ScaledPeak, "bitrate", Scaled, nullptr);
            }
            else
            {
                g_object_set(Encoder, "bitrate", Scaled, "max-bitrate", ScaledPeak, nullptr);
            }
        }
        else
        {
            g_object_set(Encoder, "bitrate", Scaled, nullptr);
        }
        return true;
    }

    auto ComputeNvencVbvKbits(unsigned BitrateKbps, unsigned Fps, bool MobileLowLatency) noexcept
        -> unsigned
    {
        // <=60Hz 桌面保留 3 帧弹性缓冲（下限 4000 kbits）吸收滚屏熵增；
        // >60Hz 高刷游戏流按 <=120Hz 窗口分配 4 帧紧致 VBV，压平 IDR/复杂场景瞬态突发避免卡顿。
        if (MobileLowLatency)
        {
            const unsigned EffectiveFps = std::clamp(Fps, 1u, 60u);
            return std::clamp((BitrateKbps * 2u) / EffectiveFps, 1500u, 16000u);
        }
        if (Fps > 60u)
        {
            const unsigned EffectiveFps = std::clamp(Fps, 61u, 120u);
            return std::clamp((BitrateKbps * 4u) / EffectiveFps, 2500u, 16000u);
        }
        const unsigned EffectiveFps = std::clamp(Fps, 1u, 60u);
        return std::clamp((BitrateKbps * 3u) / EffectiveFps, 4000u, 24000u);
    }

    auto ComputeNvencTuning(const VideoConfig& Video, bool HighClarityPath) noexcept
        -> NvencTuning
    {
        NvencTuning Out{};
        const bool Av1 = Video.Codec == VideoCodec::Av1;
        const bool TrueColor = Video.Chroma == VideoChroma::Yuv444;
        const std::uint64_t PixelsPerSec = static_cast<std::uint64_t>(std::max(1u, Video.MaxWidth)) *
            static_cast<std::uint64_t>(std::max(1u, Video.MaxHeight)) *
            static_cast<std::uint64_t>(std::max(1u, Video.Fps));

        Out.Tune = "low-latency";
        Out.TemporalAq = true;
        Out.SpatialAq = false;
        Out.StrictGop = false;

        if (Av1)
        {
            Out.Preset = (PixelsPerSec > 650'000'000ull || Video.Fps > 120u) ? "p3" : "p4";
            Out.MultiPass = PixelsPerSec <= 1'050'000'000ull ? "two-pass-quarter" : "disabled";
            Out.QpMinI = HighClarityPath ? 45u : 55u;
            Out.QpMinP = HighClarityPath ? 50u : 60u;
            if (!(HighClarityPath && Video.Kbps > 30000u))
            {
                Out.ConstQuality = Video.Kbps <= 5000u ? 26u : (Video.Kbps <= 16000u ? 24u : 22u);
            }
            return Out;
        }

        Out.QpMinI = HighClarityPath ? 12u : 14u;
        Out.QpMinP = HighClarityPath ? 14u : 16u;
        if (TrueColor)
        {
            Out.Preset = Video.Fps > 90u ? "p2" : (Video.Fps > 60u ? "p3" : "p4");
            Out.MultiPass =
                (Video.Fps <= 60u && PixelsPerSec <= 520'000'000ull) ? "two-pass-quarter" : "disabled";
            Out.ConstQuality = 0u;
            return Out;
        }

        if (PixelsPerSec > 650'000'000ull)
        {
            Out.Preset = "p3";
            Out.MultiPass = "disabled";
        }
        else
        {
            Out.Preset = Video.Fps > 90u ? "p3" : "p4";
            Out.MultiPass = "two-pass-quarter";
        }
        if (!(HighClarityPath && Video.Kbps > 30000u))
        {
            Out.ConstQuality = Video.Kbps <= 5000u ? 22u : (Video.Kbps <= 16000u ? 20u : 19u);
        }
        return Out;
    }

    auto ComputeAdaptiveJitterMs(unsigned CurrentMs, bool IsLan, std::uint64_t DeltaLost,
        double JitterMs, unsigned& CleanStreak) noexcept
        -> unsigned
    {
        if (DeltaLost > 0 || JitterMs > 8.0)
        {
            CleanStreak = 0;
            const unsigned Floor = IsLan ? 20u : 25u;
            const unsigned Ceiling = IsLan ? 40u : 80u;
            const unsigned Bump = DeltaLost > 4 ? 12u : 6u;
            return std::clamp(std::max(CurrentMs + Bump, Floor), Floor, Ceiling);
        }
        if (!IsLan)
        {
            ++CleanStreak;
            if (CleanStreak >= 4 && CurrentMs > 20u)
            {
                CleanStreak = 0;
                return std::max(20u, CurrentMs - 5u);
            }
            return CurrentMs;
        }
        ++CleanStreak;
        if (CleanStreak >= 4 && CurrentMs > 5u)
        {
            CleanStreak = 0;
            return std::max(5u, CurrentMs > 12u ? CurrentMs - 4u : CurrentMs - 1u);
        }
        return std::clamp(CurrentMs, 5u, 40u);
    }

    auto QueryAdapterLuid(GstElement* Codec) noexcept
        -> std::optional<std::int64_t>
    {
        if (!Codec || !HasProperty(Codec, "adapter-luid"))
        {
            return std::nullopt;
        }
        gint64 Luid = 0;
        g_object_get(Codec, "adapter-luid", &Luid, nullptr);
        return Luid ? std::optional<std::int64_t>(Luid) : std::nullopt;
    }

    auto PushUpstreamForceKeyUnit(GstElement* Decoder, unsigned Count) noexcept
        -> bool
    {
        const auto SinkPad = StaticPad(Decoder, "sink");
        if (!SinkPad)
        {
            return false;
        }
        return gst_pad_push_event(SinkPad.get(),
            gst_video_event_new_upstream_force_key_unit(GST_CLOCK_TIME_NONE, TRUE, Count)) != FALSE;
    }

    auto SendUpstreamForceKeyUnit(GstElement* Encoder, unsigned Count) noexcept
        -> bool
    {
        const auto SrcPad = StaticPad(Encoder, "src");
        if (!SrcPad)
        {
            return false;
        }
        return gst_pad_send_event(SrcPad.get(),
            gst_video_event_new_upstream_force_key_unit(GST_CLOCK_TIME_NONE, TRUE, Count)) != FALSE;
    }

    auto SendDownstreamForceKeyUnit(GstElement* Encoder, unsigned Count) noexcept
        -> bool
    {
        const auto SinkPad = StaticPad(Encoder, "sink");
        if (!SinkPad)
        {
            return false;
        }
        return gst_pad_send_event(SinkPad.get(),
            gst_video_event_new_downstream_force_key_unit(GST_CLOCK_TIME_NONE, GST_CLOCK_TIME_NONE,
                GST_CLOCK_TIME_NONE, TRUE, Count)) != FALSE;
    }

    auto SizeCaps(const VideoConfig& Config)
        -> std::string
    {
        return ",width=" + std::to_string(Config.MaxWidth) +
            ",height=" + std::to_string(Config.MaxHeight) + ",framerate=" + std::to_string(Config.Fps) +
            "/1,pixel-aspect-ratio=1/1";
    }

    auto RawD3d11VideoCaps(const VideoConfig& Config, bool FullRange)
        -> std::string
    {
        const bool TrueColor = Config.Chroma == VideoChroma::Yuv444;
        const auto* Format = TrueColor
            ? (Config.Codec == VideoCodec::Hevc && Config.Color == VideoColor::Hdr10 ? "Y444_16LE" : "Y444")
            : (Config.Codec == VideoCodec::Av1 ||
                  (Config.Codec == VideoCodec::Hevc && Config.Color == VideoColor::Hdr10))
            ? "P010_10LE"
            : "NV12";
        // 全范围 BT.709 (1:3:5:1 = Range 0-255, Matrix BT709, Transfer BT709, Primaries BT709)
        // 避免 SDR 桌面 RGB 0-255 经 16-235 往返压缩损失 ~14% 灰阶，显著提升 ClearType 小字清晰度。
        const auto* Color = Config.Color == VideoColor::Hdr10 ? "bt2100-pq"
            : FullRange                                       ? "1:3:5:1"
                                                              : "bt709";
        return std::string("video/x-raw(memory:D3D11Memory),format=") + Format + ",colorimetry=" +
            Color + SizeCaps(Config);
    }

    auto CodecMediaMime(VideoCodec Codec) noexcept
        -> const char*
    {
        return Codec == VideoCodec::Av1 ? "video/x-av1"
            : Codec == VideoCodec::Hevc ? "video/x-h265"
                                        : "video/x-h264";
    }

    auto CodecParserName(VideoCodec Codec) noexcept
        -> const char*
    {
        return Codec == VideoCodec::Av1 ? "av1parse"
            : Codec == VideoCodec::Hevc ? "h265parse"
                                        : "h264parse";
    }

    auto CodecTagName(VideoCodec Codec) noexcept
        -> const char*
    {
        return Codec == VideoCodec::Av1 ? "AV1"
            : Codec == VideoCodec::Hevc ? "H.265"
                                        : "H.264";
    }

    auto HevcProfileName(const VideoConfig& Config) noexcept
        -> const char*
    {
        const bool Hdr = Config.Color == VideoColor::Hdr10;
        if (Config.Chroma == VideoChroma::Yuv444)
        {
            return Hdr ? "main-444-10" : "main-444";
        }
        return Hdr ? "main-10" : "main";
    }

    auto DirectStreamCaps(VideoCodec Codec) noexcept
        -> const char*
    {
        return Codec == VideoCodec::Av1  ? "video/x-av1,stream-format=obu-stream,alignment=tu"
            : Codec == VideoCodec::Hevc  ? "video/x-h265,stream-format=byte-stream,alignment=au"
                                         : "video/x-h264,stream-format=byte-stream,alignment=au";
    }

    auto RecordingOutputCaps(VideoCodec Codec) noexcept
        -> const char*
    {
        return Codec == VideoCodec::Av1 ? "video/x-av1"
            : Codec == VideoCodec::Hevc ? "video/x-h265,stream-format=hvc1"
                                        : "video/x-h264,stream-format=avc";
    }

    auto ConfigureLowLatencyEncoderProperties(GstElement* Encoder, const Options& Config,
        const SenderChainPlan& Plan) noexcept
        -> void
    {
        if (!Encoder)
        {
            return;
        }
        if (HasProperty(Encoder, "low-latency"))
        {
            g_object_set(Encoder, "low-latency", TRUE, nullptr);
        }
        if (HasProperty(Encoder, "bframes"))
        {
            g_object_set(Encoder, "bframes", 0u, nullptr);
        }
        if (HasProperty(Encoder, "repeat-sequence-header"))
        {
            // 直连 NVENC 没有 h264parse 补 SPS/PPS。协商端口前的首帧会丢弃，后续 IDR 必须可独立解码。
            const bool Repeat = Config.Video.Codec != VideoCodec::H264 ||
                (Plan.Nvenc && Config.DirectLanKey.has_value());
            g_object_set(Encoder, "repeat-sequence-header", Repeat ? TRUE : FALSE, nullptr);
        }
        // AMF/QSV 低延迟矩阵统一无 B 帧、无 lookahead、单 slice、重复 SPS/PPS（仅在元素支持属性时写入）。
        if (HasProperty(Encoder, "usage"))
        {
            gst_util_set_object_arg(G_OBJECT(Encoder), "usage", "ultra-low-latency");
        }
        if (HasProperty(Encoder, "rc-lookahead"))
        {
            g_object_set(Encoder, "rc-lookahead", 0u, nullptr);
        }
        if (HasProperty(Encoder, "ref-frames"))
        {
            g_object_set(Encoder, "ref-frames", 1u, nullptr);
        }
        if (HasProperty(Encoder, "header-insertion-mode"))
        {
            gst_util_set_object_arg(G_OBJECT(Encoder), "header-insertion-mode", "idr");
        }
        if (HasProperty(Encoder, "slices"))
        {
            g_object_set(Encoder, "slices", 1u, nullptr);
        }
#ifdef _WIN32
        if (Plan.Nvenc && HasProperty(Encoder, "gop-size"))
        {
            // NVENC 通过直连或 RTCP 请求按需恢复关键帧。
            g_object_set(Encoder, "gop-size", -1, nullptr);
            return;
        }
#endif
        if (!Plan.Hardware)
        {
            g_object_set(Encoder, "gop-size", Config.Video.Fps, nullptr);
        }
        else if (HasProperty(Encoder, "gop-size"))
        {
            g_object_set(Encoder, "gop-size", static_cast<gint>(Config.Video.Fps), nullptr);
        }
    }

    auto BuildSenderChainPlan(const Options& Config, bool CanChangeFormat)
        -> SenderChainPlan
    {
        SenderChainPlan Plan{};
#ifdef _WIN32
        const bool Av1 = Config.Video.Codec == VideoCodec::Av1;
        const bool Hevc = Config.Video.Codec == VideoCodec::Hevc;
        const bool TrueColor = Config.Video.Chroma == VideoChroma::Yuv444;
        const bool Hdr = Config.Video.Color == VideoColor::Hdr10;
        Plan.Nvenc = Av1 || Hevc || Config.NvencH264 || TrueColor;
        Plan.Hardware = Plan.Nvenc || (!Config.Video.Software && HasFactory("mfh264enc"));
        Plan.NativeSource = !Config.TestPattern && (Config.CaptureHdr || Config.NativeWgc);
        Plan.BitrateInBps = !Plan.Hardware;

        std::string Source;
        if (Config.TestPattern)
        {
            Source = (Config.TestPixels ? std::string("d3d11testsrc name=capture is-live=true pattern=black ! "
                     "video/x-raw(memory:D3D11Memory),format=BGRA,width=") :
                     std::string("d3d11testsrc name=capture is-live=true pattern=ball ! "
                     "video/x-raw(memory:D3D11Memory),width=")) +
                std::to_string(Config.Video.MaxWidth) +
                ",height=" + std::to_string(Config.Video.MaxHeight);
            if (Config.TestPatternFps)
            {
                // Keep the synthetic source clock fixed when testing repeated frame-rate changes.
                Source += ",framerate=" + std::to_string(Config.TestPatternFps) +
                    "/1 ! videorate drop-only=true";
            }
            else if (!CanChangeFormat)
            {
                Source += ",framerate=" + std::to_string(Config.Video.Fps) + "/1";
            }
            Plan.Backend = "Test pattern";
        }
        else if (Plan.NativeSource)
        {
            // 单帧零积压直通（max-buffers=1 leaky）：始终编码采集器最新一帧，彻底消除拖拽时的队列滞留延迟。
            Source = "appsrc name=capture is-live=true do-timestamp=true format=time max-buffers=1 "
                     "max-bytes=0 leaky-type=downstream";
            Plan.Backend = Config.CaptureHdr
                ? (Hdr ? "WGC scRGB / HDR10" : "WGC scRGB / SDR tone mapping")
                : "WGC native";
        }
        else
        {
            // PC 主控端自带零延迟本机硬件指针，默认隐藏被控端画面中的重影光标；
            // 移动端触控板模式（SystemAssigned）或锁定游戏相对鼠标时按需开启被控光标。
            const bool ShowInitialCursor = Config.PeerPorts == LanPorts::SystemAssigned;
            Source = std::string("d3d11screencapturesrc name=capture show-cursor=") +
                (ShowInitialCursor ? "true" : "false");
            if (Config.Monitor != 0)
            {
                Source += " monitor-handle=" + std::to_string(Config.Monitor);
            }
            Source += " ! video/x-raw(memory:D3D11Memory),format=BGRA";
            if (!CanChangeFormat)
            {
                Source += ",framerate=" + std::to_string(Config.Video.Fps) + "/1";
            }
        }

        Plan.Chain =
            Source + " ! d3d11convert add-borders=false gamma-mode=none primaries-mode=none ! capsfilter name=video_format";
        if (Config.NativeWgc)
        {
            Plan.Chain += " caps-change-mode=delayed";
        }
        Plan.Chain += " caps=\"" + RawD3d11VideoCaps(Config.Video, Plan.Nvenc) +
            "\" ! queue max-size-buffers=1 max-size-bytes=0 max-size-time=0 leaky=downstream ! ";

        Plan.Factory = SelectSenderVideoFactory(Config.Video, Config.NvencH264, Plan.Hardware);
        const bool DirectVideo = Config.DirectLanKey.has_value();
        if (Plan.Nvenc)
        {
            const unsigned VbvKbits = ComputeNvencVbvKbits(
                Config.Video.Kbps, Config.Video.Fps, Config.PeerPorts == LanPorts::SystemAssigned);
            const unsigned PeakKbps = std::min(500000u, Config.Video.Kbps + Config.Video.Kbps / 4u);
            const bool HighClarityPath = Config.Ice.Route == MediaRoute::Lan || TrueColor;
            // 仅锁紧 qp-min、严禁设死 qp-max：
            // 实测 2560x1600@120fps 下任何偏低 qp-max 都会覆盖 VBR/VBV 导致高动态爆冲；
            // 启用 tune=low-latency、two-pass-quarter（<=650M px/s）、temporal-aq 与 QVBR const-quality，
            // 并保持 spatial-aq=false（实测桌面清晰度更高且 3D 负载更低）。
            const auto Tuning = ComputeNvencTuning(Config.Video, HighClarityPath);
            Plan.Chain += std::string(Plan.Factory) +
                " name=encoder preset=" + Tuning.Preset +
                " tune=" + Tuning.Tune +
                " multi-pass=" + Tuning.MultiPass +
                " rc-mode=vbr const-quality=" + std::to_string(Tuning.ConstQuality) +
                " qp-min-i=" + std::to_string(Tuning.QpMinI) +
                " qp-min-p=" + std::to_string(Tuning.QpMinP) +
                " spatial-aq=" + (Tuning.SpatialAq ? "true" : "false") +
                " temporal-aq=" + (Tuning.TemporalAq ? "true" : "false") +
                " strict-gop=" + (Tuning.StrictGop ? "true" : "false") +
                " zerolatency=true bframes=0 gop-size=-1" +
                (Av1 ? "" : " aud=false") +
                " bitrate=" + std::to_string(Config.Video.Kbps) +
                " max-bitrate=" + std::to_string(PeakKbps) +
                " vbv-buffer-size=" + std::to_string(VbvKbits);
            if (!DirectVideo)
            {
                Plan.Chain += " ! queue max-size-buffers=2 max-size-bytes=0 max-size-time=0";
            }
            if (DirectVideo)
            {
                if (Av1)
                {
                    Plan.Chain +=
                        " ! av1parse name=encoded ! video/x-av1,stream-format=obu-stream,alignment=tu";
                }
                else if (Hevc)
                {
                    // nvd3d11h265enc 已开启 repeat-sequence-header=true aud=false 并直接输出完整 byte-stream AU；
                    // 省去发送端 h265parse 解析前瞻，削减 1 帧编码出帧延迟。
                    Plan.Chain += std::string(" ! capsfilter name=encoded caps=\""
                                              "video/x-h265,alignment=au,stream-format=byte-stream,profile=") +
                        HevcProfileName(Config.Video) + "\"";
                }
                else
                {
                    Plan.Chain += std::string(" ! capsfilter name=encoded caps=\""
                                              "video/x-h264,alignment=au,stream-format=byte-stream") +
                        (TrueColor ? ",profile=high-4:4:4" : "") + "\"";
                }
                // drop=false 防止在 GOP 中间丢弃已编码 P 帧引发关键帧风暴；过载反压由上游 appsrc leaky 消化。
                Plan.Chain += " ! appsink name=direct_sink sync=false async=false max-buffers=2 drop=false";
            }
            else if (Av1)
            {
                Plan.Chain += " ! av1parse name=encoded ! video/x-av1,stream-format=obu-stream,alignment=tu ! "
                              "rtpav1pay name=pay pt=96 ! capsfilter "
                              "caps=\"application/x-rtp,media=video,encoding-name=AV1,payload=96,clock-rate=90000\"";
            }
            else if (Hevc)
            {
                Plan.Chain += std::string(" ! h265parse name=encoded config-interval=-1 ! "
                                          "video/x-h265,alignment=au,stream-format=byte-stream,profile=") +
                    HevcProfileName(Config.Video) +
                    " ! rtph265pay name=pay config-interval=-1 pt=96 mtu=1400 aggregate-mode=zero-latency "
                    "! capsfilter "
                    "caps=\"application/x-rtp,media=video,encoding-name=H265,payload=96,clock-rate=90000\"";
            }
            else if (TrueColor)
            {
                Plan.Chain += " ! h264parse name=encoded config-interval=-1 ! "
                              "video/x-h264,alignment=au,profile=high-4:4:4 "
                              "! rtph264pay name=pay config-interval=-1 pt=96 mtu=1400 aggregate-mode=zero-latency "
                              "! capsfilter "
                              "caps=\"application/x-rtp,media=video,encoding-name=H264,payload=96,clock-rate=90000\"";
            }
            else
            {
                Plan.Chain += H264RtpOutput;
            }
        }
        else
        {
            if (Plan.Hardware)
            {
                Plan.Chain += "mfh264enc name=encoder bitrate=" + std::to_string(Config.Video.Kbps);
            }
            else
            {
                Plan.Chain += "d3d11download ! videoconvert ! video/x-raw,format=I420 ! openh264enc "
                              "name=encoder complexity=low "
                              "rate-control=bitrate enable-frame-skip=true bitrate=" +
                    std::to_string(Config.Video.Kbps * 1000u);
            }
            if (DirectVideo)
            {
                Plan.Chain += " ! h264parse name=encoded config-interval=-1 ! "
                              "video/x-h264,alignment=au,stream-format=byte-stream ! "
                              "appsink name=direct_sink sync=false async=false max-buffers=2 drop=false";
            }
            else
            {
                Plan.Chain += H264RtpOutput;
            }
        }
#else
        (void)CanChangeFormat;
        Plan.Hardware = false;
        Plan.Nvenc = false;
        Plan.NativeSource = false;
        Plan.Factory = "openh264enc";
        Plan.BitrateInBps = true;
        Plan.Backend = "Test pattern";
        Plan.Chain = "videotestsrc name=capture is-live=true pattern=ball ! video/x-raw,format=I420" +
            SizeCaps(Config.Video) +
            " ! queue max-size-buffers=2 max-size-bytes=0 max-size-time=0 leaky=downstream "
            "! openh264enc name=encoder complexity=low rate-control=bitrate enable-frame-skip=true "
            "bitrate=" +
            std::to_string(Config.Video.Kbps * 1000u) + H264RtpOutput;
#endif
        return Plan;
    }

#ifdef _WIN32
    auto BuildAudioSenderChain()
        -> std::string
    {
        return "wasapi2src loopback=true low-latency=true continue-on-error=true ! "
               "queue max-size-buffers=0 max-size-bytes=0 max-size-time=120000000 leaky=downstream "
               "! audioconvert ! audioresample ! audio/x-raw,format=S16LE,rate=48000,channels=2 "
               "! opusenc name=audio_encoder bitrate=96000 ! rtpopuspay pt=111 ! capsfilter "
               "caps=\"application/x-rtp,media=audio,encoding-name=OPUS,clock-rate=48000,"
               "encoding-params=(string)2,payload=111\"";
    }

    auto BuildAudioReceiverChain()
        -> std::string
    {
        return "rtpopusdepay ! opusdec name=audio_decoder ! "
               "queue max-size-buffers=0 max-size-bytes=0 max-size-time=120000000 leaky=downstream "
               "! audioconvert ! audioresample ! wasapi2sink name=audio_output low-latency=true "
               "continue-on-error=true async=false";
    }
#endif

    auto CreatePlayoutDelayExtension() noexcept
        -> GstRTPHeaderExtension*
    {
        return GST_RTP_HEADER_EXTENSION(g_object_new(lr_playout_delay_ext_get_type(), nullptr));
    }

    auto AttachPlayoutDelayExtension(GstElement* VideoBin) noexcept
        -> void
    {
        if (const auto Pay = BinElement(VideoBin, "pay"))
        {
            if (const auto PlayoutDelay = Object(CreatePlayoutDelayExtension()))
            {
                gst_rtp_header_extension_set_id(PlayoutDelay.get(), 5);
                g_signal_emit_by_name(Pay.get(), "add-extension", PlayoutDelay.get());
            }
        }
    }

    auto ParsePipelineErrorMessage(GstMessage* Message, const Options& Config, GstElement* Sink)
        -> PipelineErrorInfo
    {
        PipelineErrorInfo Result{};
        GError* Parsed = nullptr;
        gchar* Debug = nullptr;
        gst_message_parse_error(Message, &Parsed, &Debug);
        const GStringPtr DebugOwner(Debug);

        Result.Av1OpenFailure = Config.Sending && Config.Video.Codec == VideoCodec::Av1 && Debug &&
            std::string_view(Debug).find("Failed to open session") != std::string_view::npos;
#ifdef _WIN32
        Result.PresentationFailure = !Config.Sending && Config.VideoWindow && Sink &&
            GST_MESSAGE_SRC(Message) == GST_OBJECT(Sink);
#else
        (void)Sink;
#endif
        if (Result.PresentationFailure)
        {
            Result.Message = "local video presentation failed [";
            Result.Message += G_OBJECT_TYPE_NAME(GST_MESSAGE_SRC(Message));
            if (Parsed)
            {
                Result.Message += ":";
                const auto* Domain = g_quark_to_string(Parsed->domain);
                Result.Message += Domain ? Domain : "unknown";
                Result.Message += ":" + std::to_string(Parsed->code);
            }
            Result.Message += "]";
        }
        else if (Config.Ice.TurnUri.empty())
        {
            Result.Message = std::string(GST_OBJECT_NAME(GST_MESSAGE_SRC(Message))) + ": " +
                (Parsed ? Parsed->message : "media pipeline error");
        }
        else
        {
            // Element type and numeric code identify the failing stage without logging relay URLs or credentials.
            const std::string_view ElementName = G_OBJECT_TYPE_NAME(GST_MESSAGE_SRC(Message));
            Result.Message = "TURN media pipeline error [" + std::string(ElementName) + ":" +
                std::to_string(Parsed ? Parsed->code : 0);
            if (ElementName.starts_with("GstNv") && Debug)
            {
                const std::string_view Details = Debug;
                constexpr std::array<std::pair<const char*, const char*>, 8> Stages{{
                    {"Failed to init encoder", "init"},
                    {"Failed to open session", "open"},
                    {"Failed to create internal pool", "pool"},
                    {"Failed to set output state", "output"},
                    {"Failed to lock bitstream", "bitstream"},
                    {"Failed to set format", "format"},
                    {"Failed to encode", "encode"},
                    {"Failed to find associated codec frame", "frame"},
                }};
                for (const auto& [Text, Stage] : Stages)
                {
                    if (Details.find(Text) != std::string_view::npos)
                    {
                        Result.Message += ":" + std::string(Stage);
                        break;
                    }
                }
                if (const auto Start = Details.find("NV_ENC_ERR_"); Start != std::string_view::npos)
                {
                    const auto Code = Details.substr(Start);
                    const auto End = Code.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789");
                    Result.Message += ":" + std::string(Code.substr(0, std::min(End, std::size_t{64})));
                }
            }
            Result.Message += "]";
        }
        g_clear_error(&Parsed);
        return Result;
    }

    auto DrainPipelineBus(GstElement* Pipeline, const Options& Config, GstElement* Sink,
        std::string& Device)
        -> void
    {
        const auto Bus = Object(gst_element_get_bus(Pipeline));
        while (auto* Message = gst_bus_pop(Bus.get()))
        {
            const MessagePtr MsgOwner(Message);
            const auto Type = GST_MESSAGE_TYPE(Message);
            if (Type == GST_MESSAGE_ERROR)
            {
                const auto Parsed = ParsePipelineErrorMessage(Message, Config, Sink);
                if (Parsed.Av1OpenFailure)
                {
                    throw Av1EncoderOpenError(Parsed.Message);
                }
                if (Parsed.PresentationFailure)
                {
                    throw VideoPresentationError(Parsed.Message);
                }
                throw std::runtime_error(Parsed.Message);
            }
            if (Type == GST_MESSAGE_EOS)
            {
                throw std::runtime_error("video source ended");
            }
            if (Type == GST_MESSAGE_LATENCY)
            {
                gst_bin_recalculate_latency(GST_BIN(Pipeline));
            }
            else if (Type == GST_MESSAGE_HAVE_CONTEXT)
            {
                GstContext* Context = nullptr;
                gst_message_parse_have_context(Message, &Context);
                if (Context)
                {
                    const auto* Props = gst_context_get_structure(Context);
                    if (const auto* Desc = gst_structure_get_string(Props, "description"))
                    {
                        Device = Desc;
                    }
                    gst_context_unref(Context);
                }
            }
        }
    }
} // namespace lr::media::detail

namespace lr::media
{
    auto Endpoint::EndpointState::ConfigureWebRtcTuning()
        -> void
    {
        const guint EffectiveLatencyMs = Options.Ice.Route == MediaRoute::Lan
            ? 5u
            : static_cast<guint>(std::clamp(Options.Video.JitterMs, 10u, 200u));
        JitterLatencyMs = EffectiveLatencyMs;
        g_object_set(Rtc, "bundle-policy", GST_WEBRTC_BUNDLE_POLICY_MAX_BUNDLE, "latency",
            EffectiveLatencyMs, nullptr);
        // 仅实时视频入口可省去额外的时钟等待，保留传输层节奏控制和接收端抖动缓冲。
        g_signal_connect(Rtc, "deep-element-added",
            G_CALLBACK(+[](GstBin* Root, GstBin* Parent, GstElement* Child, gpointer Data)
                {
                    auto& Self = *static_cast<EndpointState*>(Data);
                    auto* Factory = gst_element_get_factory(Child);
                    const char* Name = Factory
                        ? gst_plugin_feature_get_name(GST_PLUGIN_FEATURE(Factory))
                        : nullptr;
                    if (!Name)
                    {
                        return;
                    }
                    if (Root == Parent && g_str_equal(Name, "clocksync") &&
                        detail::SourcePacesVideo(Self.Options))
                    {
                        g_object_set(Child, "sync", FALSE, nullptr);
                    }
                    else if (g_str_equal(Name, "rtpjitterbuffer"))
                    {
                        {
                            std::scoped_lock Guard(Self.JitterMutex);
                            if (Self.JitterBuffer)
                            {
                                gst_object_unref(Self.JitterBuffer);
                            }
                            Self.JitterBuffer = static_cast<GstElement*>(gst_object_ref(Child));
                        }
                        if (Self.Options.Ice.Route == MediaRoute::Lan)
                        {
                            g_object_set(Child, "latency", 5u, "mode", 0, "drop-on-latency", FALSE,
                                "faststart-min-packets", 1u, "do-retransmission", TRUE,
                                "rtx-delay", 3, "rtx-min-delay", 1, "rtx-retry-timeout", 8,
                                "max-misorder-time", 40u, nullptr);
                        }
                        else
                        {
                            g_object_set(Child, "drop-on-latency", FALSE, "faststart-min-packets", 1u,
                                "do-retransmission", TRUE, "rtx-delay", 10, "rtx-retry-timeout", 25,
                                nullptr);
                        }
                    }
                    else if (g_str_equal(Name, "nicesink"))
                    {
                        g_object_set(Child, "sync", FALSE, "async", FALSE, "qos", FALSE,
                            "processing-deadline", static_cast<guint64>(0), nullptr);
                    }
                }),
            this);
    }

    auto Endpoint::EndpointState::ConfigureCongestionControl()
        -> void
    {
        if (!detail::HasFactory("rtpgccbwe"))
        {
            throw std::runtime_error("WebRTC congestion control plugin is unavailable");
        }
        const auto Header = detail::Object(gst_rtp_header_extension_create_from_uri(detail::TwccUri));
        if (!Header)
        {
            throw std::runtime_error("WebRTC transport feedback is unavailable");
        }
        gst_rtp_header_extension_set_id(Header.get(), 3);
        const auto Pay = detail::BinElement(Video, "pay");
        g_signal_emit_by_name(Pay.get(), "add-extension", Header.get());
        g_signal_connect(Rtc, "request-aux-sender",
            G_CALLBACK(+[](GstElement*, GstWebRTCDTLSTransport*, gpointer Data) -> GstElement*
                {
                    auto& Self = *static_cast<EndpointState*>(Data);
                    auto* Estimator = gst_element_factory_make("rtpgccbwe", nullptr);
                    if (!Estimator)
                    {
                        return nullptr;
                    }
                    g_object_set(Estimator, "min-bitrate", 500000u, "max-bitrate",
                        Self.Options.Video.NetworkKbps * 1000u, "estimated-bitrate",
                        Self.Options.Video.Kbps * 1250u, nullptr);
                    g_signal_connect(Estimator, "notify::estimated-bitrate",
                        G_CALLBACK(+[](GObject* Target, GParamSpec*, gpointer UserData)
                            {
                                guint Estimate = 0;
                                g_object_get(Target, "estimated-bitrate", &Estimate, nullptr);
                                static_cast<EndpointState*>(UserData)->AvailableBps = Estimate;
                            }),
                        &Self);
                    return Estimator;
                }),
            this);
    }
} // namespace lr::media
