#pragma once

#include <base/Protocol.hpp>
#include <media/detail/ScreenTile.hpp>

#include <memory>

typedef struct _GstElement GstElement;

namespace lr::media
{

    class WgcCapture
    {
    public:
        WgcCapture(GstElement* Source, GstElement* Pipeline, std::uintptr_t Monitor,
            std::optional<std::int64_t> Adapter, VideoConfig Config, std::optional<float> HdrWhiteNits);
        ~WgcCapture();

        void Start();
        void Stop();
        void ReplayLastFrame();
        /** @brief 收到鼠标/按键输入时提前唤醒 DXGI 采集等待，压低输入到抓帧的相位延迟。 */
        void NotifyInputActivity() noexcept;
        void UpdateFormat(unsigned Fps, bool SizeChanged);
        void SetThrottleFps(unsigned Fps);
        void SetConstantFps(bool Enabled);
        void SetDynamicSaver(bool Enabled);
        /** @brief 编号不匹配时返回空范围，由比较器回退到全屏核对。 */
        [[nodiscard]] auto DamageHint(std::uint64_t Sequence) const -> detail::CaptureDamage;
        bool SwitchMonitor(std::uintptr_t Monitor, unsigned Width, unsigned Height);
        bool SetCursorCapture(bool Visible);
        [[nodiscard]] bool UsesDxgiDirtyRects() const noexcept;

    private:
        /** @brief 初始启动与换源均在帧池、会话和能力就绪后注册回调。 */
        void StartWgc();
        struct CaptureState;
        std::shared_ptr<CaptureState> State;
        bool Apartment = false;
    };

} // namespace lr::media
