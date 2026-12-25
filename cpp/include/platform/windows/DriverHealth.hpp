#pragma once

/** @file
 * @brief 驱动健康诊断状态机（SudoVDA、ViGEmBus 与真实 QueryDisplayConfig 拓扑快照）（V1.2, V1.6）。
 */

#include <cstdint>
#include <string>
#include <vector>

namespace lr::windows
{
    /** @brief 虚拟显示驱动安装与签名状态机。 */
    enum class VirtualDriverState : std::uint8_t
    {
        NotInstalled = 0,
        SelfSignedUntrusted = 1,
        TrustedNotBound = 2,
        Outdated = 3,
        RebootRequired = 4,
        Busy = 5,
        Ready = 6,
        Error = 7,
    };

    /** @brief 返回虚拟显示驱动状态的短标签。 */
    [[nodiscard]] auto VirtualDriverStateName(VirtualDriverState State) noexcept
        -> const char*;

    /** @brief 来自 `QueryDisplayConfig` 的单条真实显示路径快照。 */
    struct CcdPathSnapshot
    {
        std::string SourceDevice;
        std::string FriendlyName;
        std::string AdapterInstance;
        unsigned Width = 0;
        unsigned Height = 0;
        unsigned RefreshHz = 0;
        unsigned RotationDeg = 0;
        bool Active = false;
        bool Primary = false;
        bool IsVirtual = false;
    };

    /** @brief 完整驱动健康与真实显示拓扑诊断报告。 */
    struct DriverHealthReport
    {
        VirtualDriverState VirtualState = VirtualDriverState::NotInstalled;
        std::string VirtualDriverName;
        std::string VirtualDriverVersion;
        std::string VirtualSigner;
        bool VirtualTrustedSignature = false;
        std::string VirtualDeviceName;
        std::string VirtualNextStep;
        bool GamepadBusPresent = false;
        bool GamepadClientDllAvailable = false;
        std::string GamepadDriverName;
        std::string GamepadNextStep;
        std::vector<CcdPathSnapshot> DisplayTopology;
    };

    /** @brief 探测本机 SudoVDA、ViGEmBus 状态与真实 `QueryDisplayConfig` 显示拓扑。 */
    [[nodiscard]] auto ProbeDriverHealth()
        -> DriverHealthReport;

    /** @brief 将驱动健康报告序列化为 JSON。 */
    [[nodiscard]] auto SerializeDriverHealthJson(const DriverHealthReport& Report)
        -> std::string;

} // namespace lr::windows
