#pragma once

/** @file
 * @brief 编码器参数控制、NVENC 码率安全切换、VBV 估算、强制关键帧事件与编解码管道描述辅助（模块内部使用）。
 */

#include <media/Endpoint.hpp>
#include <media/detail/GstHelpers.hpp>

#include <gst/rtp/gstrtphdrext.h>

#include <cstdint>
#include <optional>
#include <string>

namespace lr::media::detail
{
#ifdef _WIN32
    /** @brief 仅提前准备标准色度 SDR 硬件解码。自动色彩、HDR、真彩和软件路径保持按需选择。 */
    [[nodiscard]] constexpr auto CanPrepareDevice(const VideoConfig& Video) noexcept -> bool
    {
        return !Video.Software && Video.Chroma == VideoChroma::Yuv420 && Video.Color == VideoColor::Sdr;
    }
#endif

    /** @brief 局域网实时采集已控制出帧节奏。带音轨时保留 WebRTC 的同步时钟。 */
    [[nodiscard]] inline auto SourcePacesVideo(const Options& Config) noexcept
        -> bool
    {
        return Config.Sending && Config.Ice.Route == MediaRoute::Lan &&
            !Config.Audio && !Config.DirectLanKey;
    }

    /** @brief 发送端视频管道描述构建结果。 */
    struct SenderChainPlan
    {
        /** @brief GStreamer Bin 描述文本。 */
        std::string Chain;
        /** @brief 采集侧后端显示名。 */
        std::string Backend;
        /** @brief 选中的编码器工厂名。 */
        const char* Factory = "openh264enc";
        /** @brief 是否启用硬件编码。 */
        bool Hardware = false;
        /** @brief 是否启用 NVENC 编码。 */
        bool Nvenc = false;
        /** @brief 是否启用原生 WGC/DXGI 采集。 */
        bool NativeSource = false;
        /** @brief 编码器 bitrate 属性是否以 bps 为单位。 */
        bool BitrateInBps = false;
    };

#ifdef _WIN32
    /** @brief Windows 接收端视频管道描述构建结果。 */
    struct ReceiverChainPlan
    {
        /** @brief GStreamer Bin 描述文本。 */
        std::string Chain;
        /** @brief 选中的解码器工厂名。 */
        const char* Factory = "openh264dec";
        /** @brief 是否走 DirectLan 直连视频通道。 */
        bool DirectVideo = false;
        /** @brief 是否启用原生零队列 DXGI Flip-Discard 呈现器（替代 d3d11videosink）。 */
        bool NativePresenter = false;
        /** @brief 接收端 Caps 宽度上限（0 表示未设限制）。 */
        unsigned ReceiveWidthLimit = 0;
        /** @brief 接收端 Caps 高度上限（0 表示未设限制）。 */
        unsigned ReceiveHeightLimit = 0;
    };
#endif

    /** @brief 解析 GStreamer ERROR 消息得到的分类结果。 */
    struct PipelineErrorInfo
    {
        /** @brief 供上层抛出的格式化错误信息。 */
        std::string Message;
        /** @brief 是否为 AV1 编码器会话打开失败。 */
        bool Av1OpenFailure = false;
        /** @brief 是否为本地视频呈现失败。 */
        bool PresentationFailure = false;
    };

    /**
     * @brief 按顺序安全更新编码器码率（升码先改 max-bitrate，降码先改 bitrate），避免 NVENC 会话重建。
     * @param Encoder 目标编码器元素。
     * @param NextKbps 目标码率（kbps）。
     * @param CurrentKbps 当前已生效码率（kbps）。
     * @param BitrateInBps 为真时将 kbps 换算为 bps 下发。
     * @return 实际更新属性后返回真。
     */
    [[nodiscard]] auto ApplyEncoderBitrate(GstElement* Encoder, unsigned NextKbps,
        unsigned CurrentKbps, bool BitrateInBps) noexcept
        -> bool;

    /** @brief 计算 NVENC 低延迟弹性 VBV 缓冲大小（单位 kbits）。 */
    [[nodiscard]] auto ComputeNvencVbvKbits(unsigned BitrateKbps, unsigned Fps,
        bool MobileLowLatency) noexcept
        -> unsigned;

    /** @brief 按分辨率、帧率、码率与编解码器计算的 NVENC 低延迟高清晰参数组合。 */
    struct NvencTuning
    {
        const char* Preset = "p3";
        const char* Tune = "low-latency";
        const char* MultiPass = "two-pass-quarter";
        unsigned ConstQuality = 0;
        bool TemporalAq = true;
        bool SpatialAq = false;
        bool StrictGop = false;
        unsigned QpMinI = 12;
        unsigned QpMinP = 14;
    };

