#pragma once

/** @file
 * @brief 将已解析的桌面控制中心菜单行绘制到预乘画布，窗口和离屏测试共用绘制路径。
 */

#include <platform/windows/detail/SessionIcons.hpp>

namespace lr::windows::detail
{
    struct MenuRow
    {
        const wchar_t* Label;
        const wchar_t* Detail = L"";
        SessionIcon Icon = SessionIcon::None;
        bool OpensMenu = false;
        bool Checked = false;
        bool Highlighted = false;
        bool Danger = false;
        bool Pressed = false;
        bool Enabled = true;
        bool Centered = false;
    };

    /** @brief 一行独立绘制。外部决定命中、选择和键盘焦点，画布已采样所属菜单的背景。 */
    inline auto DrawMenuRow(GlassSurface& Canvas, const MenuRow& Row, const SessionPalette& Colors,
        UINT Dpi, HFONT Font, HFONT SmallFont, bool Secondary, HWND Owner = nullptr)
        -> void
    {
        if (!Canvas.MemDc)
        {
            return;
        }
        const auto Px = [Dpi](int Dip) { return MulDiv(Dip, static_cast<int>(Dpi ? Dpi : 96), 96); };
        const RECT Card{0, 0, Canvas.Width, Canvas.Height};
        if (Row.Highlighted)
        {
            HighlightRow(Canvas, Card, static_cast<float>(Px(4)), Colors, Row.Pressed, Row.Danger);
        }
        const auto Ink = Colors.RowInk(Row.Highlighted,
            !Row.Enabled ? Colors.Disabled : Row.Danger ? MenuDanger(Colors, Row.Highlighted) : Colors.Text);
        const auto Muted = Row.Enabled ? MenuSecondary(Colors, Row.Highlighted)
                                       : Colors.RowInk(Row.Highlighted, Colors.Disabled);
        const auto Accent = !Row.Enabled || Row.Danger || Colors.Contrast ? Ink : Colors.Accent;
        const auto Small = SmallFont ? SmallFont : Font;
        constexpr UINT Line = DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS;
        if (Row.Centered)
        {
            Canvas.RenderText(Owner, Small, Row.Label, Card, Ink, Line | DT_CENTER);
            return;
        }
        RECT Text{Px(Secondary || Row.Icon != SessionIcon::None ? 36 : 10), 0,
            Canvas.Width - Px(10), Canvas.Height};
        if (Row.Icon != SessionIcon::None)
        {
            const RECT Mark{Px(10), 0, Px(26), Canvas.Height};
            SessionMark(Canvas, Mark, Px(16)).Draw(Row.Icon, Row.Danger ? Ink : Muted, Accent);
        }
        else if (Row.Checked)
        {
            Canvas.FillCircle(static_cast<float>(Px(18)), Canvas.Height * 0.5f, static_cast<float>(Px(2)), Muted);
        }
        if (Row.OpensMenu && Row.Enabled)
        {
            const RECT Arrow{Text.right - Px(12), 0, Text.right, Canvas.Height};
            SessionMark(Canvas, Arrow, Px(16)).Draw(SessionIcon::Chevron, Muted, Muted);
            Text.right = Arrow.left - Px(4);
        }
        if (Row.Detail && *Row.Detail)
        {
            const auto Measure = [&](HFONT Face, const wchar_t* Value)
            {
                const auto Old = Face ? SelectObject(Canvas.MemDc, Face) : nullptr;
                SIZE Size{};
                GetTextExtentPoint32W(Canvas.MemDc, Value, lstrlenW(Value), &Size);
                if (Old)
                {
                    SelectObject(Canvas.MemDc, Old);
                }
                return static_cast<int>(Size.cx);
            };
            const int Available = std::max(0L, Text.right - Text.left - Px(8));
            const int LabelWidth = std::min(Measure(Font, Row.Label), Available * 3 / 5);
            const int Width = std::min(Measure(Small, Row.Detail), Available - LabelWidth);
            const RECT Box{Text.right - Width, 0, Text.right, Canvas.Height};
            Canvas.RenderText(Owner, Small, Row.Detail, Box, Muted, Line | DT_RIGHT);
            Text.right = Box.left - Px(8);
        }
        Canvas.RenderText(Owner, Font, Row.Label, Text, Ink, Line | DT_LEFT);
    }
} // namespace lr::windows::detail
