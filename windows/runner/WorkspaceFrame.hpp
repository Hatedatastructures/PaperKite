/**
 * @file WorkspaceFrame.hpp
 * @brief 根据显示器物理工作区和有效 DPI 计算 Windows 主窗口外框。
 */
#pragma once

#include <windows.h>

#include <algorithm>

namespace lr::windows::detail
{
    /// 首次打开居中，移动后尽量保留左上角。计算只使用传入的屏幕坐标，不读取桌面状态。
    /// @param Work 目标显示器扣除任务栏后的物理工作区。
    /// @param Dpi 目标显示器的有效 DPI，零值回退到 96。
    /// @param Anchor 可选的系统建议外框或当前外框，仅在调用中借用。
    /// @return 留在目标工作区内的主窗口物理外框。
    [[nodiscard]] constexpr auto WorkspaceFrame(const RECT& Work, UINT Dpi,
        const RECT* Anchor = nullptr) noexcept
        -> RECT
    {
        constexpr double WidthDip = 920;
        constexpr double HeightDip = 680;
        const auto Width = std::max(1L, Work.right - Work.left);
        const auto Height = std::max(1L, Work.bottom - Work.top);
        if (!Dpi)
        {
            Dpi = 96;
        }
        const auto DpiScale = Dpi / 96.0;
        const auto Round = [](double Pixels) { return static_cast<LONG>(Pixels + 0.5); };

        // 两轴均超过 2560×1440 DIP 时吸收超出比例的四分之一，最多增大 20%。
        const auto Capacity = std::min(Width / 2560.0, Height / 1440.0);
        const auto Preferred = DpiScale + std::clamp((Capacity - DpiScale) / 4, 0.0, DpiScale * 0.2);
        const auto Margin = std::min(Round(16 * DpiScale), std::min(Width, Height) / 50);
        const auto AvailableWidth = Width - 2 * Margin;
        const auto AvailableHeight = Height - 2 * Margin;
        const auto Scale = std::min({Preferred, AvailableWidth / WidthDip, AvailableHeight / HeightDip});

        // 通常保持 23:17。极窄或极矮时另一轴尽量保留 Flutter 紧凑布局所需的 500×410 DIP。
        const auto Cx = std::min(AvailableWidth, Round(std::max(WidthDip * Scale, 500 * DpiScale)));
        const auto Cy = std::min(AvailableHeight, Round(std::max(HeightDip * Scale, 410 * DpiScale)));
        auto X = Work.left + (Width - Cx) / 2;
        auto Y = Work.top + (Height - Cy) / 2;
        if (Anchor)
        {
            X = std::clamp(Anchor->left, Work.left + Margin, Work.left + Width - Margin - Cx);
            Y = std::clamp(Anchor->top, Work.top + Margin, Work.top + Height - Margin - Cy);
        }
        return {X, Y, X + Cx, Y + Cy};
    }
} // namespace lr::windows::detail
