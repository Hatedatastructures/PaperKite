#pragma once

/** @file
 * @brief 桌面和手机会话共用的窗口材质、色板及预乘色画布。
 */

#include "WindowMaterial.hpp"
#include <uxtheme.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#if defined(_M_X64) || defined(__SSE2__)
#include <emmintrin.h>
#endif
#include <cstddef>

namespace lr::windows::detail
{

    /** @brief 在进程内共享桌面和手机会话使用的 Lucide 字体。 */
    inline auto HasSessionIcons()
        -> bool
    {
        // 进程内共享字体，切换 DPI 或打开第二个会话时无需重复注册。
        struct IconResource
        {
            HANDLE Font = nullptr;

            IconResource()
            {
                const auto Entry = FindResourceW(nullptr, L"LANREMOTE_LUCIDE", MAKEINTRESOURCEW(10));
                if (!Entry)
                {
                    return;
                }
                const auto Data = LockResource(LoadResource(nullptr, Entry));
                const auto Size = SizeofResource(nullptr, Entry);
                if (Data && Size)
                {
                    DWORD Count = 0;
                    Font = AddFontMemResourceEx(Data, Size, nullptr, &Count);
                }
            }

            ~IconResource()
            {
                if (Font)
                {
                    RemoveFontMemResourceEx(Font);
                }
            }
        };
        static const IconResource Resource;
        return Resource.Font != nullptr;
    }

    struct SessionPalette
    {
        COLORREF Chrome, Canvas, Field, Hover, Pressed, Edge, Text, Muted, Disabled;
        COLORREF Accent, OnAccent, Selection, OnSelection;
        COLORREF Danger, DangerFill, Send, Receive;
        bool Contrast = false;

        /** @brief 高对比度高亮行使用系统配对前景色，普通行保留图标与辅助文字原色。 */
        [[nodiscard]] auto RowInk(bool Highlighted, COLORREF Normal) const noexcept
            -> COLORREF
        {
            return Contrast && Highlighted ? OnSelection : Normal;
        }
    };

    constexpr COLORREF Tint(unsigned Rgb)
    {
        return RGB(Rgb >> 16, Rgb >> 8, Rgb);
    }

    // Chrome 与工作区的 Mica 回退使用相同的中性色。壁纸色只由 DWM 提供。
    inline SessionPalette SelectSessionPalette(bool Dark, bool Contrast, const WindowAccents& Accents)
    {
        if (Contrast)
        {
            const auto Canvas = GetSysColor(COLOR_WINDOW), Text = GetSysColor(COLOR_WINDOWTEXT);
            const auto Face = GetSysColor(COLOR_BTNFACE), Highlight = GetSysColor(COLOR_HIGHLIGHT);
            const auto OnHighlight = GetSysColor(COLOR_HIGHLIGHTTEXT);
            return {Face, Canvas, Canvas, Highlight, Highlight, Text, Text, Text, GetSysColor(COLOR_GRAYTEXT),
                Highlight, OnHighlight, Highlight, OnHighlight, Text, Canvas, Text, Highlight, true};
        }
        if (Dark)
        {
            return {Tint(0x202020), Tint(0x2C2C2C), Tint(0x373737), Tint(0x393939), Tint(0x333333),
                Tint(0x494949), Tint(0xFFFFFF), Tint(0xCFCFCF), Tint(0x9F9F9F), Accents.Dark,
                Tint(0x101010), Tint(0x404040), Tint(0xFFFFFF), Tint(0xFFADB3), Tint(0x542E3B),
                Accents.Dark, Tint(0x85D69E)};
        }
        return {Tint(0xF3F3F3), Tint(0xF9F9F9), Tint(0xFEFEFE), Tint(0xEEEEEE), Tint(0xF1F1F1),
            Tint(0xDDDDDD), Tint(0x1A1A1A), Tint(0x5D5D5D), Tint(0x858585), Accents.Light,
            Tint(0xFFFFFF), Tint(0xEAEAEA), Tint(0x1A1A1A), Tint(0xBA251D), Tint(0xFCE6E8),
            Accents.Light, Tint(0x0F7B37)};
    }

