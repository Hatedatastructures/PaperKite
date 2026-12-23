#pragma once

/** @file
 * @brief Windows 窗口共用的系统材质开关和 DWM 回退。
 */

#include <windows.h>
#include <dwmapi.h>
#include <cstdint>
#include <optional>

namespace lr::windows::detail
{
    [[nodiscard]] inline auto HighContrast() noexcept -> bool
    {
        HIGHCONTRASTW Contrast{sizeof(Contrast)};
        return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(Contrast), &Contrast, 0) &&
            (Contrast.dwFlags & HCF_HIGHCONTRASTON);
    }

    struct WindowAccents
    {
        // Windows 设置在浅色界面使用 AccentDark1，深色界面使用 AccentLight2。
        COLORREF Light = RGB(0, 103, 192);
        COLORREF Dark = RGB(76, 194, 255);
        bool operator==(const WindowAccents&) const = default;

        [[nodiscard]] auto Argb(bool Night) const noexcept -> std::int32_t
        {
            const auto Color = Night ? Dark : Light;
            return static_cast<std::int32_t>(0xff000000u | (GetRValue(Color) << 16) |
                (GetGValue(Color) << 8) | GetBValue(Color));
        }
    };

    [[nodiscard]] inline auto ReadWindowAccents() noexcept -> WindowAccents
    {
        if (HighContrast())
        {
            const auto Highlight = GetSysColor(COLOR_HIGHLIGHT);
            return {Highlight, Highlight};
        }
        // Explorer 的八个色阶按 R G B 0 排列。DWM 的单一装饰色不能代表两个主题。
        DWORD Palette[8]{};
        DWORD Size = sizeof(Palette);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent",
                L"AccentPalette", RRF_RT_REG_BINARY, nullptr, Palette, &Size) == ERROR_SUCCESS &&
            Size == sizeof(Palette) && (Palette[4] & 0xffffffu) != (Palette[1] & 0xffffffu))
        {
            return {Palette[4] & 0xffffffu, Palette[1] & 0xffffffu};
        }
        DWORD Color{};
        Size = sizeof(Color);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"AccentColor",
                RRF_RT_REG_DWORD, nullptr, &Color, &Size) == ERROR_SUCCESS)
        {
            const auto Base = Color & 0xffffffu;
            return {Base, Base};
        }
        return {};
    }

    [[nodiscard]] inline auto SystemTransparencyEnabled() noexcept -> bool
    {
        DWORD Enabled = 1;
        DWORD Size = sizeof(Enabled);
        const auto Result = RegGetValueW(HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            L"EnableTransparency", RRF_RT_REG_DWORD, nullptr, &Enabled, &Size);
        return Result == ERROR_FILE_NOT_FOUND || (Result == ERROR_SUCCESS && Enabled != 0);
    }

    /** @brief 不依赖 WM_SETTINGCHANGE 的可选分区名。重新激活时也核对一次系统偏好。 */
    [[nodiscard]] constexpr auto MaterialChanged(UINT Message) noexcept -> bool
    {
        return Message == WM_SETTINGCHANGE || Message == WM_THEMECHANGED || Message == WM_SYSCOLORCHANGE ||
            Message == WM_DWMCOMPOSITIONCHANGED || Message == WM_DWMCOLORIZATIONCOLORCHANGED;
    }

    // 纯无框 WS_POPUP 在部分 Win11 版本上即使请求成功也没有实时背景。保留 DWM 所需的
    // 框架样式，由 WM_NCCALCSIZE 把标题和边框的占位全部交还菜单客户区。
    inline constexpr DWORD MenuWindowStyle = WS_POPUP | WS_CAPTION | WS_CLIPCHILDREN | WS_CLIPSIBLINGS;
    inline constexpr DWORD MenuExtendedStyle = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;

    /** @brief 仅在同一组会话窗口之间传递活动外观，不改变前台窗口或键盘焦点。 */
    [[nodiscard]] inline auto SameMenuOwner(HWND Popup, HWND Other) noexcept
        -> bool
    {
        if (!Popup || !Other)
        {
            return false;
        }
        const auto Owner = GetWindow(Popup, GW_OWNER);
        return Owner && (Owner == Other || GetWindow(Other, GW_OWNER) == Owner);
    }

    /** @brief 无激活弹窗需单独通知 DWM 绘制活动材质，否则会使用失焦时的灰色替代面。 */
    inline auto RefreshMenuBackdrop(HWND Popup) noexcept
        -> void
    {
        if (IsWindowVisible(Popup) && SameMenuOwner(Popup, GetActiveWindow()))
        {
            DefWindowProcW(Popup, WM_NCACTIVATE, TRUE, 0);
        }
    }

    /** @brief 桌面和手机控制中心共用的无标题栏弹窗行为。空值交回原窗口过程。 */
    [[nodiscard]] inline auto MenuFrame(HWND Popup, UINT Message, WPARAM WParam, LPARAM LParam,
        bool Acrylic) noexcept
        -> std::optional<LRESULT>
    {
        switch (Message)
        {
        case WM_NCCALCSIZE:
            return 0;
        case WM_NCHITTEST:
            return HTCLIENT;
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_NCACTIVATE:
            if (Acrylic && !WParam && LParam != -1 && SameMenuOwner(Popup, reinterpret_cast<HWND>(LParam)))
            {
                // 切到本组另一层时保留材质，同时允许系统照常完成激活切换。
                DefWindowProcW(Popup, WM_NCACTIVATE, TRUE, 0);
                return TRUE;
            }
            break;
        case WM_WINDOWPOSCHANGED:
            if (Acrylic && LParam && (reinterpret_cast<const WINDOWPOS*>(LParam)->flags & SWP_SHOWWINDOW))
            {
                const auto Result = DefWindowProcW(Popup, Message, WParam, LParam);
                RefreshMenuBackdrop(Popup);
                return Result;
            }
            break;
        }
        return {};
    }

    /** @brief 只在合成器已接受材质并成功延伸边框后，才允许客户端交出背景像素。 */
    [[nodiscard]] inline auto SetWindowMaterial(HWND Window, DWM_SYSTEMBACKDROP_TYPE Type) noexcept -> bool
    {
        if (!Window)
        {
            return false;
        }
        constexpr MARGINS Full{-1, -1, -1, -1};
        if (Type != DWMSBT_NONE &&
            SUCCEEDED(DwmSetWindowAttribute(Window, DWMWA_SYSTEMBACKDROP_TYPE, &Type, sizeof(Type))) &&
            SUCCEEDED(DwmExtendFrameIntoClientArea(Window, &Full)))
        {
            return true;
        }
        constexpr auto None = DWMSBT_NONE;
        constexpr MARGINS Clear{};
        DwmSetWindowAttribute(Window, DWMWA_SYSTEMBACKDROP_TYPE, &None, sizeof(None));
        DwmExtendFrameIntoClientArea(Window, &Clear);
        return false;
    }
}
