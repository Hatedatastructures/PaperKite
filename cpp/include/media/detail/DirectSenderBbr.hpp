#pragma once

#include <media/DirectLan.hpp>

#include <algorithm>
#include <chrono>
#include <optional>

namespace lr::media::detail
{
    /** @brief 发送端 DirectLan BBR 反馈调码状态（含高负载瓶颈学习、随机丢包防误杀与满码模式锁定）。 */
    struct DirectSenderBbr
    {
        double MinRttMs = 999.0;
        Clock::time_point MinRttSince = Clock::now();
        Clock::time_point LastCongestion{};
        unsigned LastDesiredKbps = 0;
        unsigned BbrKbps = 0;
        unsigned BottleneckKbps = 0;
        Clock::time_point LastBbrChange{};
        unsigned CleanWindows = 0;
        unsigned ProbeWindows = 0;
        unsigned InflateWindows = 0;

        explicit DirectSenderBbr(unsigned InitialDesiredKbps) noexcept
            : LastDesiredKbps(std::clamp(InitialDesiredKbps, 500u, 500000u)),
              BbrKbps(LastDesiredKbps)
        {
        }

        /** @brief 消费一条接收端反馈并按需返回新目标码率（kbps）。 */
        [[nodiscard]] auto OnFeedback(const DirectLanTransport::FeedbackReport& Feedback,
            unsigned DesiredKbps, unsigned CurrentTargetKbps, Clock::time_point NowCtrl,
            bool ConstantBitrate = false) noexcept
            -> std::optional<unsigned>
        {
            const unsigned MaxTarget = std::clamp(DesiredKbps, 500u, 500000u);
            if (MaxTarget != LastDesiredKbps)
            {
                LastDesiredKbps = MaxTarget;
                BottleneckKbps = 0;
                CleanWindows = 0;
                ProbeWindows = 0;
                InflateWindows = 0;
                BbrKbps = MaxTarget;
                LastBbrChange = NowCtrl;
            }
            // 低码率会话仍可在拥塞时退让，恢复上限始终是本次协商值。
            const bool LowRate = MaxTarget < 5000u;
            const unsigned FloorKbps = LowRate ? 500u : std::min(12000u, MaxTarget);
            const unsigned CleanDropFloor = LowRate ? FloorKbps : std::min(MaxTarget, 25000u);
            BbrKbps = std::min(BbrKbps, MaxTarget);
            const double RttMs = static_cast<double>(Feedback.RttUs) / 1000.0;
            // 15 秒滑动重置 MinRttMs，防止早期极低 RTT 样本导致无线路由轻度漂移后永久误判拥塞。
            if (NowCtrl - MinRttSince >= std::chrono::seconds(15) && RttMs > 0.05)
            {
                MinRttMs = RttMs;
                MinRttSince = NowCtrl;
            }
            else if (RttMs > 0.05 && RttMs < MinRttMs)
            {
                MinRttMs = RttMs;
                MinRttSince = NowCtrl;
            }

            const auto TryApply = [&](unsigned Candidate, bool Urgent) -> std::optional<unsigned>
            {
                if (Candidate == CurrentTargetKbps)
                {
                    return std::nullopt;
                }
                const unsigned Diff = Candidate > CurrentTargetKbps
                    ? (Candidate - CurrentTargetKbps)
                    : (CurrentTargetKbps - Candidate);
                // 正常升码保持 >=5% 滞回与 600ms 冷却避免频繁重配 NVENC；真实拥塞立即降码止血。
                const bool Significant = CurrentTargetKbps == 0 || Diff * 20u >= CurrentTargetKbps;
                const bool Cooled = Urgent || LastBbrChange == Clock::time_point{} ||
                    NowCtrl - LastBbrChange >= std::chrono::milliseconds(600);
                if (Significant && Cooled)
                {
                    LastBbrChange = NowCtrl;
                    return Candidate;
                }
                return std::nullopt;
            };

            const auto UpdateBottleneck = [&](unsigned SampleKbps, unsigned Pct) noexcept
            {
                // 仅在真正中高吞吐拥塞（>=18 Mbps）时学习链路瓶颈，兼顾 Tailscale/公网与无线局域网，
                // 严禁把低负载偶发丢包误当成物理上限锁死糊画。
                if (SampleKbps < 18000u)
                {
                    return;
                }
                const unsigned SafeSample = std::max(CleanDropFloor, (SampleKbps * Pct) / 100u);
                if (BottleneckKbps == 0)
                {
                    BottleneckKbps = SafeSample;
                }
                else
                {
                    BottleneckKbps = std::min(BottleneckKbps, (BottleneckKbps + SafeSample) / 2u);
                }
            };

            // 兼容局域网 (<5ms) 与 Tailscale/公网直连 (15~200ms) RTT 尺度，避免公网直连超过 100ms 漏判拥塞。
            const double InflateLimit = std::max(MinRttMs + 10.0, MinRttMs * 2.5);
            const double CleanLimit = std::max(MinRttMs + 4.0, MinRttMs * 1.75);
            const bool ValidRtt = MinRttMs < 250.0;
            if (Feedback.DeltaDropped > 0)
            {
                CleanWindows = 0;
                ProbeWindows = 0;
                InflateWindows = 0;
                const bool RealCongestion =
                    (RttMs > InflateLimit && ValidRtt) || Feedback.RxKbps >= 18000u;
                if (RealCongestion)
                {
                    LastCongestion = NowCtrl;
                    UpdateBottleneck(Feedback.RxKbps, 92u);
                    unsigned Anchor = BbrKbps;
                    if (BottleneckKbps >= FloorKbps)
                    {
                        Anchor = std::min(Anchor, BottleneckKbps);
                    }
                    else if (Feedback.RxKbps >= CleanDropFloor)
                    {
                        Anchor = std::min(Anchor, Feedback.RxKbps);
                    }
                    BbrKbps = std::max(FloorKbps, (Anchor * 85u) / 100u);
                    return TryApply(BbrKbps, true);
                }
                if (ConstantBitrate)
                {
                    return std::nullopt;
                }
                // 低流量且 RTT 干净的偶发无线/公网丢包：仅温和回撤 5%，绝不误杀画质。
                BbrKbps = std::max(CleanDropFloor, (BbrKbps * 95u) / 100u);
                return TryApply(BbrKbps, false);
            }
            if (RttMs > InflateLimit && ValidRtt)
            {
                CleanWindows = 0;
                ProbeWindows = 0;
                if (++InflateWindows >= 2)
                {
                    InflateWindows = 0;
                    LastCongestion = NowCtrl;
                    UpdateBottleneck(Feedback.RxKbps, 94u);
                    unsigned Anchor = BbrKbps;
                    if (BottleneckKbps >= FloorKbps)
                    {
                        Anchor = std::min(Anchor, BottleneckKbps);
                    }
                    BbrKbps = std::max(FloorKbps, (Anchor * 88u) / 100u);
                    return TryApply(BbrKbps, true);
                }
                return std::nullopt;
            }
            if (RttMs <= CleanLimit || !ValidRtt)
            {
                InflateWindows = 0;
                // 持续 15 秒无任何丢包与 RTT 膨胀时，逐步释放陈旧的瞬态瓶颈记忆，防止一次抖动永久锁糊。
                if (BottleneckKbps > 0 && LastCongestion != Clock::time_point{} &&
                    NowCtrl - LastCongestion >= std::chrono::seconds(15))
                {
                    BottleneckKbps = 0;
                }
                const unsigned SoftCap =
                    BottleneckKbps >= FloorKbps ? std::min(MaxTarget, BottleneckKbps) : MaxTarget;
                // VFR + QVBR 办公场景下实际发送常在 1.5~5 Mbps，降低恢复门槛，避免偶发降码后永久卡死。
                const bool ActiveTraffic =
                    ConstantBitrate || Feedback.RxKbps >= (LowRate ? std::max(250u, MaxTarget / 6u) : 1500u);
                const bool Saturated = Feedback.RxKbps >= std::max(FloorKbps, (BbrKbps * 50u) / 100u);
                if (!ActiveTraffic || BbrKbps >= MaxTarget)
                {
                    CleanWindows = 0;
                    ProbeWindows = 0;
                    return std::nullopt;
                }
                ++CleanWindows;
                if (BbrKbps < SoftCap && CleanWindows >= 2)
                {
                    const unsigned Candidate =
                        std::min(SoftCap, (BbrKbps * 115u) / 100u + (LowRate ? 150u : 4000u));
                    if (const auto Applied = TryApply(Candidate, false))
                    {
                        CleanWindows = 0;
                        BbrKbps = *Applied;
                        return Applied;
                    }
                    return std::nullopt;
                }
                if (Saturated && BottleneckKbps >= FloorKbps && SoftCap < MaxTarget)
                {
                    // 已锁定链路瓶颈时在持续 2 秒满载零丢包后温和试探 +8%，更快走出瞬态波动。
                    if (++ProbeWindows >= 10)
                    {
                        const unsigned Candidate =
                            std::min(MaxTarget, (BottleneckKbps * 108u) / 100u + 2000u);
                        if (const auto Applied = TryApply(Candidate, false))
                        {
                            ProbeWindows = 0;
                            BottleneckKbps = *Applied;
                            BbrKbps = *Applied;
                            return Applied;
                        }
                    }
                }
                return std::nullopt;
            }
            InflateWindows = 0;
            return std::nullopt;
        }
    };