    inline auto SelectSessionPalette(bool Dark, bool Contrast)
        -> SessionPalette
    {
        return SelectSessionPalette(Dark, Contrast, Contrast ? WindowAccents{} : ReadWindowAccents());
    }

    /** @brief 整块弹窗和所有子控件共用同一层底色。明暗变化只来自背后的系统模糊。 */
    struct SessionBackground
    {
        COLORREF Fill;
        std::uint8_t Alpha = 255;
    };

    /** @brief 使用工作区 FlyoutFill 的中性底色和不透明度，限制高反差画面对每一行的影响。 */
    [[nodiscard]] inline auto MenuBackground(const SessionPalette& Colors, bool Acrylic) noexcept
        -> SessionBackground
    {
        if (Colors.Contrast)
        {
            return {Colors.Canvas};
        }
        const bool Dark = GetRValue(Colors.Text) > GetRValue(Colors.Field);
        const std::uint8_t Alpha = Dark ? 201 : 214; // 79% / 84%，与无线副屏和设备菜单一致。
        return {Tint(Dark ? 0x2C2C2C : 0xFCFCFC), Acrylic ? Alpha : std::uint8_t{255}};
    }

    /** @brief 小字包括分辨率、播放状态和快捷键。深色悬停时提高亮度以对抗最亮的背景。 */
    [[nodiscard]] inline auto MenuSecondary(const SessionPalette& Colors, bool Highlighted = false) noexcept
        -> COLORREF
    {
        if (Colors.Contrast)
        {
            return Colors.RowInk(Highlighted, Colors.Muted);
        }
        const bool Dark = GetRValue(Colors.Text) > GetRValue(Colors.Field);
        return Dark ? Tint(Highlighted ? 0xF9F9F9 : 0xE5E5E5) : Tint(0x484848);
    }

    [[nodiscard]] inline auto MenuDanger(const SessionPalette& Colors, bool Highlighted) noexcept
        -> COLORREF
    {
        if (Colors.Contrast)
        {
            return Colors.RowInk(Highlighted, Colors.Danger);
        }
        return Tint(GetRValue(Colors.Text) > GetRValue(Colors.Field) ? 0xFFCACF : 0xA11D16);
    }

