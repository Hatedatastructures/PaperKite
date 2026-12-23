#include <media/detail/NativeDxgiPresenter.hpp>

#ifdef _WIN32

#include <media/detail/DxgiSurface.hpp>

#include <gst/app/gstappsink.h>

#include <atomic>
#include <mutex>

namespace lr::media
{
    struct NativeDxgiPresenter::PresenterState
    {
        GstElement* AppSink = nullptr;
        detail::DxgiSurface Surface;

        explicit PresenterState(HWND Window) noexcept : Surface(Window, detail::SurfaceMode::Desktop)
        {
        }

        std::atomic<bool> Stopped{false};
        std::mutex Mutex;

        GstSample* LastSample = nullptr;

        ~PresenterState()
        {
            StopAndRelease();
        }

        auto StopAndRelease() noexcept -> void
        {
            if (Stopped.exchange(true, std::memory_order_acq_rel))
            {
                return;
            }
            if (AppSink)
            {
                GstAppSinkCallbacks Empty{};
                gst_app_sink_set_callbacks(GST_APP_SINK(AppSink), &Empty, nullptr, nullptr);
            }
            std::scoped_lock Lock(Mutex);
            if (LastSample)
            {
                gst_sample_unref(LastSample);
                LastSample = nullptr;
            }
            Surface.Reset();
            if (AppSink)
            {
                gst_object_unref(AppSink);
                AppSink = nullptr;
            }
        }
    };

    NativeDxgiPresenter::NativeDxgiPresenter(GstElement* AppSink, void* WindowHandle)
        : State_(std::make_unique<PresenterState>(static_cast<HWND>(WindowHandle)))
    {
        State_->AppSink = AppSink ? static_cast<GstElement*>(gst_object_ref(AppSink)) : nullptr;
        if (!State_->AppSink || !WindowHandle)
        {
            return;
        }
        GstAppSinkCallbacks Callbacks{};
        Callbacks.new_sample = +[](GstAppSink* Sink, gpointer UserData) -> GstFlowReturn
        {
            auto& Self = *static_cast<PresenterState*>(UserData);
            if (Self.Stopped.load(std::memory_order_acquire))
            {
                return GST_FLOW_OK;
            }
            GstSample* Sample = gst_app_sink_pull_sample(Sink);
            if (!Sample)
            {
                return GST_FLOW_OK;
            }
            // 解码器连续输出多帧时，只呈现队列中最新的样本。
            while (!Self.Stopped.load(std::memory_order_acquire))
            {
                GstSample* Newer = gst_app_sink_try_pull_sample(Sink, 0);
                if (!Newer)
                {
                    break;
                }
                gst_sample_unref(Sample);
                Sample = Newer;
            }
            std::scoped_lock Lock(Self.Mutex);
            if (!Self.Stopped.load(std::memory_order_acquire))
            {
                (void)Self.Surface.Present(Sample);
                if (Self.LastSample)
                {
                    gst_sample_unref(Self.LastSample);
                }
                Self.LastSample = Sample;
                Sample = nullptr;
            }
            if (Sample)
            {
                gst_sample_unref(Sample);
            }
            return GST_FLOW_OK;
        };
        gst_app_sink_set_callbacks(GST_APP_SINK(State_->AppSink), &Callbacks, State_.get(), nullptr);
    }

    NativeDxgiPresenter::~NativeDxgiPresenter()
    {
        Stop();
    }

    auto NativeDxgiPresenter::Expose() noexcept -> void
    {
        if (!State_ || State_->Stopped.load(std::memory_order_acquire))
        {
            return;
        }
        std::scoped_lock Lock(State_->Mutex);
        if (!State_->Stopped.load(std::memory_order_acquire) && State_->LastSample)
        {
            (void)State_->Surface.Present(State_->LastSample, nullptr, true);
        }
    }

    auto NativeDxgiPresenter::ApplyRegion(const detail::ScreenDelta& Delta, GstClockTime Pts) noexcept -> bool
    {
        std::scoped_lock Lock(State_->Mutex);
        if (State_->Stopped || !State_->LastSample) return false;
        const auto* Buffer = gst_sample_get_buffer(State_->LastSample);
        return Buffer && GST_BUFFER_PTS(Buffer) == Pts && State_->Surface.Present(State_->LastSample, &Delta);
    }

    auto NativeDxgiPresenter::CopyCanvas() const -> std::shared_ptr<const VideoStill>
    {
        std::scoped_lock Lock(State_->Mutex);
        return State_->Surface.CopyCanvas();
    }

    auto NativeDxgiPresenter::Stop() noexcept -> void
    {
        if (State_)
        {
            State_->StopAndRelease();
        }
    }
} // namespace lr::media

#endif
