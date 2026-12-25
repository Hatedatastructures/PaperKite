#pragma once

/** @file
 * @brief 端到端低延迟观测（LatencyLab）无锁环形记录器、CSV 导出与阶段预算统计。
 */

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace lr::media
{
    /** @brief 输入到显示全链路测量阶段（对齐 LatencyLab t0–t10 口径）。 */
    enum class LatencyStage : std::uint8_t
    {
        T0InputArrival = 0,
        T1InputDispatch = 1,
        T2HostCallback = 2,
        T3CaptureFrame = 3,
        T4EncodeIn = 4,
        T5EncodeOut = 5,
        T6PacketSend = 6,
        T7PacketRecv = 7,
        T8DecodeOut = 8,
        T9Present = 9,
        T10ExternalVisible = 10,
        Count = 11
    };

    /** @brief 返回阶段对应的 CSV 短标签名。 */
    [[nodiscard]] constexpr auto LatencyStageName(LatencyStage Stage) noexcept
        -> std::string_view
    {
        switch (Stage)
        {
        case LatencyStage::T0InputArrival:
            return "t0_input_arrival";
        case LatencyStage::T1InputDispatch:
            return "t1_input_dispatch";
        case LatencyStage::T2HostCallback:
            return "t2_host_callback";
        case LatencyStage::T3CaptureFrame:
            return "t3_capture_frame";
        case LatencyStage::T4EncodeIn:
            return "t4_encode_in";
        case LatencyStage::T5EncodeOut:
            return "t5_encode_out";
        case LatencyStage::T6PacketSend:
            return "t6_packet_send";
        case LatencyStage::T7PacketRecv:
            return "t7_packet_recv";
        case LatencyStage::T8DecodeOut:
            return "t8_decode_out";
        case LatencyStage::T9Present:
            return "t9_present";
        case LatencyStage::T10ExternalVisible:
            return "t10_external_visible";
        default:
            return "unknown";
        }
    }

    /** @brief 单条单调时钟采样记录（32 字节对齐）。 */
    struct LatencySample
    {
        std::uint64_t TraceId = 0;
        std::int64_t QpcTick = 0;
        std::uint32_t FrameId = 0;
        std::uint32_t Extra = 0;
        LatencyStage Stage = LatencyStage::T0InputArrival;
    };

    /** @brief 单个链路阶段的耗时分位数与预算核对结果。 */
    struct LatencyStageSummary
    {
        std::string Name;
        LatencyStage From = LatencyStage::T0InputArrival;
        LatencyStage To = LatencyStage::T1InputDispatch;
        std::size_t MatchedCount = 0;
        double P50Ms = 0.0;
        double P95Ms = 0.0;
        double P99Ms = 0.0;
        double MaxMs = 0.0;
        double BudgetMs = 0.0;
        bool WithinBudget = true;
    };

    /** @brief 读取跨平台单调高精度计数器刻度。 */
    [[nodiscard]] auto QueryLatencyTick() noexcept
        -> std::int64_t;

    /** @brief 返回单调高精度计数器每秒刻度数。 */
    [[nodiscard]] auto QueryLatencyFrequency() noexcept
        -> std::int64_t;

    /**
     * @brief 固定容量 32,768 槽的无锁环形延迟采样器。
     * @details 关闭时热路径仅做一次 relaxed 原子读，零堆分配、零互斥锁。
     */
    class LatencyRecorder
    {
    public:
        static constexpr std::size_t Capacity = 32768u;

        explicit LatencyRecorder(bool InitiallyEnabled = false) noexcept;

        /** @brief 开关采样记录。 */
        auto SetEnabled(bool Enabled) noexcept
            -> void;

        /** @brief 返回当前是否启用采样。 */
        [[nodiscard]] auto Enabled() const noexcept
            -> bool
        {
            return Enabled_.load(std::memory_order_relaxed);
        }

        /** @brief 清空已记录样本与写游标。 */
        auto Reset() noexcept
            -> void;

        /** @brief 生成单调递增的追踪 ID（0 保留为未指定）。 */
        [[nodiscard]] auto NextTraceId() noexcept
            -> std::uint64_t
        {
            return TraceSequence_.fetch_add(1, std::memory_order_relaxed) + 1;
        }

        /**
         * @brief 记录一条带当前单调时间戳的阶段样本。
         * @param Stage 采样阶段。
         * @param TraceId 关联同一输入或视频帧的追踪 ID。
         * @param FrameId 可选视频帧号。
         * @param Extra 可选附加字段（如字节数、显示 ID）。
         */
        auto Record(LatencyStage Stage, std::uint64_t TraceId, std::uint32_t FrameId = 0,
            std::uint32_t Extra = 0) noexcept
            -> void
        {
            if (!Enabled_.load(std::memory_order_relaxed))
            {
                return;
            }
            RecordAt(Stage, TraceId, QueryLatencyTick(), FrameId, Extra);
        }

        /** @brief 使用调用方提供的 QPC 刻度写入一条样本。 */
        auto RecordAt(LatencyStage Stage, std::uint64_t TraceId, std::int64_t QpcTick,
            std::uint32_t FrameId = 0, std::uint32_t Extra = 0) noexcept
            -> void;

        /** @brief 返回累计写入样本总数（可能超过 Capacity）。 */
        [[nodiscard]] auto TotalWritten() const noexcept
            -> std::uint64_t
        {
            return WriteCursor_.load(std::memory_order_acquire);
        }

        /** @brief 导出环形缓冲区内有效样本快照（按写入序排列）。 */
        [[nodiscard]] auto Snapshot() const
            -> std::vector<LatencySample>;

        /** @brief 导出 CSV 文件，包含表头与 QPC 频率。 */
        [[nodiscard]] auto ExportCsv(const std::filesystem::path& Path) const
            -> bool;

        /** @brief 按同一 TraceId 配对计算核心阶段分位数并与 L1.1 预算比较。 */
        [[nodiscard]] auto SummarizeStages() const
            -> std::vector<LatencyStageSummary>;

    private:
        std::atomic<bool> Enabled_{false};
        std::atomic<std::uint64_t> WriteCursor_{0};
        std::atomic<std::uint64_t> TraceSequence_{0};
        std::array<std::atomic<std::uint64_t>, Capacity> TraceIds_{};
        std::array<std::atomic<std::int64_t>, Capacity> Ticks_{};
        std::array<std::atomic<std::uint32_t>, Capacity> FrameIds_{};
        std::array<std::atomic<std::uint32_t>, Capacity> Extras_{};
        std::array<std::atomic<std::uint8_t>, Capacity> Stages_{};
    };

    /** @brief 获取进程全局 LatencyLab 记录器（环境变量 LR_LATENCY_LAB=1 时自动开启）。 */
    [[nodiscard]] auto LatencyLab() noexcept
        -> LatencyRecorder&;

    /** @brief 若设置了 LR_LATENCY_LAB_CSV 且已有样本，则将采样缓冲区导出到 CSV。 */
    [[nodiscard]] auto FlushLatencyLabCsvFromEnv() noexcept
        -> bool;

} // namespace lr::media
