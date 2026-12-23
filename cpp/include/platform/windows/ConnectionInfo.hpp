#pragma once

/** @file
 * @brief 会话工具栏读数与本地连接历史。应用字节不含外层网络封装。
 */

#include <base/Types.hpp>

namespace lr::windows
{
    /** @brief 同一远控连接内按路径分开的计数，不能将预测值回填成累计。 */
    struct TrafficSnapshot
    {
        std::uint64_t LanBytes = 0;
        std::uint64_t OtherBytes = 0;
        double BytesPerSecond = -1;
        double VideoMbps = -1;
        bool Lan = true;
    };

    /** @brief 日志中只存数值分类，不持久化远端文字。 */
    enum class ConnectionEvent : unsigned
    {
        None, Stall, Recovery, Loss, Latency, Media, Network, Denied, Unavailable, Other, File
    };

    /** @brief 一次连接的相对时间、事件与测量值（毫秒或丢包个数）。 */
    struct ConnectionIssue
    {
        std::uint32_t Second = 0;
        ConnectionEvent Kind = ConnectionEvent::None;
        std::uint32_t Value = 0;
    };

    /** @brief 按证书指纹筛选的本机出站记录。指纹不转发给上报接口。 */
    struct ConnectionRecord
    {
        Digest Device{};
        std::uint64_t Started = 0;
        std::uint64_t LanMs = 0;
        std::uint64_t OtherMs = 0;
        std::uint64_t LanBytes = 0;
        std::uint64_t OtherBytes = 0;
        std::uint32_t Stalls = 0;
        std::uint32_t Recoveries = 0;
        std::uint32_t Lost = 0;
        std::uint32_t Dropped = 0;
        std::uint32_t PeakRtt = 0;
        std::uint32_t PeakJitter = 0;
        std::uint32_t Routes = 0;
        bool Files = false;
        bool Live = false;
        bool Connected = false;
        std::array<ConnectionIssue, 8> Issues{};
    };

    /** @brief 仅当前 Windows 用户可读的最近连接，写入失败时仍可查看内存记录。 */
    struct ConnectionHistory
    {
        std::vector<ConnectionRecord> Rows;
        bool StorageError = false;
    };
}
