#pragma once

#include <platform/windows/Runtime.hpp>
#include <windows.h>
#include <array>
#include <atomic>
#include <map>

namespace lr::perf
{

    using DispatchTimes = std::map<std::pair<unsigned, unsigned>, std::int64_t>;
    /** @brief 合成回环使用唯一横坐标，按坐标记录普通移动真正开始发送的时刻。 */
    using MotionStarts = std::array<std::atomic<std::int64_t>, 65536>;
    std::int64_t Ticks();
    void Measure(windows::DesktopService& Viewer, HWND Surface, HANDLE Host,
        const std::filesystem::path& Fixture, const DispatchTimes& Dispatched, const MotionStarts* Starts);
    void Soak(windows::DesktopService& Viewer, HANDLE Host, std::chrono::minutes Duration);

} // namespace lr::perf
