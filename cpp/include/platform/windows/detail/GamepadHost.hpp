#pragma once

/** @file
 * @brief 声明主机侧外接手柄输入状态机与可选 ViGEmBus 动态桥接（覆盖 G03）。
 */

#include <base/Input.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>

namespace lr::windows
{

    /** @brief 虚拟手柄震动反馈通知载荷。 */
    struct GamepadRumble
    {
        unsigned Slot = 0;
        std::uint8_t LargeMotor = 0;
        std::uint8_t SmallMotor = 0;
        std::uint8_t LedNumber = 0;
    };

    /** @brief 单台虚拟 XInput 手柄的实时轴与按键状态。 */
    struct GamepadState
    {
        std::uint16_t Buttons = 0;
        std::int16_t LeftStickX = 0;
        std::int16_t LeftStickY = 0;
        std::int16_t RightStickX = 0;
        std::int16_t RightStickY = 0;
        std::uint8_t LeftTrigger = 0;
        std::uint8_t RightTrigger = 0;
        std::uint8_t LargeMotor = 0;
        std::uint8_t SmallMotor = 0;
        bool Connected = false;
    };

    /**
     * @brief 接收并校验来自移动端/主控端的 `InputKind::Gamepad` 事件，断连时强制归零释放防止粘键。
     */
    class GamepadHost
    {
    public:
        /** @brief 震动反馈回调类型（可能在 ViGEm 通知线程触发）。 */
        using RumbleCallback = std::function<void(const GamepadRumble&)>;

        GamepadHost();
        ~GamepadHost();

        GamepadHost(const GamepadHost&) = delete;
        GamepadHost& operator=(const GamepadHost&) = delete;

        /** @brief 无副作用探测系统是否具备可用的 ViGEmBus 设备与用户态库。 */
        [[nodiscard]] static auto ProbeDriverPresent() noexcept
            -> bool;

        /** @brief 应用一条 `InputKind::Gamepad` 事件，并按当前死区平滑摇杆输出。 */
        auto Apply(Input Event)
            -> void;

        /** @brief 释放全部 4 个槽位按键、摇杆与震动（断连、切后台或切设备时调用，保证 0 粘键）。 */
        auto ReleaseAll()
            -> void;

        /** @brief 读取指定槽位（0..3）当前状态快照。 */
        [[nodiscard]] auto Slot(unsigned Index) const
            -> GamepadState;

        /** @brief 返回当前实例是否已成功连接到 ViGEmBus 驱动。 */
        [[nodiscard]] auto DriverPresent() const noexcept
            -> bool;

        /** @brief 返回当前已连接槽位掩码（bit 0..3）。 */
        [[nodiscard]] auto ConnectedMask() const noexcept
            -> std::uint8_t;

        /** @brief 设置摇杆死区阈值（0..16000，默认 0 保持原始直通，避免与客户端/手柄硬件双重死区）。 */
        auto SetDeadzone(std::uint16_t Threshold) noexcept
            -> void;

        /** @brief 读取当前摇杆死区阈值。 */
        [[nodiscard]] auto Deadzone() const noexcept
            -> std::uint16_t;

        /** @brief 设置 XInput 震动反馈回调，传入空可注销。 */
        auto SetRumbleCallback(RumbleCallback Callback)
            -> void;

    private:
        struct ViGEmRuntime;
        void EnsureViGEmTargetLocked(unsigned Index);
        void SubmitViGEmLocked(unsigned Index);
        void UnplugAllLocked();
        [[nodiscard]] auto ApplyStickDeadzoneLocked(std::int16_t Raw) const noexcept
            -> std::int16_t;

        mutable std::mutex Mutex_;
        std::array<GamepadState, 4> Slots_{};
        std::uint16_t Deadzone_ = 0u;
        RumbleCallback OnRumble_;
        bool DriverPresent_ = false;
        std::unique_ptr<ViGEmRuntime> ViGEm_;
    };

} // namespace lr::windows
