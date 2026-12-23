#pragma once

/** @file
 * @brief 用内存底图验证控制中心的真实 GDI 绘制结果。设置 PAPERKITE_MENU_PREVIEW_DIR 后，
 * 运行 lr_win_input_tests 会额外输出浅色和深色 BMP。底图、雾化、阴影均为离线模拟。
 */

#include <platform/windows/detail/desktop/MenuRow.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <span>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace MenuPreview
{
    namespace Style = lr::windows::detail;
    using Style::GlassSurface;
    using Style::MenuRow;
    using Icon = Style::SessionIcon;

    inline constexpr int Dpi = 144;

    constexpr auto Px(int Dip)
        -> int
    {
        return (Dip * Dpi + 48) / 96;
    }

    /** @brief 不依赖本机主题和桌面。用高斯阶跃函数模拟一组色带被模糊后的结果。 */
    inline auto Backdrop(int X, int Y, bool Dark, bool Blurred)
        -> COLORREF
    {
        const auto Transition = [Blurred](double Distance)
        {
            return Blurred ? 0.5 * (1.0 + std::erf(Distance / (1.414214 * Px(18))))
                           : (Distance >= 0 ? 1.0 : 0.0);
        };
        const auto Sky = Transition(Y - Px(76));
        const auto Blue = Transition(Y + X * 0.44 - Px(388));
        const auto Deep = Transition(Y + X * 0.36 - Px(472));
        const auto Channel = [&](double Top, double Light, double Middle, double Bottom)
        {
            const auto Color = std::lerp(std::lerp(std::lerp(Top, Light, Sky), Middle, Blue), Bottom, Deep);
            return static_cast<int>(std::lround(Dark ? Color * 0.64 : Color));
        };
        return RGB(Channel(246, 143, 23, 10), Channel(250, 183, 155, 46), Channel(253, 210, 250, 168));
    }

    /** @brief 以无系统加色的模糊底图做最坏情况验证，避免额外模拟一层白雾掩盖过度透明。 */
    inline auto Composite(std::uint32_t Pixel, COLORREF Base)
        -> COLORREF
    {
        const int Alpha = Pixel >> 24;
        const auto Channel = [&](int Shift, int Ambient)
        {
            return ((Pixel >> Shift) & 255) + (Ambient * (255 - Alpha) + 127) / 255;
        };
        return RGB(Channel(16, GetRValue(Base)), Channel(8, GetGValue(Base)), Channel(0, GetBValue(Base)));
    }

    inline auto Luminance(COLORREF Color) -> double
    {
        const auto Linear = [](BYTE Channel)
        {
            const double Value = Channel / 255.0;
            return Value <= 0.04045 ? Value / 12.92 : std::pow((Value + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * Linear(GetRValue(Color)) + 0.7152 * Linear(GetGValue(Color)) +
            0.0722 * Linear(GetBValue(Color));
    }

    /** @brief 检查主次文字、退出操作在各交互状态下的最小前景对比度，包含最暗和最亮背板。 */
    inline auto CheckContrast(const Style::SessionPalette& Colors) -> double
    {
        double Minimum = 21;
        for (const auto Ambient : {0x000000, 0xFFFFFF, 0x0081FF, 0x00FFFF, 0xE50036, 0xFFED00})
        {
            for (const bool Danger : {false, true})
            {
                for (int State = 0; State < 3; ++State)
                {
                    GlassSurface Row(nullptr, 30, 30, Style::MenuBackground(Colors, true));
                    if (!Row.Pixels)
                    {
                        throw std::runtime_error("contrast test surface");
                    }
                    if (State)
                    {
                        Style::HighlightRow(Row, {0, 0, 30, 30}, 4, Colors, State == 2, Danger);
                    }
                    const auto Base = Composite(Row.Pixels[15 * Row.Stride + 15], Style::Tint(Ambient));
                    const auto Face = Luminance(Base);
                    for (const auto Ink : {Danger ? Style::MenuDanger(Colors, State != 0) : Colors.Text,
                             Style::MenuSecondary(Colors, State != 0)})
                    {
                        const auto Text = Luminance(Ink);
                        const auto Ratio = (std::max(Text, Face) + 0.05) / (std::min(Text, Face) + 0.05);
                        Minimum = std::min(Minimum, Ratio);
                        if (Ratio < 4.5)
                        {
                            throw std::runtime_error("menu text contrast below 4.5:1");
                        }
                    }
                }
            }
        }
        return Minimum;
    }

    /** @brief 每行通过正式的 DrawMenuRow 和 SRCCOPY 写入另一张 DIB，覆核文字、透明度及行间连续性。 */
    inline auto DrawPanel(GlassSurface* Target, int Left, int Top, int DipWidth, bool Secondary,
        std::span<const MenuRow> Rows, const Style::SessionPalette& Colors, bool Dark, bool Glass,
        HFONT Font, HFONT Small, std::size_t FirstDivider = 4)
        -> void
    {
        constexpr int Pad = Px(6), Step = Px(34) + Px(2);
        const int W = Px(DipWidth);
        const int H = Pad * 2 + static_cast<int>(Rows.size()) * Step - Px(2) + (Secondary ? 2 : 1) * Px(7);
        const auto Background = Style::MenuBackground(Colors, Glass);
        GlassSurface Panel(nullptr, W, H, Background);
        if (!Panel.Pixels)
        {
            throw std::runtime_error("menu preview surface");
        }
        int Y = Pad;
        for (std::size_t I = 0; I < Rows.size(); ++I)
        {
            if (Secondary ? I == FirstDivider || I + 1 == Rows.size() : I == 7)
            {
                Y += Px(7);
                Style::MenuDivider(Panel, Px(5), Y - Px(5), Colors);
            }
            GlassSurface Row(nullptr, W - 2 * Pad, Px(34), Background);
            if (!Row.Pixels)
            {
                throw std::runtime_error("menu preview row");
            }
            Style::DrawMenuRow(Row, Rows[I], Colors, Dpi, Font, Small, Secondary);
            Row.BlitTo(Panel.MemDc, Pad, Y);
            GdiFlush();
            bool Ink = false;
            for (int RowY = 0; RowY < Row.Height; ++RowY)
            {
                const auto* Line = Panel.Pixels + (Y + RowY) * Panel.Stride;
                const auto Alpha = Background.Alpha;
                if (!Rows[I].Highlighted && Line[Pad] != Line[0])
                {
                    throw std::runtime_error("GDI menu blit broke acrylic continuity");
                }
                for (int X = Pad; X < W - Pad; ++X)
                {
                    const auto Pixel = Line[X];
                    const auto A = Pixel >> 24;
                    if (A < Alpha || (Pixel & 255) > A || ((Pixel >> 8) & 255) > A || ((Pixel >> 16) & 255) > A)
                    {
                        throw std::runtime_error("GDI menu text damaged premultiplied alpha");
                    }
                    Ink |= X >= Pad + Px(36) && X < Pad + Px(110) && A >= 240 && Pixel != Line[Pad + Px(30)];
                }
            }
            if (!Ink)
            {
                throw std::runtime_error("missing menu label");
            }
            Y += Step;
        }
        const auto Bottom = Panel.Pixels[(H - 1) * Panel.Stride];
        const auto Blue = Composite(Bottom, RGB(0, 70, 255));
        const auto Warm = Composite(Bottom, RGB(255, 70, 0));
        const int Limit = Glass ? (Dark ? 54 : 41) : 0;
        if (GetBValue(Blue) - GetBValue(Warm) != Limit || GetRValue(Warm) - GetRValue(Blue) != Limit)
        {
            throw std::runtime_error("menu did not follow transparency preference or background hue");
        }
        if (!Target || !Glass)
        {
            return;
        }
        // 圆角、阴影和玻璃底图属于 DWM，离屏图只在这里建模，生产代码不读取窗口像素。
        constexpr int Radius = Px(8);
        const auto Distance = [W, H](int X, int Y)
        {
            const double Dx = std::max(Radius - X - 0.5, X + 0.5 + Radius - W);
            const double Dy = std::max(Radius - Y - 0.5, Y + 0.5 + Radius - H);
            return std::hypot(std::max(0.0, Dx), std::max(0.0, Dy)) + std::min(0.0, std::max(Dx, Dy)) - Radius;
        };
        for (int J = -Px(18); J < H + Px(24); ++J)
        {
            for (int I = -Px(18); I < W + Px(18); ++I)
            {
                const int X = Left + I, ScreenY = Top + J;
                const auto Edge = Distance(I, J);
                if (Edge > 0)
                {
                    const auto D = std::max(0.0, Distance(I, J - Px(5)));
                    Target->BlendPixel(X, ScreenY, 0, static_cast<BYTE>(38 * std::exp(-D * D / 260.0)));
                    continue;
                }
                const auto Pixel = Panel.Pixels[J * Panel.Stride + I];
                const auto Face = Composite(Pixel, Backdrop(X, ScreenY, Dark, true));
                Target->BlendPixel(X, ScreenY, Edge >= -1.0 ? Colors.Edge : Face, 255);
            }
        }
    }

    /** @brief 以自顶向下的 BGRA 格式写入测试画布，忽略复用 DIB 的行尾空间。 */
    inline auto Save(const GlassSurface& Canvas, const std::filesystem::path& Path)
        -> void
    {
        BITMAPINFOHEADER Info{};
        Info.biSize = sizeof(Info);
        Info.biWidth = Canvas.Width;
        Info.biHeight = -Canvas.Height;
        Info.biPlanes = 1;
        Info.biBitCount = 32;
        Info.biSizeImage = static_cast<DWORD>(Canvas.Width * Canvas.Height * 4);
        constexpr DWORD Offset = sizeof(BITMAPFILEHEADER) + sizeof(Info);
        const BITMAPFILEHEADER Header{0x4d42, Offset + Info.biSizeImage, 0, 0, Offset};
        std::ofstream Output(Path, std::ios::binary);
        Output.exceptions(std::ios::failbit | std::ios::badbit);
        Output.write(reinterpret_cast<const char*>(&Header), sizeof(Header));
        Output.write(reinterpret_cast<const char*>(&Info), sizeof(Info));
        for (int Y = 0; Y < Canvas.Height; ++Y)
        {
            Output.write(reinterpret_cast<const char*>(Canvas.Pixels + Y * Canvas.Stride), Canvas.Width * 4);
        }
        Output.close();
    }

    /** @brief 默认在内存验证两级菜单的实色和玻璃模式，只有显式指定目录时才输出预览。 */
    inline auto Verify()
        -> void
    {
        constexpr auto Variable = L"PAPERKITE_MENU_PREVIEW_DIR";
        std::vector<wchar_t> Location(GetEnvironmentVariableW(Variable, nullptr, 0));
        std::filesystem::path Directory;
        if (!Location.empty())
        {
            const auto Size = GetEnvironmentVariableW(Variable, Location.data(), static_cast<DWORD>(Location.size()));
            if (!Size || Size >= Location.size())
            {
                throw std::runtime_error("invalid menu preview directory");
            }
            Directory = Location.data();
            std::filesystem::create_directories(Directory);
        }
        const auto MakeFont = [](int Size)
        {
            return std::unique_ptr<std::remove_pointer_t<HFONT>, decltype(&DeleteObject)>(
                CreateFontW(-Px(Size), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                    OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                    L"Microsoft YaHei UI"), &DeleteObject);
        };
        const auto Font = MakeFont(14), Small = MakeFont(12);
        MenuRow Main[]{
            {L"显示器", L"主显示器", Icon::Display, true},
            {L"画质", L"2560 × 1600", Icon::Picture, true},
            {L"窗口", L"", Icon::Window, true}, {L"声音", L"播放中", Icon::Audio, true},
            {L"安全", L"可操作", Icon::Shield, true}, {L"外设", L"", Icon::Keyboard, true},
            {L"更多", L"", Icon::More, true}, {L"全屏", L"F11", Icon::Expand},
            {.Label = L"退出远控", .Icon = Icon::Power, .Danger = true}};
        constexpr MenuRow Sub[]{
            {.Label = L"标准模式", .Detail = L"默认", .Checked = true}, {L"高帧率模式", L"恒定帧率"},
            {L"兼容模式", L"H.264"}, {L"自定义码率", L"自动", Icon::Rate, true},
            {.Label = L"跟随主控刷新率", .Detail = L"160 帧/秒", .Checked = true},
            {L"144 帧/秒"}, {L"120 帧/秒"}, {L"90 帧/秒"}, {L"60 帧/秒"}, {L"30 帧/秒"}, {L"真彩模式", L"4:4:4"}};
        constexpr MenuRow Display[]{
            {L"匹配主控屏幕", L"3840 × 2160"},
            {.Label = L"跟随被控屏幕", .Detail = L"2560 × 1600", .Checked = true},
            {L"其他分辨率", L"", Icon::Resize, true}, {L"缩放 100%"}, {L"缩放 125%"},
            {.Label = L"缩放 150%（推荐）", .Checked = true}, {L"缩放 175%"}, {L"缩放 200%"},
            {L"其他缩放", L"", Icon::Resize, true}, {L"创建虚拟屏", L"", Icon::AddDisplay}};
        for (const bool Dark : {false, true})
        {
            const auto Colors = Style::SelectSessionPalette(Dark, false, Style::WindowAccents{});
            std::cout << (Dark ? "Dark" : "Light") << " menu minimum contrast over 6 backgrounds: "
                      << CheckContrast(Colors) << ":1\n";
            std::unique_ptr<GlassSurface> Screen;
            if (!Font || !Small)
            {
                throw std::runtime_error("menu preview fonts");
            }
            if (!Directory.empty())
            {
                Screen = std::make_unique<GlassSurface>(nullptr, Px(596), Px(540), false, 0);
                if (!Screen->Pixels)
                {
                    throw std::runtime_error("menu preview background");
                }
            }
            for (const bool ShowDisplay : {false, true})
            {
                Main[0].Highlighted = ShowDisplay;
                Main[1].Highlighted = !ShowDisplay;
                if (Screen)
                {
                    for (int Y = 0; Y < Screen->Height; ++Y)
                    {
                        for (int X = 0; X < Screen->Width; ++X)
                        {
                            Screen->BlendPixel(X, Y, Backdrop(X, Y, Dark, false), 255);
                        }
                    }
                }
                for (const bool Glass : {false, true})
                {
                    DrawPanel(Screen.get(), Px(39), Px(40), 236, false, Main, Colors, Dark, Glass,
                        Font.get(), Small.get());
                    const std::span<const MenuRow> Rows = ShowDisplay ? std::span<const MenuRow>(Display)
                                                                     : std::span<const MenuRow>(Sub);
                    DrawPanel(Screen.get(), Px(277), Px(ShowDisplay ? 40 : 76), 280, true, Rows,
                        Colors, Dark, Glass, Font.get(), Small.get(), ShowDisplay ? 3 : 4);
                }
                if (Screen)
                {
                    const auto Name = ShowDisplay ? (Dark ? L"display-dark.bmp" : L"display-light.bmp")
                                                  : (Dark ? L"native-menu-dark.bmp" : L"native-menu-light.bmp");
                    Save(*Screen, Directory / Name);
                }
            }
        }
    }
} // namespace MenuPreview
