#pragma once

/** @file
 * @brief 被控端“静音但主控有声”虚拟音频端枚举与音频设备热插拔通知（V1.5）。
 */

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace lr::windows
{
    /** @brief 被控端静音隔离模式状态。 */
    enum class HostMuteIsolationStatus
    {
        Disabled = 0,
        ActiveVirtualEndpoint = 1,
        RequiresVirtualAudioEndpoint = 2,
    };

    /** @brief 枚举到的活动虚拟音频渲染设备。 */
    struct VirtualAudioEndpointInfo
    {
        std::string Id;
        std::string FriendlyName;
    };

    /** @brief 枚举系统当前已安装的虚拟音频输出端（如 VB-Cable、Steam Streaming、虚拟声卡）。 */
    [[nodiscard]] auto EnumerateVirtualAudioOutputs()
        -> std::vector<VirtualAudioEndpointInfo>;

    /** @brief 监听 Windows 默认播放/录音设备热插拔事件的轻量通知器。 */
    class AudioDeviceWatcher
    {
    public:
        using ChangeCallback = std::function<void()>;

        explicit AudioDeviceWatcher(ChangeCallback OnChanged);
        ~AudioDeviceWatcher();

        AudioDeviceWatcher(const AudioDeviceWatcher&) = delete;
        AudioDeviceWatcher& operator=(const AudioDeviceWatcher&) = delete;

    private:
        struct Impl;
        std::unique_ptr<Impl> State_;
    };

    /** @brief 查询“被控静音可听”状态（绝不直接静音物理默认扬声器以免 WASAPI 回环录到纯静音）。 */
    [[nodiscard]] auto EvaluateHostMuteIsolation(bool Requested)
        -> HostMuteIsolationStatus;

    /** @brief 返回静音隔离状态对应的稳定短名称（用于快照与诊断输出）。 */
    [[nodiscard]] auto HostMuteIsolationName(HostMuteIsolationStatus Status) noexcept
        -> const char*;

    /**
     * @brief 会话期间静音物理默认扬声器的 RAII 守卫（V1.5）。
     * @details 仅当系统存在虚拟音频输出且默认物理端并非虚拟端时静音，析构时无条件恢复原状态。
     */
    class ScopedPhysicalSpeakerMute
    {
    public:
        explicit ScopedPhysicalSpeakerMute(bool Enable) noexcept;
        ~ScopedPhysicalSpeakerMute() noexcept;

        ScopedPhysicalSpeakerMute(const ScopedPhysicalSpeakerMute&) = delete;
        ScopedPhysicalSpeakerMute& operator=(const ScopedPhysicalSpeakerMute&) = delete;

        [[nodiscard]] auto Active() const noexcept -> bool { return Active_; }

    private:
        struct Impl;
        std::unique_ptr<Impl> State_;
        bool Active_ = false;
    };

} // namespace lr::windows
