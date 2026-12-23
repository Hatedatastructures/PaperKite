#pragma once

#include <base/Input.hpp>

#include <filesystem>

namespace lr::windows
{

    struct Interface
    {
        IPv4 Address;
        unsigned Prefix;
        unsigned Index;
        std::string Name;
        bool InboundFirewallBlocked = false;
        bool Mesh = false;
        /** @brief 仅标记已识别的 Tailscale 隧道及其组网 IPv4。 */
        bool Tailscale = false;
        [[nodiscard]] bool Allows(IPv4 Peer) const;
    };

    std::string Utf8(std::wstring_view Text);
    std::wstring Wide(std::string_view Text);
    std::string ComputerName();
    std::vector<Interface> LanInterfaces(bool CheckInboundFirewall = false);
    std::optional<Interface> RouteTo(IPv4 Peer);
    /** @brief 校验目标当前使用的系统路由、源地址和接口，不改变任何路由。 */
    [[nodiscard]] auto RouteMatches(const Interface& Network, IPv4 Peer) noexcept
        -> bool;
    std::filesystem::path AppDataDirectory();
    /** @brief 当前控制台输入桌面的可用类型。 */
    enum class ActiveDesktop { Unavailable, Default, Winlogon };
    [[nodiscard]] auto ReadActiveDesktop() -> ActiveDesktop;
    /** @brief 无缓存地检查当前活动输入桌面是否为 Default。 */
    [[nodiscard]] bool InputDesktopIsDefault();
    bool UserDesktopActive();

} // namespace lr::windows
