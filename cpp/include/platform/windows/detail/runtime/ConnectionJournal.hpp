#pragma once

/** @file
 * @brief 运行时线程对连接的增量采样及有上限的加密存储。
 */

#include <platform/windows/ConnectionInfo.hpp>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string_view>
#include <thread>

namespace lr::windows
{
    struct SessionInfo;

    /** @brief 同一用户请求在协商、换画质、重连中始终使用相同的 Clicked。 */
    struct ConnectionSample
    {
        Digest Device;
        Clock::time_point Clicked;
        std::uint64_t ControlBytes;
        std::string_view Status;
        Clock::time_point Now = Clock::now();
    };

    /** @brief Observe 只在运行时线程调用；查询可并发，析构冲刷最后一次快照。 */
    class ConnectionJournal final
    {
    public:
        static constexpr std::size_t Capacity = 192;
        explicit ConnectionJournal(std::filesystem::path Path);
        ~ConnectionJournal();
        auto Observe(SessionInfo& Info, ConnectionSample Sample) noexcept -> void;
        [[nodiscard]] auto Read(std::optional<Digest> Device = {}) const -> ConnectionHistory;

    private:
        struct Counters
        {
            std::uint64_t Video = 0, Extra = 0, Dropped = 0, Lost = 0;
            bool Seen = false;
        };
        struct ActiveRecord
        {
            Clock::time_point Clicked{}, Last{}, RateAt{}, SaveAt{}, LastFrame{};
            ConnectionRecord Row;
            TrafficSnapshot Totals;
            std::map<unsigned, Counters> Streams;
            std::uint64_t Generation = 0, Bytes = 0, Video = 0, Frames = 0;
            bool Streaming = false, Slow = false, Stalled = false, Recovering = false, Loss = false;
            bool Keep = true, FileFailed = false;
            auto Issue(ConnectionEvent Kind, unsigned Value = 0) -> void;
            auto Update(SessionInfo& Info, ConnectionSample Sample) -> void;
        };

        auto QueueSave() -> void;
        auto SaveLoop() -> void;
        auto Finish(std::string_view Status, Clock::time_point Now) -> void;
        std::filesystem::path Path_;
        mutable std::mutex Mutex_;
        std::condition_variable Wake_;
        std::optional<ActiveRecord> Active_;
        std::deque<ConnectionRecord> Completed_;
        bool Stopping_ = false, Dirty_ = false, Locked_ = false;
        std::atomic_bool Failed_ = false;
        std::jthread Writer_;
    };
}
