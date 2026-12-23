#pragma once

/** @file
 * @brief 电脑与手机会话共用的线框图标。在已有预乘色画布上绘制，不创建 GDI 对象。
 */

#include "SessionStyle.hpp"

#include <initializer_list>

namespace lr::windows::detail
{
    /** @brief 语义图标与窗口命令、字体码点相互独立。 */
    enum class SessionIcon
    {
        None,
        Controls,
        Display,
        AddDisplay,
        Phone,
        Tablet,
        Picture,
        Window,
        Audio,
        Muted,
        Shield,
        Keyboard,
        More,
        Expand,
        Collapse,
        Power,
        Clipboard,
        Folder,
        Info,
        Rate,
        Apps,
        Refresh,
        Chevron,
        Microphone,
        View,
        Camera,
        Recording,
        Stop,
        Resize,
        Copy,
        Send,
        Pointer
    };

    /** @brief 16 单位图标网格，按目标尺寸缩放线宽和圆角；允许在滚动行边界裁切。 */
    class SessionMark
    {
    public:
        SessionMark(GlassSurface& Surface, RECT Bounds, int Size)
            : Surface_(Surface)
            , Scale_(std::max(Size, 1) / 16.f)
            , Left_((Bounds.left + Bounds.right - Size) * .5f)
            , Top_((Bounds.top + Bounds.bottom - Size) * .5f)
            , Stroke_(std::max(1.f, 1.05f * Scale_))
        {
        }

        /** @brief 主轮廓与强调部分可以同色，适配禁用、高对比度和危险操作。 */
        auto Draw(SessionIcon Id, COLORREF Ink, COLORREF Accent) const noexcept -> void
        {
            switch (Id)
            {
            case SessionIcon::Controls:
                Path(Ink, {{1.5, 5}, {4, 5}});
                Path(Ink, {{8, 5}, {14.5, 5}});
                Path(Ink, {{1.5, 11}, {8, 11}});
                Path(Ink, {{12, 11}, {14.5, 11}});
                Frame(4, 3, 8, 7, 2, Accent);
                Frame(8, 9, 12, 13, 2, Ink);
                break;
            case SessionIcon::Display:
            case SessionIcon::AddDisplay:
                Frame(1, 2, 15, 11.5, 1.6f, Ink);
                Path(Ink, {{8, 11.5}, {8, 14}});
                Path(Ink, {{5, 14}, {11, 14}});
                if (Id == SessionIcon::AddDisplay)
                {
                    Path(Accent, {{5.5, 6.75}, {10.5, 6.75}});
                    Path(Accent, {{8, 4.25}, {8, 9.25}});
                }
                else
                {
                    Path(Accent, {{4, 9}, {12, 9}});
                }
                break;
            case SessionIcon::Phone:
            case SessionIcon::Tablet:
            {
                const float Pad = Id == SessionIcon::Tablet ? 2.f : 3.5f;
                Frame(Pad, 1, 16 - Pad, 15, 1.75f, Ink);
                Path(Accent, {{6.75, 12.5}, {9.25, 12.5}});
                break;
            }
            case SessionIcon::Picture:
                Frame(1, 2, 15, 14, 1.8f, Ink);
                Dot(5, 5.5f, 1.2f, Accent);
                Path(Ink, {{1.5, 12}, {5.5, 8.5}, {8, 11}});
                Path(Accent, {{8, 11}, {11.5, 7}, {14.5, 10}});
                break;
            case SessionIcon::Window:
                Frame(1, 2, 15, 14, 1.8f, Ink);
                Path(Ink, {{1, 5.5}, {15, 5.5}});
                Path(Accent, {{4, 3.75}, {6.5, 3.75}});
                break;
            case SessionIcon::Audio:
            case SessionIcon::Muted:
                Path(Ink, {{1.5, 5.5}, {4, 5.5}, {8, 2.5}, {8, 13.5}, {4, 10.5}, {1.5, 10.5}, {1.5, 5.5}});
                if (Id == SessionIcon::Audio)
                {
                    Path(Accent, {{10.5, 6}, {11.25, 7.2f}, {11.25, 8.8f}, {10.5, 10}});
                    Path(Accent, {{12.5, 4}, {13.75, 5.75}, {14.25, 8}, {13.75, 10.25}, {12.5, 12}});
                }
                else
                {
                    Path(Accent, {{10.75, 6.25}, {14.25, 9.75}});
                    Path(Accent, {{10.75, 9.75}, {14.25, 6.25}});
                }
                break;
            case SessionIcon::Shield:
                Path(Ink, {{8, 1}, {14, 3.25}, {14, 7.5}, {13.25, 10.25}, {11.25, 12.75}, {8, 15},
                    {4.75, 12.75}, {2.75, 10.25}, {2, 7.5}, {2, 3.25}, {8, 1}});
                Path(Accent, {{5.25, 7.5}, {7.25, 9.5}, {11, 5.75}});
                break;
            case SessionIcon::Keyboard:
                Frame(1, 3, 15, 13, 1.75f, Ink);
                for (float Y : {6.f, 8.35f})
                {
                    for (float X : {3.5f, 6.5f, 9.5f, 12.5f})
                    {
                        Dot(X, Y, .62f, Ink);
                    }
                }
                Path(Accent, {{5.5, 10.75}, {10.5, 10.75}});
                break;
            case SessionIcon::More:
                Dot(2.5f, 8, 1.2f, Ink);
                Dot(8, 8, 1.2f, Ink);
                Dot(13.5f, 8, 1.2f, Ink);
                break;
            case SessionIcon::Chevron:
                Path(Ink, {{6, 4}, {10, 8}, {6, 12}});
                break;
            case SessionIcon::None:
                break;
            default:
                DrawAction(Id, Ink, Accent);
                break;
            }
        }

