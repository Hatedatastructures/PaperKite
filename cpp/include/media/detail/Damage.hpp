#pragma once

#include <media/detail/ScreenDelta.hpp>
#include <media/detail/FrameActivity.hpp>
#include <gst/gst.h>

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <utility>

namespace lr::media::detail
{
    /** @brief 标识独立的编码画面。按原来的切片顺序确认局部更新的基帧。 */
    class RegionPicture
    {
    public:
        /**
         * @brief 在视频回调内保存切片数据。独立系统内存创建只读视图，池内或分段内存复制。
         * @param Buffer 仅借用至返回，不保留缓冲本身。无效数据使原引用失效。
         * @param Hevc 为真时使用 HEVC 的切片类型规则。
         */
        auto Assign(GstBuffer* Buffer, bool Hevc) noexcept
            -> void;
        /** @brief 得到本帧的切片标识，无有效编码切片时为零。 */
        [[nodiscard]] auto Resolve() noexcept
            -> std::uint64_t;
        /** @brief 作废引用，保留有界存储供下一帧重用。 */
        auto Clear() noexcept
            -> void
        {
            Id_ = 0;
            Pending_.clear();
            View_.reset();
        }

    private:
        struct ReleaseMemory
        {
            auto operator()(GstMemory* Memory) const noexcept -> void
            {
                gst_memory_unref(Memory);
            }
        };
        std::unique_ptr<GstMemory, ReleaseMemory> View_;
        Bytes Pending_;
        bool Hevc_ = false;
        std::uint64_t Id_ = 0;
    };

    /** @brief 仅去重、旧端纯色矩形、双端协商的图块和移动。 */
    enum class DeltaMode { Deduplicate, Rectangles, Tiles };

    /** @brief 仅采集 pad 访问显存与比较结果，其他线程通过原子标志请求重新同步。 */
    class PixelTracker
    {
    public:
        PixelTracker();
        ~PixelTracker();
        /**
         * @brief 比较采集纹理，同时生成最终可用的局部包，避免二次排序与合并。
         * @param Buffer 仅在本次调用内借用的采集帧。
         * @param Update 输入采集尺寸及可选移动，输出完整的矩形或图块。
         * @param Mode 当前已协商的局部更新能力。
         * @param Dirty 具有完整 DXGI 元数据的连续帧包围盒，空值表示比较全图。
         * @return 已生成更新或确认静止时为真。为假时调用方必须发送完整视频。
         */
        [[nodiscard]] auto Compare(GstBuffer* Buffer, ScreenDelta& Update, DeltaMode Mode, ScreenBox Dirty = {})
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
        // 仅采集线程拥有的待细化区域。接收缓存和发送缓存各归本端的基帧锁保护。
        ScreenTile Refinement;
        ScreenTile Cached;
        std::uint32_t CacheSequence = 0;
        std::atomic<std::uint64_t> TileFrames{0}, CacheHits{0}, Moves{0}, Refined{0};
        Clock::time_point BypassUntil{}, LastVideo{}, FirstPatch{};
        GstClockTime LastSubmitted = GST_CLOCK_TIME_NONE;
        std::uint64_t LastCapture = GST_BUFFER_OFFSET_NONE;
        unsigned Moving = 0;
        unsigned MotionBackoff = 0;
        std::mutex Mutex;
        // 只归编码缓冲的单个串行 pad 回调。读映射及超大帧的计算均在锁外完成。
        RegionPicture Incoming;
        RegionPicture Base;
        std::uint32_t Sequence = 0, Acknowledged = 0;
        Clock::time_point PauseRegionsUntil{};
        GstClockTime BaseTime = GST_CLOCK_TIME_NONE;
        std::size_t VideoBytes = 0;
        // PTS is local to each pipeline. Only the slice identity goes over the wire.
        struct PictureSlot
        {
            GstClockTime Pts = GST_CLOCK_TIME_NONE;
            RegionPicture Picture;
        };
        std::array<PictureSlot, 16> Decoding{};
        unsigned Write = 0;
    };
} // namespace lr::media::detail
