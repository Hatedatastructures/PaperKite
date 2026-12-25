#pragma once

/** @file
 * @brief 局域网视频发送线程的大帧分块定时。原有线速预算和分块大小保持不变。
 */
#include <media/DirectLan.hpp>

#include <windows.h>

#include <atomic>
#include <chrono>
#include <stop_token>

namespace lr::media::detail
{
    /**
     * @brief 等待下一块的最早发送时刻。没有完整的毫秒可供休眠，按固定间隔处理控制消息。
     * @param Due 单调时钟上的发送时刻，生产端最多等待 400 微秒。
     * @param Stop 线程退出标记。
     * @param Stopping 端点关闭标记，在每次短暂停顿后复核。
     * @param Poll 借用发送线程上的非阻塞控制包处理器，参数为单次最多接收的数据报数量。
     */
    template<class PollControl>
    auto PaceDirectChunk(Clock::time_point Due, const std::stop_token& Stop,
        const std::atomic_bool& Stopping, PollControl&& Poll)
        -> void
    {
        Poll(8);
        constexpr auto Interval = std::chrono::microseconds(25);
        auto NextPoll = Clock::now() + Interval;
        while (!Stop.stop_requested() && !Stopping.load(std::memory_order_acquire))
        {
            const auto Now = Clock::now();
            if (Now >= Due) break;
            if (Now >= NextPoll)
            {
                Poll(4);
                NextPoll = Now + Interval;
                SwitchToThread();
            }
            else YieldProcessor();
        }
    }
}