    private:
        struct Point
        {
            float X;
            float Y;
        };

        auto DrawAction(SessionIcon Id, COLORREF Ink, COLORREF Accent) const noexcept -> void
        {
            switch (Id)
            {
            case SessionIcon::Expand:
            case SessionIcon::Collapse:
            {
                const float A = Id == SessionIcon::Expand ? 2.f : 5.5f;
                const float B = 7.5f - A;
                Path(Ink, {{A, B}, {A, A}, {B, A}});
                Path(Accent, {{16 - A, B}, {16 - A, A}, {16 - B, A}});
                Path(Ink, {{A, 16 - B}, {A, 16 - A}, {B, 16 - A}});
                Path(Ink, {{16 - A, 16 - B}, {16 - A, 16 - A}, {16 - B, 16 - A}});
                break;
            }
            case SessionIcon::Power:
                Path(Ink, {{4.5, 3.5}, {2.75, 5.5}, {2, 8.5}, {2.75, 11.25}, {5, 13.5}, {8, 14.25},
                    {11, 13.5}, {13.25, 11.25}, {14, 8.5}, {13.25, 5.5}, {11.5, 3.5}});
                Path(Ink, {{8, 1.5}, {8, 8}});
                break;
            case SessionIcon::Clipboard:
                Path(Ink, {{5, 3}, {3, 3}, {2.5, 3.5}, {2.5, 14}, {3, 14.5}, {13, 14.5}, {13.5, 14},
                    {13.5, 3.5}, {13, 3}, {11, 3}});
                Frame(5, 1, 11, 4.5f, 1, Accent);
                Path(Ink, {{5.5, 8}, {10.5, 8}});
                Path(Ink, {{5.5, 11}, {9, 11}});
                break;
            case SessionIcon::Folder:
                Path(Ink, {{1, 5}, {1, 3.5}, {2, 2.5}, {6, 2.5}, {8, 4.5}, {14, 4.5}, {15, 5.5},
                    {15, 12.5}, {14, 13.5}, {2, 13.5}, {1, 12.5}, {1, 5}});
                Path(Accent, {{1, 6.5}, {15, 6.5}});
                break;
            case SessionIcon::Info:
                Frame(1.5f, 1.5f, 14.5f, 14.5f, 6.5f, Ink);
                Dot(8, 4.75f, .85f, Accent);
                Path(Accent, {{8, 7.5}, {8, 11.25}});
                break;
            case SessionIcon::Rate:
                Path(Ink, {{1, 8}, {4, 8}, {6.5, 2}, {9.5, 14}, {12, 8}, {15, 8}});
                Path(Accent, {{6.5, 2}, {9.5, 14}});
                break;
            case SessionIcon::Apps:
                Frame(2, 2, 6.5f, 6.5f, 1.4f, Ink);
                Frame(9.5f, 2, 14, 6.5f, 1.4f, Accent);
                Frame(2, 9.5f, 6.5f, 14, 1.4f, Ink);
                Frame(9.5f, 9.5f, 14, 14, 1.4f, Ink);
                break;
            case SessionIcon::Refresh:
                Path(Ink, {{14.5, 8.5}, {13.5, 11.5}, {11.25, 13.5}, {8, 14.5}, {4.75, 13.5}, {2.5, 11},
                    {1.5, 8}, {2.5, 4.75}, {5, 2.5}, {8, 1.5}, {11.25, 2.5}, {14, 5.5}});
                Path(Accent, {{10, 5.5}, {14, 5.5}, {14, 1.5}});
                break;
            case SessionIcon::Microphone:
                Frame(5.5f, 1, 10.5f, 9.5f, 2.5f, Ink);
                Path(Accent, {{3, 7}, {3.5, 9.5}, {5.5, 11.5}, {8, 12}, {10.5, 11.5}, {12.5, 9.5}, {13, 7}});
                Path(Ink, {{8, 12}, {8, 15}});
                break;
            case SessionIcon::View:
                Path(Ink, {{1, 8}, {3, 5.5}, {5.5, 3.75}, {8, 3.25}, {10.5, 3.75}, {13, 5.5}, {15, 8},
                    {13, 10.5}, {10.5, 12.25}, {8, 12.75}, {5.5, 12.25}, {3, 10.5}, {1, 8}});
                Dot(8, 8, 2.2f, Accent);
                break;
            case SessionIcon::Camera:
                Path(Ink, {{1, 5}, {2, 4}, {4.5, 4}, {6, 2}, {10, 2}, {11.5, 4}, {14, 4}, {15, 5},
                    {15, 13}, {14, 14}, {2, 14}, {1, 13}, {1, 5}});
                Frame(5.25f, 5.75f, 10.75f, 11.25f, 2.75f, Accent);
                break;
            case SessionIcon::Recording:
                Frame(1, 3, 10.5f, 13, 1.75f, Ink);
                Path(Accent, {{10.5, 6.5}, {15, 4}, {15, 12}, {10.5, 9.5}});
                break;
            case SessionIcon::Stop:
                Frame(2, 2, 14, 14, 2, Ink);
                break;
            case SessionIcon::Resize:
                Frame(1, 5.5f, 10.5f, 15, 1.75f, Ink);
                Path(Accent, {{10, 1.5}, {14.5, 1.5}, {14.5, 6}});
                Path(Accent, {{8, 8}, {14.5, 1.5}});
                break;
            case SessionIcon::Copy:
                Frame(1.5f, 5.5f, 10.5f, 14.5f, 1.5f, Ink);
                Path(Accent, {{5.5, 3}, {5.5, 2.5}, {6.5, 1.5}, {13.5, 1.5}, {14.5, 2.5}, {14.5, 9.5},
                    {13.5, 10.5}, {13, 10.5}});
                break;
            case SessionIcon::Send:
                Path(Ink, {{1.5, 6.5}, {14.5, 1.5}, {9.5, 14.5}, {7, 9}, {1.5, 6.5}});
                Path(Accent, {{7, 9}, {14.5, 1.5}});
                break;
            case SessionIcon::Pointer:
                Path(Ink, {{2, 2}, {14, 7}, {9, 9}, {7, 14}, {2, 2}});
                Path(Accent, {{9, 9}, {14, 14}});
                break;
            default:
                break;
            }
        }

