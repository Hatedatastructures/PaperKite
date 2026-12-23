#pragma once

#include <platform/windows/Discovery.hpp>
#include <platform/windows/Tailnet.hpp>

#include <functional>
#include <mutex>
#include <span>
#include <thread>

namespace lr::windows
{
    /** @brief 同一轮的组网状态与纸鸢应答。仅已响应的设备进入工作区。 */
    struct TailnetSnapshot
    {
        TailnetStatus Status{"off", {}, {}};
        std::optional<Interface> Network;
        std::vector<DiscoveredDevice> Devices;

        /** @brief 仅在当前会话已使用组网网卡时调用，未知路径不会标成直连。 */
        [[nodiscard]] auto RouteText(IPv4 Peer) const -> std::string;
    };

    /** @brief 仅允许已识别的本机 Tailscale 网卡，避免误选同址的其他虚拟接口。 */
    [[nodiscard]] auto TailnetInterface(std::span<const Interface> Networks, IPv4 Local = {})
        -> std::optional<Interface>;

    /** @brief 关闭时无后台任务；启用时周期性只读查询本机客户端，在工作线程完成单播发现。 */
    class TailnetBrowser
    {
    public:
        void Enable(bool Enabled, std::function<void()> Changed);
        [[nodiscard]] auto Snapshot() const -> TailnetSnapshot;

    private:
        mutable std::mutex Mutex_;
        TailnetSnapshot Latest_;
        std::jthread Worker_;
    };

    /** @brief 仅在已绑定控制端口的组网地址上回应纸鸢，不启动 CLI 或使用系统广播。 */
    class TailnetResponder
    {
    public:
        void Advertise(const std::optional<Interface>& Network, std::string_view Name, const Digest& Identity);

    private:
        std::optional<Interface> Current_;
        std::jthread Worker_;
    };
} // namespace lr::windows