    inline void Fill(HDC Dc, const RECT& Bounds, COLORREF Color)
    {
        SetDCBrushColor(Dc, Color);
        FillRect(Dc, &Bounds, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    }

    inline void RoundedBox(HDC Dc, const RECT& Bounds, int Radius, COLORREF Fill, COLORREF Edge)
    {
        const auto Saved = SaveDC(Dc);
        SelectObject(Dc, GetStockObject(DC_BRUSH));
        SelectObject(Dc, GetStockObject(DC_PEN));
        SetDCBrushColor(Dc, Fill);
        SetDCPenColor(Dc, Edge);
        RoundRect(Dc, Bounds.left, Bounds.top, Bounds.right, Bounds.bottom, Radius * 2, Radius * 2);
        RestoreDC(Dc, Saved);
    }

    // 32-bit 预乘 ARGB 离屏画布：复用线程局部只增不减 DIB 缓冲池与缓存 UxTheme，
    // 消除每次 WM_DRAWITEM 内核 CreateDIBSection / OpenThemeData 开销，并采用扫描线加速圆角填充。
    struct GlassSurface
    {
        inline static thread_local unsigned ThemeGeneration = 0;
        struct ScratchBuffer
        {
            HDC MemDc = nullptr;
            HBITMAP Bitmap = nullptr;
            HGDIOBJ OldBitmap = nullptr;
            std::uint32_t* Pixels = nullptr;
            int CapW = 0;
            int CapH = 0;
            bool InUse = false;

            ScratchBuffer() = default;
            ScratchBuffer(const ScratchBuffer&) = delete;
            ScratchBuffer& operator=(const ScratchBuffer&) = delete;

            ~ScratchBuffer()
            {
                Reset();
            }

            auto Reset() noexcept -> void
            {
                if (MemDc)
                {
                    if (OldBitmap)
                        SelectObject(MemDc, OldBitmap);
                    DeleteDC(MemDc);
                }
                if (Bitmap)
                    DeleteObject(Bitmap);
                MemDc = nullptr;
                OldBitmap = nullptr;
                Bitmap = nullptr;
                Pixels = nullptr;
            }

            auto Ensure(HDC Target, int W, int H) noexcept -> bool
            {
                if (Pixels && CapW >= W && CapH >= H)
                    return true;
                Reset();
                CapW = std::max(W, CapW);
                CapH = std::max(H, CapH);
                MemDc = CreateCompatibleDC(Target);
                if (!MemDc)
                    return false;
                BITMAPINFO Bmi{};
                Bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                Bmi.bmiHeader.biWidth = CapW;
                Bmi.bmiHeader.biHeight = -CapH;
                Bmi.bmiHeader.biPlanes = 1;
                Bmi.bmiHeader.biBitCount = 32;
                Bmi.bmiHeader.biCompression = BI_RGB;
                void* Bits = nullptr;
                Bitmap = CreateDIBSection(Target, &Bmi, DIB_RGB_COLORS, &Bits, nullptr, 0);
                if (Bitmap && Bits)
                    OldBitmap = SelectObject(MemDc, Bitmap);
                if (!OldBitmap)
                {
                    Reset();
                    return false;
                }
                Pixels = static_cast<std::uint32_t*>(Bits);
                return true;
            }
        };

        static ScratchBuffer& Pool() noexcept
        {
            thread_local ScratchBuffer Instance;
            return Instance;
        }

        HDC MemDc = nullptr;
        std::uint32_t* Pixels = nullptr;
        int Width = 0;
        int Height = 0;
        int Stride = 0;
        bool Glass = false;

        GlassSurface(HDC Target, int W, int H, bool UseGlass, COLORREF OpaqueBg)
            : GlassSurface(Target, W, H, SessionBackground{OpaqueBg, static_cast<std::uint8_t>(UseGlass ? 0 : 255)})
        {
        }

        GlassSurface(HDC Target, int W, int H, const SessionBackground& Background)
            : Width(std::max(1, W)), Height(std::max(1, H)), Glass(Background.Alpha < 255)
        {
            auto& Shared = Pool();
            Borrowed_ = !Shared.InUse &&
                Shared.Ensure(Target, std::max(256, Width), std::max(64, Height));
            if (Borrowed_)
                Shared.InUse = true;
            else if (!Local_.Ensure(Target, Width, Height))
                return;
            auto& Surface = Borrowed_ ? Shared : Local_;
            MemDc = Surface.MemDc;
            Pixels = Surface.Pixels;
            Stride = Surface.CapW;
            const auto Base = Premul(Background.Fill, Background.Alpha);
            for (int Y = 0; Y < Height; ++Y)
            {
                std::fill_n(Pixels + static_cast<std::size_t>(Y) * Stride, Width, Base);
            }
        }

        ~GlassSurface()
        {
            if (Borrowed_)
                Pool().InUse = false;
        }

        static constexpr std::uint32_t Premul(COLORREF C, std::uint8_t A) noexcept
        {
            const unsigned R = (GetRValue(C) * A + 127u) / 255u;
            const unsigned G = (GetGValue(C) * A + 127u) / 255u;
            const unsigned B = (GetBValue(C) * A + 127u) / 255u;
            return (std::uint32_t{A} << 24) | (R << 16) | (G << 8) | B;
        }

        void BlendPixel(int X, int Y, COLORREF C, std::uint8_t A) noexcept
        {
            if (!Pixels || X < 0 || Y < 0 || X >= Width || Y >= Height || !A)
                return;
            auto& Dst = Pixels[static_cast<std::size_t>(Y) * Stride + X];
            Dst = A == 255 ? Premul(C, 255) : Composite(Dst, Premul(C, A), 255u - A);
        }

        void BlendSpan(int X0, int X1, int Y, COLORREF C, std::uint8_t A) noexcept
        {
            X0 = std::max(0, X0);
            X1 = std::min(Width, X1);
            if (X0 >= X1 || Y < 0 || Y >= Height || !A || !Pixels)
                return;
            auto* Row = Pixels + static_cast<std::size_t>(Y) * Stride;
            if (A == 255)
            {
                std::fill(Row + X0, Row + X1, Premul(C, 255));
                return;
            }
            const auto Src = Premul(C, A);
#if defined(_M_X64) || defined(__SSE2__)
            // 每个半字的中间值不超过 65153。高半乘以 257 后恰好得到除以 255 的四舍五入结果。
            const auto Foreground = _mm_set1_epi32(static_cast<int>(Src));
            const auto Inverse = _mm_set1_epi16(static_cast<short>(255 - A));
            const auto Scale = [Inverse](__m128i Values)
            {
                const auto Product = _mm_mullo_epi16(Values, Inverse);
                return _mm_mulhi_epu16(_mm_add_epi16(Product, _mm_set1_epi16(128)), _mm_set1_epi16(257));
            };
            for (; X1 - X0 >= 4; X0 += 4)
            {
                const auto Background = _mm_loadu_si128(reinterpret_cast<const __m128i*>(Row + X0));
                const auto Low = Scale(_mm_unpacklo_epi8(Background, _mm_setzero_si128()));
                const auto High = Scale(_mm_unpackhi_epi8(Background, _mm_setzero_si128()));
                const auto Mixed = _mm_add_epi8(Foreground, _mm_packus_epi16(Low, High));
                _mm_storeu_si128(reinterpret_cast<__m128i*>(Row + X0), Mixed);
            }
#endif
            for (int X = X0; X < X1; ++X)
                Row[X] = Composite(Row[X], Src, 255u - A);
        }

        void FillRoundRect(const RECT& R, float Radius, COLORREF C, std::uint8_t A) noexcept
        {
            if (!Pixels || A == 0 || R.right <= R.left || R.bottom <= R.top)
                return;
            const int X0 = std::max(0, static_cast<int>(R.left));
            const int Y0 = std::max(0, static_cast<int>(R.top));
            const int X1 = std::min(Width, static_cast<int>(R.right));
            const int Y1 = std::min(Height, static_cast<int>(R.bottom));
            if (X0 >= X1 || Y0 >= Y1)
                return;
            const auto Diameter = std::min(R.right - R.left, R.bottom - R.top);
            const float Rad = std::clamp(Radius, 0.0f, Diameter * 0.5f);
            const int CeilRad = static_cast<int>(std::ceil(Rad));
            const int InnerX0 = std::clamp(static_cast<int>(R.left) + CeilRad, X0, X1);
            const int InnerX1 = std::clamp(static_cast<int>(R.right) - CeilRad, InnerX0, X1);
            const int InnerY0 = std::clamp(static_cast<int>(R.top) + CeilRad, Y0, Y1);
            const int InnerY1 = std::clamp(static_cast<int>(R.bottom) - CeilRad, InnerY0, Y1);
            // 中部平坦区整行批量填充，彻底避免每像素浮点与 sqrt
            for (int Y = InnerY0; Y < InnerY1; ++Y)
                BlendSpan(X0, X1, Y, C, A);
            const auto FillCornerRow = [&](int Y)
            {
                const float Py = static_cast<float>(Y) + 0.5f;
                const float Dy = Py < R.top + Rad ? (R.top + Rad - Py)
                    : Py > R.bottom - Rad         ? (Py - (R.bottom - Rad))
                                                  : 0.0f;
                const float DySq = Dy * Dy;
                BlendSpan(InnerX0, InnerX1, Y, C, A);
                const auto Edge = [&](int X, float Dx)
                {
                    if (Dx <= 0)
                    {
                        BlendPixel(X, Y, C, A);
                        return;
                    }
                    const auto Distance = std::sqrt(Dx * Dx + DySq);
                    if (Distance <= Rad - 0.5f)
                        BlendPixel(X, Y, C, A);
                    else if (Distance < Rad + 0.5f)
                    {
                        const auto Alpha = std::clamp((Rad + 0.5f - Distance) * A, 0.0f, 255.0f);
                        BlendPixel(X, Y, C, static_cast<std::uint8_t>(Alpha));
                    }
                };
                for (int X = X0; X < InnerX0; ++X)
                    Edge(X, (R.left + Rad) - (static_cast<float>(X) + 0.5f));
                for (int X = InnerX1; X < X1; ++X)
                    Edge(X, (static_cast<float>(X) + 0.5f) - (R.right - Rad));
            };
            for (int Y = Y0; Y < InnerY0; ++Y) FillCornerRow(Y);
            for (int Y = InnerY1; Y < Y1; ++Y) FillCornerRow(Y);
        }

        void FillCircle(float Cx, float Cy, float Radius, COLORREF C) noexcept
        {
            const int X0 = std::max(0, static_cast<int>(std::floor(Cx - Radius - 1.0f)));
            const int Y0 = std::max(0, static_cast<int>(std::floor(Cy - Radius - 1.0f)));
            const int X1 = std::min(Width, static_cast<int>(std::ceil(Cx + Radius + 1.0f)));
            const int Y1 = std::min(Height, static_cast<int>(std::ceil(Cy + Radius + 1.0f)));
            for (int Y = Y0; Y < Y1; ++Y)
            {
                for (int X = X0; X < X1; ++X)
                {
                    const float Dx = (X + 0.5f) - Cx;
                    const float Dy = (Y + 0.5f) - Cy;
                    const float Dist = std::sqrt(Dx * Dx + Dy * Dy);
                    if (Dist <= Radius - 0.5f)
                        BlendPixel(X, Y, C, 255);
                    else if (Dist < Radius + 0.5f)
                        BlendPixel(X, Y, C, static_cast<std::uint8_t>((Radius + 0.5f - Dist) * 255.0f));
                }
            }
        }

        void StrokeLine(float X0, float Y0, float X1, float Y1, float Thickness, COLORREF C) noexcept
        {
            const float Dx = X1 - X0, Dy = Y1 - Y0;
            const float LenSq = Dx * Dx + Dy * Dy;
            const float Half = Thickness * 0.5f;
            const int MinX = std::max(0, static_cast<int>(std::floor(std::min(X0, X1) - Half - 1.0f)));
            const int MinY = std::max(0, static_cast<int>(std::floor(std::min(Y0, Y1) - Half - 1.0f)));
            const int MaxX = std::min(Width, static_cast<int>(std::ceil(std::max(X0, X1) + Half + 1.0f)));
            const int MaxY = std::min(Height, static_cast<int>(std::ceil(std::max(Y0, Y1) + Half + 1.0f)));
            for (int Y = MinY; Y < MaxY; ++Y)
            {
                for (int X = MinX; X < MaxX; ++X)
                {
                    const float Px = X + 0.5f, Py = Y + 0.5f;
                    const float T = LenSq > 0.0001f
                        ? std::clamp(((Px - X0) * Dx + (Py - Y0) * Dy) / LenSq, 0.0f, 1.0f)
                        : 0.0f;
                    const float Qx = X0 + T * Dx, Qy = Y0 + T * Dy;
                    const float Dist = std::sqrt((Px - Qx) * (Px - Qx) + (Py - Qy) * (Py - Qy));
                    if (Dist <= Half - 0.5f)
                        BlendPixel(X, Y, C, 255);
                    else if (Dist < Half + 0.5f)
                        BlendPixel(X, Y, C, static_cast<std::uint8_t>((Half + 0.5f - Dist) * 255.0f));
                }
            }
        }

        void RenderText(HWND RefWnd, HFONT Font, const wchar_t* Text, RECT Bounds, COLORREF Color, UINT Flags) const
        {
            if (!MemDc || !Text || !*Text)
                return;
            const auto PrevFont = Font ? SelectObject(MemDc, Font) : nullptr;
            if (Glass)
            {
                using OpenThemeFn = HTHEME(WINAPI*)(HWND, LPCWSTR);
                using CloseThemeFn = HRESULT(WINAPI*)(HTHEME);
                using DrawThemeTextExFn = HRESULT(WINAPI*)(HTHEME, HDC, int, int, LPCWSTR, int, DWORD, LPRECT,
                    const DTTOPTS*);
                static const auto UxMod = LoadLibraryW(L"uxtheme.dll");
                static const auto OpenTheme =
                    UxMod ? reinterpret_cast<OpenThemeFn>(GetProcAddress(UxMod, "OpenThemeData")) : nullptr;
                static const auto CloseTheme =
                    UxMod ? reinterpret_cast<CloseThemeFn>(GetProcAddress(UxMod, "CloseThemeData")) : nullptr;
                static const auto DrawTextUx = UxMod
                    ? reinterpret_cast<DrawThemeTextExFn>(GetProcAddress(UxMod, "DrawThemeTextEx"))
                    : nullptr;
                if (OpenTheme && DrawTextUx)
                {
                    // 线程局部复用 CompositedWindow 主题句柄，消除每次文字绘制 OpenThemeData/CloseThemeData 开销
                    struct CachedUxTheme
                    {
                        HTHEME Handle = nullptr;
                        CloseThemeFn Closer = nullptr;
                        unsigned Generation = 0;
                        ~CachedUxTheme()
                        {
                            if (Handle && Closer)
                                Closer(Handle);
                        }
                    };
                    thread_local CachedUxTheme Cached{};
                    if (Cached.Generation != ThemeGeneration)
                    {
                        if (Cached.Handle && Cached.Closer)
                            Cached.Closer(Cached.Handle);
                        Cached.Handle = nullptr;
                        Cached.Generation = ThemeGeneration;
                    }
                    if (!Cached.Handle)
                    {
                        Cached.Handle = OpenTheme(nullptr, L"CompositedWindow::Window");
                        if (!Cached.Handle && RefWnd)
                            Cached.Handle = OpenTheme(RefWnd, L"CompositedWindow::Window");
                        Cached.Closer = CloseTheme;
                    }
                    if (Cached.Handle)
                    {
                        DTTOPTS Opts{};
                        Opts.dwSize = sizeof(Opts);
                        Opts.dwFlags = DTT_COMPOSITED | DTT_TEXTCOLOR;
                        Opts.crText = Color;
                        if (SUCCEEDED(DrawTextUx(Cached.Handle, MemDc, 0, 0, Text, -1, Flags, &Bounds, &Opts)))
                        {
                            if (PrevFont)
                                SelectObject(MemDc, PrevFont);
                            return;
                        }
                    }
                }
            }
            SetBkMode(MemDc, TRANSPARENT);
            SetTextColor(MemDc, Color);
            ::DrawTextW(MemDc, Text, -1, &Bounds, Flags);
            // GDI 会将绘制过的 32 位 DIB 文字像素的 alpha 清零。先等本线程完成绘制再补齐。
            if (Pixels)
            {
                GdiFlush();
                const int X0 = std::max(0, static_cast<int>(Bounds.left));
                const int Y0 = std::max(0, static_cast<int>(Bounds.top));
                const int X1 = std::min(Width, static_cast<int>(Bounds.right));
                const int Y1 = std::min(Height, static_cast<int>(Bounds.bottom));
                for (int Y = Y0; Y < Y1; ++Y)
                {
                    auto* Row = Pixels + static_cast<std::size_t>(Y) * static_cast<std::size_t>(Stride);
                    if (!Glass)
                    {
                        for (int X = X0; X < X1; ++X)
                            Row[X] |= 0xff000000u;
                        continue;
                    }
                    for (int X = X0; X < X1; ++X)
                    {
                        const std::uint32_t Px = Row[X];
                        if ((Px & 0x00FFFFFFu) != 0 && (Px >> 24) == 0)
                            Row[X] = Px | 0xFF000000u;
                    }
                }
            }
            if (PrevFont)
                SelectObject(MemDc, PrevFont);
        }

        void BlitTo(HDC Target, int DestX, int DestY) const noexcept
        {
            if (MemDc)
                BitBlt(Target, DestX, DestY, Width, Height, MemDc, 0, 0, SRCCOPY);
        }

    private:
        // 各 16 位半字分别计算一个颜色通道，等价于 (通道 * Inv + 127) / 255。
        static constexpr auto Composite(std::uint32_t Dst, std::uint32_t Src, unsigned Inv) noexcept
            -> std::uint32_t
        {
            const auto Scale = [Inv](std::uint32_t Channels)
            {
                constexpr std::uint32_t Mask = 0x00ff00ffu;
                const auto Pairs = (Channels & Mask) * Inv + 0x00800080u;
                return ((Pairs + ((Pairs >> 8) & Mask)) >> 8) & Mask;
            };
            return Src + Scale(Dst) + (Scale(Dst >> 8) << 8);
        }

        ScratchBuffer Local_;
        bool Borrowed_ = false;
    };

    /** @brief 轻量悬停层保留底色明暗，按下加深；高对比度使用系统不透明高亮。 */
    inline auto HighlightRow(GlassSurface& Surface, const RECT& Bounds, float Radius,
        const SessionPalette& Colors, bool Pressed, bool Danger = false) noexcept -> void
    {
        if (Colors.Contrast)
        {
            Surface.FillRoundRect(Bounds, Radius, Colors.Selection, 255);
            return;
        }
        if (Danger)
        {
            Surface.FillRoundRect(Bounds, Radius, Colors.DangerFill, Pressed ? 255 : 192);
            return;
        }
        const bool Dark = GetRValue(Colors.Text) > GetRValue(Colors.Field);
        Surface.FillRoundRect(Bounds, Radius, Colors.Text, Pressed ? (Dark ? 33 : 22) : (Dark ? 19 : 12));
    }

    /** @brief 分隔线跟随底图明暗和色相。高对比度使用系统纯色。 */
    inline auto MenuDivider(GlassSurface& Surface, int Inset, int Y, const SessionPalette& Colors) noexcept
        -> void
    {
        const bool Dark = GetRValue(Colors.Text) > GetRValue(Colors.Field);
        Surface.BlendSpan(Inset, Surface.Width - Inset, Y, Colors.Text, Colors.Contrast ? 255 : Dark ? 25 : 17);
    }

    /** @brief 对当前弹窗应用圆角和短时背景，仅在两项 DWM 操作均成功时允许透明绘制。 */
    inline auto ApplyWin11PopupMaterial(HWND Popup, bool Dark, bool Transparent, COLORREF EdgeColor) noexcept
        -> bool
    {
        if (!Popup)
        {
            return false;
        }
        const BOOL DarkMode = Dark ? TRUE : FALSE;
        DwmSetWindowAttribute(Popup, DWMWA_USE_IMMERSIVE_DARK_MODE, &DarkMode, sizeof(DarkMode));
        constexpr auto CornerRound = DWMWCP_ROUND;
        DwmSetWindowAttribute(Popup, DWMWA_WINDOW_CORNER_PREFERENCE, &CornerRound, sizeof(CornerRound));
        DwmSetWindowAttribute(Popup, DWMWA_BORDER_COLOR, &EdgeColor, sizeof(EdgeColor));
        const bool Acrylic = SetWindowMaterial(Popup, Transparent ? DWMSBT_TRANSIENTWINDOW : DWMSBT_NONE);
        if (Acrylic)
        {
            RefreshMenuBackdrop(Popup);
        }
        return Acrylic;
    }

} // namespace lr::windows::detail
