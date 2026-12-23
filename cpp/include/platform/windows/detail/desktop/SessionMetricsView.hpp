#pragma once

/** @file
 * @brief 标题栏和离屏验收共用的数值、图标、字体与紧凑布局。
 */
#include <platform/windows/Desktop.hpp>
#include <platform/windows/detail/SessionStyle.hpp>

#include <array>
#include <string>

namespace lr::windows::detail
{
    /** @brief 帧率、视频码率、往返延迟、估算用量、实际累计。 */
    using MetricLabels = std::array<std::wstring, 5>;
    [[nodiscard]] auto MetricText(const SessionMetrics& Metrics, bool Compact = false) -> MetricLabels;

    /** @brief 在当前预乘画布绘制完整可见项，返回实际绘制的指标数。 */
    auto PaintMetrics(GlassSurface& Canvas, const SessionMetrics& Metrics, const SessionPalette& Colors,
        HWND Owner, HFONT Face, int Dpi) -> unsigned;
}
