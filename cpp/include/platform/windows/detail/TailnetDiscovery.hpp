#pragma once

#include <platform/windows/TailnetDiscovery.hpp>

namespace lr::windows::detail
{
    /** @brief 仅在两端开启组网时使用的独立 UDP 发现端口，避免安装版工作区占用接收服务的单播。 */
    inline constexpr std::uint16_t TailnetDiscoveryPort = 45864;

    /** @brief 向本轮在线且最佳路由匹配的节点发送纸鸢发现请求，回复仅用于查找待认证设备。 */
    void DiscoverTailnet(TailnetSnapshot& Snapshot, std::stop_token Stop);
    /** @brief 关停条件由发起方持有，接收器不阻塞服务的活动线程。 */
    void ServeTailnet(const Interface& Network, std::string_view Name, const Digest& Identity,
        std::stop_token Stop);
    [[nodiscard]] auto TailnetReply(std::string_view Probe, std::string_view Name, const Digest& Identity)
        -> std::string;
    [[nodiscard]] auto ReadTailnetReply(std::string_view Packet, std::string_view Probe, IPv4 Sender)
        -> std::optional<DiscoveredDevice>;
} // namespace lr::windows::detail
