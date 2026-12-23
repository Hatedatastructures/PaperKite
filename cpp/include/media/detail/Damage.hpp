#pragma once

#include <media/detail/ScreenDelta.hpp>
#include <media/detail/FrameActivity.hpp>
#include <gst/gst.h>

#include <array>
#include <atomic>
#include <utility>
#include <memory>
#include <mutex>

namespace lr::media::detail
{
    /** @brief 仅采集 pad 访问显存与比较结果，其他线程通过原子标志请求重新同步。 */
    class PixelTracker
    {
    public:
        PixelTracker();
        ~PixelTracker();
        auto Compare(GstBuffer* Buffer, unsigned Width, unsigned Height, std::vector<ChangedPixel>& Changes,
            ScreenMove Move, ScreenTile* Tile)
            -> bool;
        auto Reset() -> void;

    private:
        struct Resources;
        std::unique_ptr<Resources> Gpu_;
    };

    struct DamageState
    {
        std::atomic<bool> Enabled{false}, Regions{false}, Tiles{false}, Reset{true}, Recover{false};
        // 备用采集源没有原生节流器，仍在编码前按观看窗口状态限帧。
        std::atomic<unsigned> Throttle{0};
        std::atomic<unsigned> TargetFps{60};
        Clock::time_point NextCapture{};
        std::atomic<std::uint32_t> EncodedSize{0};
        std::atomic<GstClockTime> FirstInput{GST_CLOCK_TIME_NONE};
        GstClockTime EncoderOffset = GST_CLOCK_TIME_NONE;
        std::atomic<std::uint64_t> Skipped{0}, Patches{0}, BytesUsed{0}, Repairs{0}, Compared{0};
        PixelTracker Tracker;
        FrameActivity Activity;
        std::vector<ChangedPixel> Pixels;
        // 仅采集线程拥有的待细化区域。接收缓存和发送缓存各归本端的基帧锁保护。
        ScreenTile Refinement;
        ScreenTile Cached;
        std::uint32_t CacheSequence = 0;
        std::atomic<std::uint64_t> TileFrames{0}, CacheHits{0}, Moves{0}, Refined{0};
        Clock::time_point BypassUntil{}, LastVideo{}, FirstPatch{};
        GstClockTime LastSubmitted = GST_CLOCK_TIME_NONE;
        std::uint64_t LastCapture = GST_BUFFER_OFFSET_NONE;
        unsigned Moving = 0;
        std::mutex Mutex;
        std::uint64_t Base = 0;
        std::uint32_t Sequence = 0, Acknowledged = 0;
        Clock::time_point PauseRegionsUntil{};
        GstClockTime BaseTime = GST_CLOCK_TIME_NONE;
        std::size_t VideoBytes = 0;
        // PTS is local to each pipeline. Only the slice identity goes over the wire.
        std::array<std::pair<GstClockTime, std::uint64_t>, 16> Decoding{};
        unsigned Write = 0;
    };
} // namespace lr::media::detail
