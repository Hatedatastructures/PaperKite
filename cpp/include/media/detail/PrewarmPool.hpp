#pragma once

/** @file
 * @brief 首帧常驻预热池：应用启动时后台单次预加载 GStreamer 插件与 D3D11 解码设备（零常驻轮询）。
 */

#ifdef _WIN32

#include <base/Protocol.hpp>
#include <media/detail/GstHelpers.hpp>

#include <gst/d3d11/gstd3d11.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <stop_token>
#include <vector>

namespace lr::media::detail
{
    /**
     * @brief 管理 GStreamer 关键插件与主适配器 D3D11 设备的单次预热缓存。
     * @details 不启动常驻定时线程，待机 CPU 为 0.00 核；设备被取走后仅在空闲时按需补充。
     */
    class MediaPrewarmPool
    {
    public:
        /** @brief 获取进程级预热池单例。 */
        [[nodiscard]] static auto Shared() noexcept
            -> MediaPrewarmPool&;

        /**
         * @brief 在后台异步触发关键媒体插件与主 D3D11 设备预热（幂等）。
         * @param Sending 是否为发送端角色。
         * @param Stop 停止令牌。
         * @param BeforeHardware 加载硬编插件前可选等待回调。
         */
        auto WarmUp(bool Sending, std::stop_token Stop = {},
            const std::function<void()>& BeforeHardware = {})
            -> void;

        /**
         * @brief 尝试 0ms 瞬取一个已预热的健康 D3D11 设备；若未就绪返回空。
         * @return 拥有引用的 GstD3D11Device，调用方负责释放。
         */
        [[nodiscard]] auto TakeD3d11Device() noexcept
            -> GstObjectPtr<GstD3D11Device>;

        /** @brief 返回当前预热池是否已完成至少一轮插件预加载。 */
        [[nodiscard]] auto PluginsWarmed() const noexcept
            -> bool
        {
            return PluginsWarmed_.load(std::memory_order_acquire);
        }

        /** @brief 返回插件与至少一台 D3D11 设备是否均已就绪。 */
        [[nodiscard]] auto IsWarm() const noexcept
            -> bool;

        /**
         * @brief 等待预热池完成插件加载并至少备好一台 D3D11 设备。
         * @param Timeout 最长等待时间。
         * @return 超时前就绪返回 true。
         */
        [[nodiscard]] auto WaitUntilWarm(std::chrono::milliseconds Timeout) noexcept
            -> bool;

        /** @brief 释放缓存设备（进程退出或测试收尾时调用，避免驱动析构竞态）。 */
        auto Release() noexcept
            -> void;

    private:
        MediaPrewarmPool() = default;

        auto EnsureDeviceAsync() noexcept
            -> void;

        static constexpr std::size_t MaxCachedDevices = 2;

        mutable std::mutex Mutex_;
        std::condition_variable WarmCv_;
        std::vector<GstObjectPtr<GstD3D11Device>> CachedDevices_;
        std::atomic_bool PluginsWarmed_{false};
        std::atomic_bool DeviceWarming_{false};
    };

} // namespace lr::media::detail

#endif
