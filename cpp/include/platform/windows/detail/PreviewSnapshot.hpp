#pragma once

/** @file
 * @brief 监控墙只读缩略图采样器，限制分辨率、帧率与单帧字节预算。
 */

#include <base/Protocol.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace lr::windows
{
    /** @brief 单次监控墙缩略图采样结果。 */
    struct PreviewFrame
    {
        std::uint64_t CapturedAtEpochMs = 0;
        std::uint16_t Width = 0;
        std::uint16_t Height = 0;
        Bytes JpegBytes;
    };

    /** @brief 壁纸采样档；Compact 保留小图，Detail 保留设备封面，Native 按原尺寸和宽高比适配预算。 */
    enum class WallpaperSize
    {
        Compact,
        Detail,
        Native,
    };

    /** @brief 管理带帧率预算的桌面只读缩略图采样，避免影响前台会话带宽。 */
    class PreviewSampler
    {
    public:
        static constexpr std::uint16_t MaxWidth = 480;
        static constexpr std::uint16_t MaxHeight = 270;
        static constexpr std::uint16_t WallpaperWidth = 960;
        static constexpr std::uint16_t WallpaperHeight = 540;
        static constexpr std::size_t MaxPayloadBytes = 40 * 1024;
        static constexpr std::uint16_t DetailWidth = 1920;
        static constexpr std::uint16_t DetailHeight = 1080;
        static constexpr std::size_t DetailBytes = 512 * 1024;
        static constexpr std::uint16_t NativeWidth = 8192;
        static constexpr std::uint16_t NativeHeight = 8192;
        static constexpr std::uint64_t NativePixels = 32u * 1024 * 1024;
        static constexpr std::size_t NativeBytes = 8u * 1024 * 1024;
        // 高清扩展仍使用同一个只读壁纸命令，不扩大控制帧全局上限。
        static constexpr std::size_t HeaderBytes = 12;
        static constexpr std::size_t ChunkBytes = 40 * 1024;
        static constexpr std::uint8_t Unchanged = 1;
        static_assert(ChunkBytes + 4 <= MaxMessage);
        static constexpr auto MinInterval = std::chrono::milliseconds(1000);

        /** @brief 构造小图采样器；桌面采样和默认壁纸尺寸与旧版一致。 */
        PreviewSampler() = default;
        /** @param Size 指定 CaptureWallpaper 和 LoadWallpaper 共用的壁纸采样档。 */
        explicit PreviewSampler(WallpaperSize Size) : WallpaperSize_(Size) {}
        /** @brief 采样当前桌面缩略图；若受预算节流则复用最近缓存帧，隐私或桌面不可用时返回空。 */
        [[nodiscard]] auto Capture(bool PrivacyActive, bool DesktopReady) -> std::optional<PreviewFrame>;
        /** @brief 采样主机当前壁纸；Native 仅移除元信息、必要时等比适配，不暴露窗口内容。 */
        [[nodiscard]] auto CaptureWallpaper() -> std::optional<PreviewFrame>;
        /** @brief 只解码本机系统 API 或隔离测试指定的图片。Native 的 JpegBytes 可为去除元信息的 JPEG 或无元信息 PNG。路径永不来自远端。 */
        [[nodiscard]] auto LoadWallpaper(const std::wstring& Path) -> std::optional<PreviewFrame>;
        /** @brief 纯色桌面也用同一缩略图协议，颜色按 Win32 COLORREF 排列。 */
        [[nodiscard]] static auto SolidWallpaper(std::uint32_t Color) -> std::optional<PreviewFrame>;
        /** @brief 清空缓存缩略图（撤销授权或断开后立即调用）。 */
        auto Clear() -> void;

    private:
        WallpaperSize WallpaperSize_ = WallpaperSize::Compact;
        std::optional<PreviewFrame> Cached_;
        std::chrono::steady_clock::time_point LastSample_{};
        std::optional<PreviewFrame> CachedWallpaper_;
        std::wstring CachedWallpaperKey_;
        std::uint64_t CachedWallpaperMtime_ = 0;
        std::uint64_t CachedFileId_ = 0;
        std::uint32_t CachedFileSize_ = 0;
    };

    /** @brief 8 字节时间戳、两项各 2 字节的宽高和编码图像。仅协商原尺寸的壁纸允许 PNG。 */
    [[nodiscard]] auto EncodePreviewFrame(const PreviewFrame& Frame) -> Bytes;
}