        auto Path(COLORREF Color, std::initializer_list<Point> Points) const noexcept -> void
        {
            const auto* Previous = Points.begin();
            for (const auto* Next = Previous + 1; Next != Points.end(); ++Next)
            {
                Surface_.StrokeLine(Left_ + Previous->X * Scale_, Top_ + Previous->Y * Scale_,
                    Left_ + Next->X * Scale_, Top_ + Next->Y * Scale_, Stroke_, Color);
                Previous = Next;
            }
        }

        auto Dot(float X, float Y, float Radius, COLORREF Color) const noexcept -> void
        {
            Surface_.FillCircle(Left_ + X * Scale_, Top_ + Y * Scale_, Radius * Scale_, Color);
        }

        // 在圆角矩形轮廓两侧各取半个线宽，保留内部已合成的背景与透明度。
        auto Frame(float L, float T, float R, float B, float Radius, COLORREF Color) const noexcept -> void
        {
            const float Cx = Left_ + (L + R) * .5f * Scale_;
            const float Cy = Top_ + (T + B) * .5f * Scale_;
            const float HalfW = (R - L) * .5f * Scale_;
            const float HalfH = (B - T) * .5f * Scale_;
            const float Corner = Radius * Scale_;
            const float Band = (Stroke_ + 1) * .5f;
            const int X0 = static_cast<int>(std::floor(Cx - HalfW - Band));
            const int X1 = static_cast<int>(std::ceil(Cx + HalfW + Band));
            const int Y0 = static_cast<int>(std::floor(Cy - HalfH - Band));
            const int Y1 = static_cast<int>(std::ceil(Cy + HalfH + Band));
            for (int Y = Y0; Y < Y1; ++Y)
            {
                const float Dy = std::abs(Y + .5f - Cy) - HalfH + Corner;
                for (int X = X0; X < X1; ++X)
                {
                    const float Dx = std::abs(X + .5f - Cx) - HalfW + Corner;
                    const float Distance = Dx > 0 && Dy > 0 ? std::sqrt(Dx * Dx + Dy * Dy) : std::max(Dx, Dy);
                    const float Coverage = std::clamp(Band - std::abs(Distance - Corner), 0.f, 1.f);
                    Surface_.BlendPixel(X, Y, Color, static_cast<std::uint8_t>(Coverage * 255.f + .5f));
                }
            }
        }

        GlassSurface& Surface_;
        float Scale_;
        float Left_;
        float Top_;
        float Stroke_;
    };
} // namespace lr::windows::detail
