#pragma once

/** @file
 * @brief 自动码率的公网起始预算与按接收画面活动调节码率目标的观看端预算。
 */

#include <base/Quality.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace lr::windows::runtime
{
    /** @brief 自动档的公网起始网络预算，单位千比特每秒。 */
    inline constexpr unsigned PublicAutoBudgetKbps = 50000;

    /** @brief 公网自动档的起始视频目标上限：公网预算留出 20% 传输余量（40 Mbps），实际流量由 QVBR + VFR 按画面复杂度自动压低。 */
    inline constexpr unsigned PublicAutoTargetKbps = PublicAutoBudgetKbps * 4 / 5;

    /** @brief 自动码率预算是否适用于该策略：仅自动预设且开启自动码率，手动档保持原样。 */
    [[nodiscard]] inline auto AutoBudgetEligible(const QualityPolicy& Policy) noexcept -> bool
    {
        return Policy.AdaptBitrate && Policy.Mode != QualityMode::Custom;
    }

    /**
     * @brief 把自动档的起始码率估算限制在公网预算内。
     * @param EstimateKbps 按像素量和刷新率估算的起始码率，单位千比特每秒。
     * @param Policy 本次画质策略。
     * @param LocalQualityPath 是否为局域网或同机中继等本地质量路径。
     * @return 公网自动预设最多返回 PublicAutoTargetKbps；其余情形原样返回，不改手动码率和用户网络上限。
     */
    [[nodiscard]] inline auto CapAutomaticStartKbps(unsigned EstimateKbps, const QualityPolicy& Policy,
        bool LocalQualityPath) noexcept -> unsigned
    {
        if (LocalQualityPath || !AutoBudgetEligible(Policy))
        {
            return EstimateKbps;
        }
        return std::min(EstimateKbps, PublicAutoTargetKbps);
    }

    /** @brief 一次自动码率预算观测，来自已有心跳统计，无新增协议字段。 */
    struct BudgetSample
    {
        /** @brief 发送端反馈的可用带宽估计，单位千比特每秒；零表示未知。 */
        unsigned AvailableKbps = 0;
        /** @brief 接收端最近连续活动帧率（media::Stats::ActiveFps）。 */
        double ActiveFps = 0.0;
        /** @brief 当前档位的目标帧率，用于把 ActiveFps 换算为活动比例。 */
        unsigned TargetFps = 0;
        /** @brief 发送端帧数和字节数都在增长；静止去重和无帧时为 false。 */
        bool SenderActive = false;
        /** @brief 本轮存在丢包或延迟压力（沿用现有自适应采样）。 */
        bool Pressure = false;
        /** @brief 估算排队时延（RTT - MinRtt，毫秒）；超过 50ms 立即触发降档避免队列膨胀。 */
        double QueueDelayMs = 0.0;
    };

    /** @brief 自动码率预算的一次变化。 */
    struct BudgetChange
    {
        /** @brief 新的视频码率目标，单位千比特每秒。 */
        unsigned Kbps = 0;
        /** @brief 是否由低活动档恢复到上一档。 */
        bool Restored = false;
    };

    /**
     * @brief 在自动画质预设下按画面活动和链路反馈调节自动码率目标的迟滞控制器。
     *
     * 档位只改码率，不改帧率或尺寸。连续低活动才逐级降低，连续活跃且带宽估计允许才逐级恢复；
     * 静止去重造成的无帧样本不参与计时。只由 BeginViewerAdaptation 在自动预设下创建。
     */
    class AdaptiveBudget
    {
    public:
        /** @brief 采样最小间隔。 */
        static constexpr auto SampleInterval = std::chrono::seconds{1};
        /** @brief 开始后的观察保护期，避免刚连接缺少样本就降档。 */
        static constexpr auto Warmup = std::chrono::seconds{10};
        /** @brief 连续低活动多久后降低一档码率上限。 */
        static constexpr auto QuietDelay = std::chrono::seconds{10};
        /** @brief 连续活跃多久后恢复码率上限；快速恢复避免切窗或滚动时产生模糊。 */
        static constexpr auto RestoreDelay = std::chrono::seconds{1};
        /** @brief 任一次码率改变后的最短冷却时间。 */
        static constexpr auto ChangeCooldown = std::chrono::seconds{1};
        /** @brief 活动比例不高于此值为低活动（避免高刷屏办公打字被误判）。 */
        static constexpr double QuietRatio = 0.08;
        /** @brief 活动比例不低于此值为活跃；与 QuietRatio 之间为窄迟滞区，消除大死区锁死。 */
        static constexpr double BusyRatio = 0.18;

        /**
         * @brief 按最高档码率构建预算档位。
         * @param FullKbps 当前自动档的完整视频目标，单位千比特每秒。
         * @param StartedAt 本档位开始时间，作为 Warmup 的起点。
         */
        explicit AdaptiveBudget(unsigned FullKbps, Clock::time_point StartedAt);

        /**
         * @brief 提交一次观测，达到迟滞边界时返回新的码率目标。
         * @param Observation 本次活动、带宽与压力观测。
         * @param Now 单调时钟的本次采样时刻。
         * @return 档位变化；保持原档或样本无效时为空。
         */
        [[nodiscard]] auto Sample(const BudgetSample& Observation, Clock::time_point Now)
            -> std::optional<BudgetChange>;

        /**
         * @brief 现有自适应降档改变帧率或尺寸后，用新档位完整码率重建预算基准。
         * @param FullKbps 新档位的完整视频目标，单位千比特每秒。
         * @param Now 本次采样时刻。
         */
        auto Rebase(unsigned FullKbps, Clock::time_point Now) -> void;

        /** @brief 当前预算目标码率，单位千比特每秒。 */
        [[nodiscard]] auto TargetKbps() const noexcept -> unsigned;
        /** @brief 本档位满额基准码率，单位千比特每秒。 */
        [[nodiscard]] auto FullKbps() const noexcept -> unsigned;
        /** @brief 当前档位下标，零为满预算。 */
        [[nodiscard]] auto Level() const noexcept -> std::size_t;
        /** @brief 预算档位数量；仅一档时 Sample 始终返回空。 */
        [[nodiscard]] auto LevelCount() const noexcept -> std::size_t;

    private:
        static auto BuildLevels(unsigned FullKbps) -> std::vector<unsigned>;

        std::vector<unsigned> Levels_;
        std::size_t Level_ = 0;
        Clock::time_point StartedAt_{};
        std::optional<Clock::time_point> LastSample_;
        std::optional<Clock::time_point> LastChange_;
        std::optional<Clock::time_point> QuietSince_;
        std::optional<Clock::time_point> ActiveSince_;
    };

    inline auto AdaptiveBudget::BuildLevels(unsigned FullKbps) -> std::vector<unsigned>
    {
        // 省流主要由 QVBR 目标质量与按需变帧率承担；空闲峰值上限仅温和收敛至 65%，
        // 绝不再砍至 25%（3~6 Mbps）导致切窗/滚动首帧糊成一团。
        std::vector<unsigned> Levels;
        const auto Add = [&Levels](unsigned Value)
        {
            const auto Clamped = std::max(Value, 500u);
            if (Levels.empty() || Levels.back() > Clamped)
            {
                Levels.push_back(Clamped);
            }
        };
        Add(FullKbps);
        Add(FullKbps * 4 / 5);
        Add(FullKbps * 13 / 20);
        return Levels;
    }

    inline AdaptiveBudget::AdaptiveBudget(unsigned FullKbps, Clock::time_point StartedAt)
        : Levels_(BuildLevels(FullKbps)), StartedAt_(StartedAt)
    {
    }

    inline auto AdaptiveBudget::TargetKbps() const noexcept -> unsigned
    {
        return Levels_[Level_];
    }

    inline auto AdaptiveBudget::FullKbps() const noexcept -> unsigned
    {
        return Levels_.front();
    }

    inline auto AdaptiveBudget::Level() const noexcept -> std::size_t
    {
        return Level_;
    }

    inline auto AdaptiveBudget::LevelCount() const noexcept -> std::size_t
    {
        return Levels_.size();
    }

    inline auto AdaptiveBudget::Sample(const BudgetSample& Observation, Clock::time_point Now)
        -> std::optional<BudgetChange>
    {
        if (Now < StartedAt_ || (LastSample_ && Now - *LastSample_ < SampleInterval))
        {
            return {};
        }
        // 后台、文件传输或恢复连接期间会暂停采样，间隔不能算作连续低活动或连续活跃。
        if (LastSample_ && Now - *LastSample_ > SampleInterval * 3)
        {
            QuietSince_.reset();
            ActiveSince_.reset();
        }
        LastSample_ = Now;
        if (Now - StartedAt_ < Warmup)
        {
            return {};
        }
        if (!Observation.SenderActive || !Observation.TargetFps)
        {
            QuietSince_.reset();
            ActiveSince_.reset();
            return {};
        }
        const auto Ratio = Observation.ActiveFps / Observation.TargetFps;
        const bool QueueSpike = Observation.QueueDelayMs > 50.0;
        const bool Quiet = !Observation.Pressure && Ratio <= QuietRatio;
        const bool Busy = !Observation.Pressure && !QueueSpike && Ratio >= BusyRatio;
        if (QueueSpike)
        {
            QuietSince_.reset();
            ActiveSince_.reset();
            if (Level_ + 1 < Levels_.size() &&
                (!LastChange_ || Now - *LastChange_ >= ChangeCooldown))
            {
                ++Level_;
                LastChange_ = Now;
                return BudgetChange{Levels_[Level_], false};
            }
            return {};
        }
        if (Quiet)
        {
            ActiveSince_.reset();
            if (!QuietSince_)
            {
                QuietSince_ = Now;
            }
        }
        else if (Busy)
        {
            QuietSince_.reset();
            if (!ActiveSince_)
            {
                ActiveSince_ = Now;
            }
        }
        else
        {
            QuietSince_.reset();
            ActiveSince_.reset();
            return {};
        }
        if (LastChange_ && Now - *LastChange_ < ChangeCooldown)
        {
            return {};
        }
        if (Quiet && Level_ + 1 < Levels_.size() && Now - *QuietSince_ >= QuietDelay)
        {
            ++Level_;
            QuietSince_.reset();
            LastChange_ = Now;
            return BudgetChange{Levels_[Level_], false};
        }
        if (Busy && Level_ > 0 && Now - *ActiveSince_ >= RestoreDelay)
        {
            const auto Available = std::uint64_t{Observation.AvailableKbps};
            // 活跃时优先一步回到满档；若已知带宽估计偏紧则选择能容纳的最高档。
            std::size_t TargetLevel = Level_;
            for (std::size_t Candidate = 0; Candidate < Level_; ++Candidate)
            {
                if (!Available || Available * 4 >= std::uint64_t{Levels_[Candidate]} * 5)
                {
                    TargetLevel = Candidate;
                    break;
                }
            }
            if (TargetLevel == Level_)
            {
                return {};
            }
            Level_ = TargetLevel;
            ActiveSince_.reset();
            LastChange_ = Now;
            return BudgetChange{Levels_[Level_], true};
        }
        return {};
    }

    inline auto AdaptiveBudget::Rebase(unsigned FullKbps, Clock::time_point Now) -> void
    {
        Levels_ = BuildLevels(FullKbps);
        Level_ = 0;
        LastSample_ = Now;
        LastChange_ = Now;
        QuietSince_.reset();
        ActiveSince_.reset();
    }
} // namespace lr::windows::runtime