    /** @brief DirectLan 动态 RS-FEC 冗余策略（按反馈丢包率平滑切换 0/1-3/3-8/>8% 四档）。 */
    struct DirectFecPolicy
    {
        double SmoothedLossRatio = 0.0;
        std::uint64_t WindowFrames = 0;
        std::uint64_t WindowDrops = 0;

        /** @brief 更新窗口丢包估计并返回当前档位。 */
        auto ObserveFeedback(std::uint32_t DeltaDropped, std::uint32_t ApproxFrames) noexcept
            -> void
        {
            const std::uint32_t Denom = std::max<std::uint32_t>(ApproxFrames, DeltaDropped + 1u);
            const double Sample = std::clamp(
                static_cast<double>(DeltaDropped) / static_cast<double>(Denom), 0.0, 1.0);
            if (Sample > SmoothedLossRatio)
            {
                // 丢包抬升时快速响应，避免连续掉帧
                SmoothedLossRatio = SmoothedLossRatio * 0.4 + Sample * 0.6;
            }
            else
            {
                // 丢包消失时缓慢回落，避免波动震荡
                SmoothedLossRatio = SmoothedLossRatio * 0.8 + Sample * 0.2;
            }
            WindowDrops += DeltaDropped;
            WindowFrames += Denom;
        }

        /** @brief 返回当前建议的 FEC 冗余百分比。 */
        [[nodiscard]] auto RecommendPercent(bool Keyframe) const noexcept
            -> unsigned
        {
            if (SmoothedLossRatio > 0.08)
            {
                return Keyframe ? 40u : 32u;
            }
            if (SmoothedLossRatio > 0.03)
            {
                return Keyframe ? 30u : 22u;
            }
            if (SmoothedLossRatio > 0.01)
            {
                return Keyframe ? 20u : 12u;
            }
            return Keyframe ? 10u : 4u;
        }
    };
} // namespace lr::media::detail