    /** @brief 计算 NVENC 预设、两遍分析、QVBR 目标质量与时间自适应量化参数。 */
    [[nodiscard]] auto ComputeNvencTuning(const VideoConfig& Video, bool HighClarityPath) noexcept
        -> NvencTuning;

    /**
     * @brief 计算自适应低延迟抖动缓冲目标（毫秒）。
     * @param CurrentMs 当前抖动缓冲毫秒数。
     * @param IsLan 是否为局域网路径。
     * @param DeltaLost 本窗口新增丢包数。
     * @param JitterMs 测得抖动（毫秒）。
     * @param CleanStreak 连续干净窗口计数（原地更新）。
     * @return 调整后的目标毫秒数。
     */
    [[nodiscard]] auto ComputeAdaptiveJitterMs(unsigned CurrentMs, bool IsLan,
        std::uint64_t DeltaLost, double JitterMs, unsigned& CleanStreak) noexcept
        -> unsigned;

    /**
     * @brief 读取编解码器的 adapter-luid 属性，用于确认 D3D11 设备位于同一适配器。
     * @param Codec 编码器或解码器元素。
     * @return 非零 LUID 时返回值，否则返回空值。
     */
    [[nodiscard]] auto QueryAdapterLuid(GstElement* Codec) noexcept
        -> std::optional<std::int64_t>;

    /**
     * @brief 通过解码器 sink pad 向上游推送 Force-Key-Unit 事件（触发 RTCP PLI）。
     * @param Decoder 解码器元素。
     * @param Count 事件计数序号。
     * @return 成功推送返回真。
     */
    auto PushUpstreamForceKeyUnit(GstElement* Decoder, unsigned Count = 0) noexcept
        -> bool;

    /**
     * @brief 向编码器 src pad 发送上游 Force-Key-Unit 事件，请求立即输出 IDR。
     * @param Encoder 编码器元素。
     * @param Count 事件计数序号。
     * @return 成功发送返回真。
     */
    auto SendUpstreamForceKeyUnit(GstElement* Encoder, unsigned Count = 0) noexcept
        -> bool;

    /**
     * @brief 向编码器 sink pad 发送下游 Force-Key-Unit 事件，请求立即输出 IDR。
     * @param Encoder 编码器元素。
     * @param Count 事件计数序号。
     * @return 成功发送返回真。
     */
    auto SendDownstreamForceKeyUnit(GstElement* Encoder, unsigned Count = 0) noexcept
        -> bool;

    /** @brief 生成视频宽高、帧率与像素宽高比 Caps 片段。 */
    [[nodiscard]] auto SizeCaps(const VideoConfig& Config)
        -> std::string;

    /**
     * @brief 生成 Windows D3D11 原始视频纹理 Caps 描述。
     * @param Config 当前视频编码配置。
     * @param FullRange 为真且 SDR 时输出全范围 BT.709 (0-255)，保留桌面抗锯齿字体完整灰阶。
     * @return Caps 描述字符串。
     */
    [[nodiscard]] auto RawD3d11VideoCaps(const VideoConfig& Config, bool FullRange = false)
        -> std::string;

    /** @brief 返回指定视频编码对应的 GStreamer MIME 类型。 */
    [[nodiscard]] auto CodecMediaMime(VideoCodec Codec) noexcept
        -> const char*;

    /** @brief 返回指定视频编码对应的解析器元素名。 */
    [[nodiscard]] auto CodecParserName(VideoCodec Codec) noexcept
        -> const char*;

    /** @brief 返回指定视频编码对应的展示标签名。 */
    [[nodiscard]] auto CodecTagName(VideoCodec Codec) noexcept
        -> const char*;

    /** @brief 返回指定视频配置对应的 HEVC profile 名称。 */
    [[nodiscard]] auto HevcProfileName(const VideoConfig& Config) noexcept
        -> const char*;

    /** @brief 返回 DirectLan 原始码流 appsrc Caps 描述。 */
    [[nodiscard]] auto DirectStreamCaps(VideoCodec Codec) noexcept
        -> const char*;

    /** @brief 返回本地 MP4 录屏封装 capsfilter 描述。 */
    [[nodiscard]] auto RecordingOutputCaps(VideoCodec Codec) noexcept
        -> const char*;

