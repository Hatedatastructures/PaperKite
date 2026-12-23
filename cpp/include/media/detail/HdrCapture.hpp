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
        void UpdateFormat(unsigned Fps, bool SizeChanged);
        void SetThrottleFps(unsigned Fps);
        void SetConstantFps(bool Enabled);
        void SetDynamicSaver(bool Enabled);
        /** @brief 只在捕获编号精确匹配时借用 DXGI 的移动提示，实际残差由 GPU 复核。 */
        [[nodiscard]] auto MoveHint(std::uint64_t Sequence) const -> detail::ScreenMove;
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
