#pragma once

/** @file
 * @brief 声明零 GStreamer 局域网极速直连引擎：USO 批处理 AEAD UDP、RS-FEC 帧收发、DXGI 硬件光标采集与 DirectFlip 低延迟呈现。
 */

#include <base/DirectTransport.hpp>
#include <base/Types.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace lr::media
{
    /** @brief 直连传输引擎统计快照。 */
    struct DirectLanStats
    {
        /** @brief 已发送 UDP 数据包总数。 */
        std::uint64_t PacketsSent = 0;
        /** @brief 经 Windows UDP 分段卸载（USO）合并发送的批次总数。 */
        std::uint64_t UsoBatchesSent = 0;
        /** @brief 经 Windows UDP 接收分段合并（URO）单次系统调用批收的批次总数。 */
        std::uint64_t UroBatchesReceived = 0;
        /** @brief 已接收并通过 AEAD 校验的 UDP 数据包总数。 */
        std::uint64_t PacketsReceived = 0;
        /** @brief 认证失败或被篡改丢弃的数据包总数。 */
        std::uint64_t AuthFailures = 0;
        /** @brief 已完整交付的视频帧数。 */
        std::uint64_t VideoFramesDelivered = 0;
        /** @brief 通过 RS-FEC 零重传成功恢复的视频帧数。 */
        std::uint64_t VideoFramesRecovered = 0;
        /** @brief 淘汰的未完整视频帧数。 */
        std::uint64_t VideoFramesDropped = 0;
        /** @brief 本端是否启用了内核 UDP 分段卸载（USO）。 */
        bool UsoEnabled = false;
        /** @brief 当前传输端内部 Arena 与批处理缓冲占用的总堆内存（字节）。 */
        std::size_t MemoryBytes = 0;
    };

    /** @brief 零 DTLS 握手、零稳态堆分配的 AEAD(AES-256-GCM) + USO 批处理直连 UDP 传输端点。 */
    class DirectLanTransport
    {
    public:
        /** @brief 32 字节会话对称密钥，由既有双向 TLS 握手派生。 */
        using SessionKey = std::array<std::uint8_t, 32>;

        /**
         * @brief 绑定本机 IPv4 端口并初始化 AES-256-GCM 与 USO 批处理上下文。
         * @param LocalIp 本地绑定地址（可为 127.0.0.1 或局域网地址）。
         * @param LocalPort 本地端口，传 0 由操作系统分配。
         * @param Key 32 字节共享会话密钥。
         * @param SenderDirection 区分双端 nonce 空间，避免重用同一 nonce。
         */
        DirectLanTransport(IPv4 LocalIp, std::uint16_t LocalPort, const SessionKey& Key,
            bool SenderDirection);

        ~DirectLanTransport();
        DirectLanTransport(const DirectLanTransport&) = delete;
        DirectLanTransport& operator=(const DirectLanTransport&) = delete;

        /** @brief 返回实际绑定的本地 UDP 端口。 */
        [[nodiscard]] auto LocalPort() const noexcept
            -> std::uint16_t;

        /** @brief 设定对端 IPv4 地址和端口。 */
        auto SetPeer(Address Peer) noexcept
            -> void;

        /**
         * @brief 将完整编码视频帧做帧级单次 AES-256-GCM 加密 + AVX2 RS-FEC + SipHash-1-3 分片认证并经 USO 批发送。
         * @param FrameId 单调递增帧号。
         * @param Payload 编码帧载荷。
         * @param Keyframe 是否为关键帧。
         * @param TimestampUs 发送时间戳（微秒）。
         * @param FecPercent 冗余百分比（默认 20%）。
         * @return 成功发送的分片数量。
         */
        [[nodiscard]] auto SendVideoFrame(std::uint32_t FrameId, std::span<const std::uint8_t> Payload,
            bool Keyframe, std::uint32_t TimestampUs, unsigned FecPercent = 20)
            -> std::size_t;

        /**
         * @brief 4K240 子帧切片流水线发送接口：单个水平切片编码完毕即刻发送，不等待整帧结束。
         * @param FrameId 视频帧号。
         * @param SliceIndex 当前切片序号（0..SliceCount-1）。
         * @param SliceCount 本帧切片总数（1..4）。
         * @param Payload 该切片的编码载荷。
         * @param Keyframe 是否为关键帧切片。
         * @param TimestampUs 发送时间戳（微秒）。
         * @param FecPercent 冗余百分比。
         * @return 成功发送的分片数量。
         */
        [[nodiscard]] auto SendVideoSlice(std::uint32_t FrameId, std::uint8_t SliceIndex,
            std::uint8_t SliceCount, std::span<const std::uint8_t> Payload, bool Keyframe,
            std::uint32_t TimestampUs, unsigned FecPercent = 15)
            -> std::size_t;

        /**
         * @brief 零分配视频帧接收热路径：将完整帧直接写入调用方复用的 Output 对象，稳态 0 次堆分配。
         * @param Output 复用的帧输出对象。
         * @param MaxPackets 单次最多读取的数据包数。
         * @return 成功集齐并交付一帧时返回真。
         */
        [[nodiscard]] auto PollVideoFrameInto(AssembledVideoFrame& Output, std::size_t MaxPackets = 256)
            -> bool;

        /** @brief 读取传输与 RS-FEC 统计计数。 */
        [[nodiscard]] auto ReadStats() const noexcept
            -> DirectLanStats;

        /** @brief 同时等待 UDP 套接字可读或外部 Win32 事件句柄触发（消除发送线程轮询睡眠延迟）。 */
        [[nodiscard]] auto WaitReadableOrEvent(void* WakeEvent, unsigned TimeoutMs) const noexcept
            -> bool;

        /** @brief 立即发送加密关键帧请求包（丢帧或解码器同步丢失时 <3ms 瞬时恢复 IDR）。 */
        [[nodiscard]] auto SendKeyframeRequest()
            -> bool;

        /** @brief 检查超时未集齐的接收分片槽位并发送选择性 NACK 请求（传 0 自动按 RTT 计算阈值）。 */
        [[nodiscard]] auto SendPendingNacks(std::uint64_t MinAgeUs = 0)
            -> std::size_t;

        /** @brief 发送亚毫秒级单调微秒时间戳 Ping 探测包。 */
        [[nodiscard]] auto SendPing(std::uint64_t TimestampUs)
            -> bool;

        /** @brief 接收端向发送端回传周期性 BBR 遥测反馈（实测 RTT 与窗口丢帧数）。 */
        struct FeedbackReport
        {
            std::uint32_t RttUs = 0;
            std::uint32_t DeltaDropped = 0;
            std::uint32_t RxKbps = 0;
        };

        [[nodiscard]] auto SendFeedback(const FeedbackReport& Report)
            -> bool;

        /** @brief 发送端消费最新一条接收端 BBR 遥测反馈。 */
        [[nodiscard]] auto ConsumeFeedback() noexcept
            -> std::optional<FeedbackReport>;

        /** @brief 发送端轮询控制包（自动回送 Pong 并记录对端 KeyframeRequest）。 */
        auto PollControl(std::size_t MaxPackets = 64)
            -> void;

        /** @brief 消费并清除待处理的关键帧请求标志。 */
        [[nodiscard]] auto ConsumeKeyframeRequest() noexcept
            -> bool;

        /** @brief 返回最新实测 UDP 往返延迟（毫秒），尚未测得时返回 -1.0。 */
        [[nodiscard]] auto LastRttMs() const noexcept
            -> double;

        /** @brief 返回已发送的总线缆字节数（用于精准实时码率统计）。 */
        [[nodiscard]] auto BytesSent() const noexcept
            -> std::uint64_t;

        /** @brief 返回已接收的总线缆字节数（用于精准实时码率统计）。 */
        [[nodiscard]] auto BytesReceived() const noexcept
            -> std::uint64_t;

    private:
        struct TransportState;
        std::unique_ptr<TransportState> State_;
    };

#ifdef _WIN32
    /**
     * @brief 为当前线程启用 Windows MMCSS "Games" 调度档与最高线程优先级，降低游戏满载抖动。
     * @return 成功提升至少一项优先级时返回真。
     */
    auto BoostGamingThreadPriority() noexcept
        -> bool;

    /** @brief RAII 1ms 高精度系统时钟域（消除 Windows 默认 15.6ms 睡眠与等待抖动）。 */
    class ScopedHighResTimer
    {
    public:
        ScopedHighResTimer() noexcept;
        ~ScopedHighResTimer() noexcept;
        ScopedHighResTimer(const ScopedHighResTimer&) = delete;
        ScopedHighResTimer& operator=(const ScopedHighResTimer&) = delete;

    private:
        bool Active_ = false;
    };
#endif
} // namespace lr::media