    /**
     * @brief 统一设置编码器的低延迟属性（low-latency、bframes、repeat-sequence-header、gop-size）。
     * @param Encoder 编码器元素。
     * @param Config 发送配置，包含视频编码和直连模式。
     * @param Plan 实际选中的编码器方案。
     */
    auto ConfigureLowLatencyEncoderProperties(GstElement* Encoder, const Options& Config,
        const SenderChainPlan& Plan) noexcept
        -> void;

    /**
     * @brief 构建发送端视频编码管道方案。
     * @param Config 端点选项。
     * @param CanChangeFormat 是否允许动态切分辨率与帧率。
     * @return 完整的发送端构建方案。
     */
    [[nodiscard]] auto BuildSenderChainPlan(const Options& Config, bool CanChangeFormat)
        -> SenderChainPlan;

#ifdef _WIN32
    /**
     * @brief 构建 Windows 接收端视频解码与渲染管道方案。
     * @param Config 端点选项。
     * @return 完整的接收端构建方案。
     */
    [[nodiscard]] auto BuildReceiverChainPlan(const Options& Config)
        -> ReceiverChainPlan;
#else
    /**
     * @brief 构建 Linux 接收端视频解码管道描述。
     * @param Config 端点选项。
     * @param HasRenderSink 是否已提供外部 GTK 渲染元素。
     * @return GStreamer Bin 描述文本。
     */
    [[nodiscard]] auto BuildLinuxReceiveChain(const Options& Config, bool HasRenderSink)
        -> std::string;
#endif

    /** @brief 创建 WebRTC playout-delay(0,0) RTP 头扩展实例。 */
    [[nodiscard]] auto CreatePlayoutDelayExtension() noexcept
        -> GstRTPHeaderExtension*;

    /** @brief 在发送视频 Bin 的 RTP payloader 上挂载 playout-delay(0,0) 头扩展。 */
    auto AttachPlayoutDelayExtension(GstElement* VideoBin) noexcept
        -> void;

    /**
     * @brief 解析 GStreamer 总线 ERROR 消息，识别 AV1 会话失败、呈现失败及 NVENC 阶段码。
     * @param Message 总线上的 GST_MESSAGE_ERROR 消息。
     * @param Config 当前端点选项。
     * @param Sink 当前渲染 Sink 元素（可为空）。
     * @return 分类后的错误描述。
     */
    [[nodiscard]] auto ParsePipelineErrorMessage(GstMessage* Message, const Options& Config,
        GstElement* Sink)
        -> PipelineErrorInfo;

    /** @brief 排空媒体管线总线消息，遇错误或 EOS 抛出对应异常，并同步硬件设备描述。 */
    auto DrainPipelineBus(GstElement* Pipeline, const Options& Config, GstElement* Sink,
        std::string& Device)
        -> void;

    /** @brief 校验端点启动所需的 GStreamer 编解码与 WebRTC 插件能力，缺失时抛出异常。 */
    auto ValidateEndpointCapabilities(const Options& Config)
        -> void;

#ifdef _WIN32
    /** @brief 构建 Windows 发送端系统音频回环编码管道描述。 */
    [[nodiscard]] auto BuildAudioSenderChain()
        -> std::string;

    /** @brief 构建 Windows 接收端系统音频解码播放管道描述。 */
    [[nodiscard]] auto BuildAudioReceiverChain()
        -> std::string;

    /** @brief 为 Windows 发送端选择视频编码器工厂名。 */
    [[nodiscard]] auto SelectSenderVideoFactory(const VideoConfig& Video, bool NvencH264,
        bool Hardware) noexcept
        -> const char*;

    /** @brief 为 Windows 接收端选择视频解码器工厂名。 */
    [[nodiscard]] auto SelectReceiverVideoFactory(const VideoConfig& Video) noexcept
        -> const char*;
#else
    /** @brief 在 Linux 接收视频 Bin 内解析实际生效的解码器长名称。 */
    [[nodiscard]] auto ResolveLinuxDecoderName(GstElement* VideoBin)
        -> std::string;

    /** @brief 在 Linux 管线进入 READY 后从外部 GTK Sink 查找底层 GstBaseSink 并禁用同步。 */
    [[nodiscard]] auto AttachLinuxBaseSink(void* VideoWindow) noexcept
        -> GstElement*;

    /** @brief 在 Linux 端点析构时将调用方持有的 GTK 渲染 Sink 从接收 Bin 拆离。 */
    auto DetachLinuxRenderSink(const Options& Config, GstElement* VideoBin) noexcept
        -> void;
#endif
} // namespace lr::media::detail
