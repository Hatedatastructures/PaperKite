#include <media/detail/PrewarmPool.hpp>

#ifdef _WIN32

#include <base/AsyncRuntime.hpp>
#include <media/Endpoint.hpp>

#include <exception>
#include <string_view>

namespace lr::media::detail
{
    auto MediaPrewarmPool::Shared() noexcept
        -> MediaPrewarmPool&
    {
        static MediaPrewarmPool Instance;
        return Instance;
    }

    auto MediaPrewarmPool::WarmUp(bool Sending, std::stop_token Stop,
        const std::function<void()>& BeforeHardware)
        -> void
    {
        try
        {
            Initialize({});
        }
        catch (const std::exception&)
        {
            return;
        }
        for (const auto* Name : {"d3d11", "webrtc", "nice", "dtls", "srtp", "sctp",
                 "rtpmanager", "opus", "wasapi2", "nvcodec"})
        {
            if (BeforeHardware && std::string_view(Name) == "nvcodec")
            {
                BeforeHardware();
            }
            if (Stop.stop_requested())
            {
                return;
            }
            const auto Plugin = Object(gst_plugin_load_by_name(Name));
            (void)Plugin;
            // 加载完 d3d11 插件即并行异步创建两份热设备，避免串行等待全部插件加载完毕。
            if (std::string_view(Name) == "d3d11" && !Stop.stop_requested())
            {
                EnsureDeviceAsync();
            }
        }
        // 仅在无 NVENC 硬件编码器时预加载 mediafoundation：避免同进程 NVENC 会话版本冲突。
        const bool HasNvencEncoder = HasFactory("nvd3d11h264enc") ||
            HasFactory("nvd3d11h265enc") || HasFactory("nvd3d11av1enc");
        if (Sending && !Stop.stop_requested() && !HasNvencEncoder && HasFactory("mfh264enc"))
        {
            const auto Plugin = Object(gst_plugin_load_by_name("mediafoundation"));
            (void)Plugin;
        }
        PluginsWarmed_.store(true, std::memory_order_release);
        WarmCv_.notify_all();
        if (!Stop.stop_requested())
        {
            EnsureDeviceAsync();
        }
    }

    auto MediaPrewarmPool::TakeD3d11Device() noexcept
        -> GstObjectPtr<GstD3D11Device>
    {
        GstObjectPtr<GstD3D11Device> Device;
        while (!Device)
        {
            {
                std::scoped_lock Guard(Mutex_);
                if (CachedDevices_.empty())
                {
                    break;
                }
                Device = std::move(CachedDevices_.back());
                CachedDevices_.pop_back();
            }
            if (Device)
            {
                auto* Native = gst_d3d11_device_get_device_handle(Device.get());
                if (!Native || FAILED(Native->GetDeviceRemovedReason()))
                {
                    Device.reset();
                }
            }
        }
        EnsureDeviceAsync();
        return Device;
    }

    auto MediaPrewarmPool::IsWarm() const noexcept
        -> bool
    {
        if (!PluginsWarmed_.load(std::memory_order_acquire))
        {
            return false;
        }
        std::scoped_lock Guard(Mutex_);
        return !CachedDevices_.empty();
    }

    auto MediaPrewarmPool::WaitUntilWarm(std::chrono::milliseconds Timeout) noexcept
        -> bool
    {
        std::unique_lock Guard(Mutex_);
        return WarmCv_.wait_for(Guard, Timeout, [this]
        {
            return PluginsWarmed_.load(std::memory_order_acquire) && !CachedDevices_.empty();
        });
    }

    auto MediaPrewarmPool::EnsureDeviceAsync() noexcept
        -> void
    {
        {
            std::scoped_lock Guard(Mutex_);
            if (CachedDevices_.size() >= MaxCachedDevices)
            {
                return;
            }
        }
        if (DeviceWarming_.exchange(true, std::memory_order_acq_rel))
        {
            return;
        }
        try
        {
            boost::asio::post(AsyncRuntime::Shared().ComputePool(),
                [this]
                {
                    struct ResetFlag
                    {
                        std::atomic_bool& Flag;
                        ~ResetFlag() { Flag.store(false, std::memory_order_release); }
                    } Guard{DeviceWarming_};
                    try
                    {
                        Initialize({});
                        for (;;)
                        {
                            {
                                std::scoped_lock Check(Mutex_);
                                if (CachedDevices_.size() >= MaxCachedDevices)
                                {
                                    break;
                                }
                            }
                            auto Device = Object(gst_d3d11_device_new(0, D3D11_CREATE_DEVICE_BGRA_SUPPORT));
                            if (!Device)
                            {
                                break;
                            }
                            auto* Native = gst_d3d11_device_get_device_handle(Device.get());
                            if (!Native || FAILED(Native->GetDeviceRemovedReason()))
                            {
                                break;
                            }
                            {
                                std::scoped_lock Lock(Mutex_);
                                if (CachedDevices_.size() < MaxCachedDevices)
                                {
                                    CachedDevices_.push_back(std::move(Device));
                                }
                            }
                            WarmCv_.notify_all();
                        }
                    }
                    catch (const std::exception&)
                    {
                    }
                });
        }
        catch (const std::exception&)
        {
            DeviceWarming_.store(false, std::memory_order_release);
        }
    }

    auto MediaPrewarmPool::Release() noexcept
        -> void
    {
        std::scoped_lock Guard(Mutex_);
        CachedDevices_.clear();
    }

} // namespace lr::media::detail

#endif
