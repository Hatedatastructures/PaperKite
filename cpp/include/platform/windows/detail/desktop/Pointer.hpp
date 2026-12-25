#pragma once

#include <base/Input.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <utility>

namespace lr::windows::detail
{
    /** @brief 触控生成的鼠标消息不打断手势。实体鼠标接手时先释放中断的触点。 */
    [[nodiscard]] inline auto IgnoreMouse(bool FromTouch, std::uint32_t Extra, const TouchGesture& Touch,
        auto&& Release) -> bool
    {
        if (FromTouch || (Extra & 0xffffff80u) == 0xff515780u)
        {
            return true;
        }
        if (Touch.Active())
        {
            Release();
        }
        return false;
    }

    /** @brief 单线程窗口的最新有效坐标。失焦时与输入代次一起清空。 */
    struct PointerMoves
    {
        std::optional<Input> Pending;
        Clock::time_point LastEmit{};
        bool Posted = false;

        /** @return 需要立即发送时返回真。排队中的下一条鼠标消息可能在画面外，不能代替冲刷。 */
        [[nodiscard]] auto Queue(Input Move, Clock::time_point Now, auto&& Post) -> bool
        {
            Pending = Move;
            if (Now - LastEmit >= std::chrono::milliseconds(1))
            {
                return true;
            }
            if (!Posted)
            {
                Posted = Post();
            }
            return !Posted;
        }

        /** @brief 同步冲刷不撤回已投递的通知。旧代次的通知不能消费新点。 */
        [[nodiscard]] auto OnMessage(bool Current) -> bool
        {
            return Current && std::exchange(Posted, false) && Pending.has_value();
        }
    };

    /**
     * @brief 计算文档模式视口（适应窗口 vs 1:1 原像素 + 光标跟随平移）（V3.7）。
     * @param Client 本地客户区矩形。
     * @param FrameW 远端帧像素宽。
     * @param FrameH 远端帧像素高。
     * @param OneToOne 是否启用 1:1 原始像素缩放。
     * @param CursorNormX 光标归一化横坐标（0..65535）。
     * @param CursorNormY 光标归一化纵坐标（0..65535）。
     * @return 渲染目标矩形；帧大于视口时 X/Y 可为负值表示裁切平移偏移。
     */
    [[nodiscard]] inline auto ComputeDocumentViewport(Rect Client, unsigned FrameW, unsigned FrameH,
        bool OneToOne, int CursorNormX, int CursorNormY) noexcept
        -> Rect
    {
        if (!OneToOne || FrameW == 0 || FrameH == 0 || Client.Width <= 0 || Client.Height <= 0)
        {
            return FitVideo(Client, FrameW, FrameH);
        }
        const int Fw = static_cast<int>(FrameW);
        const int Fh = static_cast<int>(FrameH);
        const int ClampX = CursorNormX < 0 ? 0 : (CursorNormX > 65535 ? 65535 : CursorNormX);
        const int ClampY = CursorNormY < 0 ? 0 : (CursorNormY > 65535 ? 65535 : CursorNormY);
        int OffsetX = (Client.Width - Fw) / 2;
        int OffsetY = (Client.Height - Fh) / 2;
        if (Fw > Client.Width)
        {
            const int MaxPanX = Fw - Client.Width;
            OffsetX = -((MaxPanX * ClampX) / 65535);
        }
        if (Fh > Client.Height)
        {
            const int MaxPanY = Fh - Client.Height;
            OffsetY = -((MaxPanY * ClampY) / 65535);
        }
        return {Client.X + OffsetX, Client.Y + OffsetY, Fw, Fh};
    }

    /** @brief 按远端画面分辨率与工作区计算无黑边初始窗口尺寸（不添加额外留边）。 */
    [[nodiscard]] inline auto ComputeInitialWindowSize(unsigned SourceW, unsigned SourceH,
        int FrameW, int FrameH, int WorkW, int WorkH, int MinW, int MinH) noexcept
        -> std::pair<int, int>
    {
        if (!SourceW || !SourceH || WorkW <= FrameW || WorkH <= FrameH)
        {
            return {0, 0};
        }
        const int LimitW = static_cast<int>(std::min(SourceW, static_cast<unsigned>(WorkW - FrameW)));
        const int LimitH = static_cast<int>(std::min(SourceH, static_cast<unsigned>(WorkH - FrameH)));
        const auto Video = FitVideo({0, 0, LimitW, LimitH}, SourceW, SourceH);
        const int Width = std::clamp(Video.Width + FrameW, std::min(MinW, WorkW), WorkW);
        const int Height = std::clamp(Video.Height + FrameH, std::min(MinH, WorkH), WorkH);
        return {Width, Height};
    }
} // namespace lr::windows::detail
