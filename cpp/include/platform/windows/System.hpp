#pragma once

#include <base/Input.hpp>

#include <array>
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

    /** @brief 接收/远控期间阻止系统休眠与息屏的 RAII 守卫（V3.6）。 */
    class ScopedSleepInhibitor
    {
    public:
        explicit ScopedSleepInhibitor(bool Enable = true, bool KeepDisplayOn = true) noexcept;
        ~ScopedSleepInhibitor() noexcept;

        ScopedSleepInhibitor(const ScopedSleepInhibitor&) = delete;
        ScopedSleepInhibitor& operator=(const ScopedSleepInhibitor&) = delete;
        ScopedSleepInhibitor(ScopedSleepInhibitor&& Other) noexcept;
        ScopedSleepInhibitor& operator=(ScopedSleepInhibitor&& Other) noexcept;

        [[nodiscard]] auto Active() const noexcept -> bool { return Active_; }
        [[nodiscard]] auto DisplayRequired() const noexcept -> bool { return Active_ && KeepDisplayOn_; }

    private:
        void Release() noexcept;

        void* PowerRequest_ = nullptr;
        bool KeepDisplayOn_ = false;
        bool Active_ = false;
    };

    /** @brief 若上次进程异常退出时曾隐藏宿主系统光标，启动时按标记文件立即恢复系统默认光标。 */
    auto RecoverHiddenHostCursors(const std::filesystem::path& SentinelPath) noexcept -> void;

    /**
     * @brief 远控被控端隐藏宿主系统光标的 RAII 守卫。
     * 用全透明光标原位替换 14 个标准系统光标，使 IDD 虚拟屏/软件光标合成画面不再残留第二个鼠标，
     * 同时保持共享系统光标句柄不变以继续向主控端同步光标形状；析构/切回触控板/异常退出时立即恢复。
     */
    class ScopedHostCursorHider
    {
    public:
        ScopedHostCursorHider() noexcept = default;
        explicit ScopedHostCursorHider(std::filesystem::path SentinelPath) noexcept;
        ~ScopedHostCursorHider() noexcept;

        ScopedHostCursorHider(const ScopedHostCursorHider&) = delete;
        ScopedHostCursorHider& operator=(const ScopedHostCursorHider&) = delete;
        ScopedHostCursorHider(ScopedHostCursorHider&& Other) noexcept;
        ScopedHostCursorHider& operator=(ScopedHostCursorHider&& Other) noexcept;

        /** @brief 切换隐藏/恢复状态；仅在状态变化时调用 Win32 系统光标接口。 */
        auto SetHidden(bool Hide) noexcept -> bool;
        [[nodiscard]] auto Hidden() const noexcept -> bool { return Hidden_; }

    private:
        void Restore() noexcept;

        std::filesystem::path SentinelPath_;
        bool Hidden_ = false;
    };

    /** @brief 设置当前用户便携版开机自启（HKCU Run 下的 PaperKitePortable，不触碰 MSI 的 HKLM 项）。 */
    [[nodiscard]] auto SetPortableAutoStart(bool Enabled, const std::filesystem::path& Executable)
        -> bool;

    /** @brief 查询当前用户便携版开机自启是否已启用。 */
    [[nodiscard]] auto QueryPortableAutoStart()
        -> bool;

} // namespace lr::windows
