#include "Win32Window.hpp"

#include <dwmapi.h>
#include <flutter_windows.h>

#include "Resource.h"
#include "WorkspaceFrame.hpp"

namespace
{

/// Window attribute that enables dark mode window decorations.
///
/// Redefined in case the developer's machine has a Windows SDK older than
/// version 10.0.22000.0.
/// See: https://docs.microsoft.com/windows/win32/api/dwmapi/ne-dwmapi-dwmwindowattribute
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

    constexpr const wchar_t KWindowClassName[] = L"FLUTTER_RUNNER_WIN32_WINDOW";

    /// Registry key for app theme preference.
    ///
    /// A value of 0 indicates apps should use dark mode. A non-zero or missing
    /// value indicates apps should use light mode.
    constexpr const wchar_t KGetPreferredBrightnessRegKey[] =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
    constexpr const wchar_t KGetPreferredBrightnessRegValue[] = L"AppsUseLightTheme";

    // The number of Win32Window objects that currently exist.
    static int GActiveWindowCount = 0;

    using EnableNonClientDpiScaling = BOOL __stdcall(HWND Hwnd);

    /// 读取目标显示器的物理工作区，热插拔期间回退到主显示器。
    /// @param Monitor 目标显示器。
    /// @return 屏幕坐标下扣除任务栏后的矩形。
    [[nodiscard]] auto WorkspaceArea(HMONITOR Monitor) noexcept
        -> RECT
    {
        MONITORINFO Info{sizeof(Info)};
        if (!GetMonitorInfoW(Monitor, &Info) && !SystemParametersInfoW(SPI_GETWORKAREA, 0, &Info.rcWork, 0))
        {
            return {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        }
        return Info.rcWork;
    }

    // Dynamically loads the |EnableNonClientDpiScaling| from the User32 module.
    // This API is only needed for PerMonitor V1 awareness mode.
    void EnableFullDpiSupportIfAvailable(HWND Hwnd)
    {
        HMODULE User32Module = LoadLibraryA("User32.dll");
        if (!User32Module)
        {
            return;
        }
        auto EnableScaling = reinterpret_cast<EnableNonClientDpiScaling*>(
            GetProcAddress(User32Module, "EnableNonClientDpiScaling"));
        if (EnableScaling != nullptr)
        {
            EnableScaling(Hwnd);
        }
        FreeLibrary(User32Module);
    }

} // namespace

// Manages the Win32Window's window class registration.
class WindowClassRegistrar
{
public:
    ~WindowClassRegistrar() = default;

    // Returns the singleton registrar instance.
    static WindowClassRegistrar* GetInstance()
    {
        if (!Instance)
        {
            Instance = new WindowClassRegistrar();
        }
        return Instance;
    }

    // Returns the name of the window class, registering the class if it hasn't
    // previously been registered.
    const wchar_t* GetWindowClass();

    // Unregisters the window class. Should only be called if there are no
    // instances of the window.
    void UnregisterWindowClass();

private:
    WindowClassRegistrar() = default;

    static WindowClassRegistrar* Instance;

    bool ClassRegistered = false;
};

WindowClassRegistrar* WindowClassRegistrar::Instance = nullptr;

const wchar_t* WindowClassRegistrar::GetWindowClass()
{
    if (!ClassRegistered)
    {
        WNDCLASS WindowClass{};
        WindowClass.hCursor = LoadCursor(nullptr, IDC_ARROW);
        WindowClass.lpszClassName = KWindowClassName;
        WindowClass.style = CS_DBLCLKS;
        WindowClass.cbClsExtra = 0;
        WindowClass.cbWndExtra = 0;
        WindowClass.hInstance = GetModuleHandle(nullptr);
        WindowClass.hIcon = LoadIcon(WindowClass.hInstance, MAKEINTRESOURCE(IDI_APP_ICON));
        WindowClass.hbrBackground = 0;
        WindowClass.lpszMenuName = nullptr;
        WindowClass.lpfnWndProc = Win32Window::WndProc;
        RegisterClass(&WindowClass);
        ClassRegistered = true;
    }
    return KWindowClassName;
}

void WindowClassRegistrar::UnregisterWindowClass()
{
    UnregisterClass(KWindowClassName, nullptr);
    ClassRegistered = false;
}

Win32Window::Win32Window()
{
    ++GActiveWindowCount;
}

Win32Window::~Win32Window()
{
    Destroy();
    if (--GActiveWindowCount == 0)
    {
        WindowClassRegistrar::GetInstance()->UnregisterWindowClass();
    }
}

auto Win32Window::CreateWorkspace(const std::wstring& Title)
    -> bool
{
    Destroy();

    const wchar_t* WindowClass = WindowClassRegistrar::GetInstance()->GetWindowClass();

    const auto Monitor = MonitorFromPoint({}, MONITOR_DEFAULTTOPRIMARY);
    const auto Frame = lr::windows::detail::WorkspaceFrame(WorkspaceArea(Monitor),
        FlutterDesktopGetDpiForMonitor(Monitor));
    WorkspaceSize_ = {Frame.right - Frame.left, Frame.bottom - Frame.top};
    constexpr DWORD Style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    HWND Window = CreateWindowW(WindowClass, Title.c_str(), Style, Frame.left, Frame.top,
        WorkspaceSize_.cx, WorkspaceSize_.cy, nullptr, nullptr, GetModuleHandleW(nullptr), this);

    if (!Window)
    {
        return false;
    }

    UpdateTheme(Window);

    if (OnCreate())
    {
        return true;
    }
    Destroy();
    return false;
}

auto Win32Window::FitWorkspace(UINT Dpi, const RECT* Suggested) noexcept
    -> void
{
    if (!WorkspaceSize_.cx || FittingWorkspace_ || (MovingWorkspace_ && !Suggested) || IsIconic(WindowHandle))
    {
        return;
    }
    RECT Frame{};
    if (Suggested)
    {
        Frame = *Suggested;
    }
    else if (!GetWindowRect(WindowHandle, &Frame))
    {
        return;
    }
    const auto Monitor = MonitorFromRect(&Frame, MONITOR_DEFAULTTONEAREST);
    if (!Dpi)
    {
        Dpi = GetDpiForWindow(WindowHandle);
    }
    const auto Target = lr::windows::detail::WorkspaceFrame(WorkspaceArea(Monitor), Dpi, &Frame);
    // WM_WINDOWPOSCHANGING 和 WM_GETMINMAXINFO 必须先看到新尺寸。
    WorkspaceSize_ = {Target.right - Target.left, Target.bottom - Target.top};
    if (!Suggested && EqualRect(&Target, &Frame))
    {
        return;
    }
    if (!MovingWorkspace_)
    {
        Frame = Target;
    }
    FittingWorkspace_ = true;
    SetWindowPos(WindowHandle, nullptr, Frame.left, Frame.top, WorkspaceSize_.cx, WorkspaceSize_.cy,
        SWP_NOZORDER | SWP_NOACTIVATE);
    FittingWorkspace_ = false;
}

bool Win32Window::Show()
{
    return ShowWindow(WindowHandle, SW_SHOWNORMAL);
}

bool Win32Window::CreatePopup(const std::wstring& Title, HWND Owner, const Size& Size)
{
    Destroy();
    WorkspaceSize_ = {};
    if (!Owner || !IsWindow(Owner))
        return false;
    const auto OwnerDpi = GetDpiForWindow(Owner);
    const auto Dpi = OwnerDpi ? OwnerDpi : 96;
    const auto Width = MulDiv(Size.Width, Dpi, 96);
    const auto Height = MulDiv(Size.Height, Dpi, 96);
    const auto Hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT,
        WindowClassRegistrar::GetInstance()->GetWindowClass(), Title.c_str(),
        WS_POPUP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, Width, Height, Owner, nullptr,
        GetModuleHandleW(nullptr), this);
    if (!Hwnd)
        return false;
    if (OnCreate())
        return true;
    Destroy();
    return false;
}

// static
LRESULT CALLBACK Win32Window::WndProc(HWND const Window, UINT const Message, WPARAM const Wparam,
    LPARAM const Lparam) noexcept
{
    if (Message == WM_NCCREATE)
    {
        auto WindowStruct = reinterpret_cast<CREATESTRUCT*>(Lparam);
        SetWindowLongPtr(Window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(WindowStruct->lpCreateParams));

        auto That = static_cast<Win32Window*>(WindowStruct->lpCreateParams);
        EnableFullDpiSupportIfAvailable(Window);
        That->WindowHandle = Window;
    }
    else if (Win32Window* That = GetThisFromHandle(Window))
    {
        return That->MessageHandler(Window, Message, Wparam, Lparam);
    }

    return DefWindowProc(Window, Message, Wparam, Lparam);
}

LRESULT
Win32Window::MessageHandler(HWND Hwnd, UINT const Message, WPARAM const Wparam, LPARAM const Lparam) noexcept
{
    switch (Message)
    {
    case WM_DESTROY:
        ChildContent = nullptr;
        OnDestroy();
        if (QuitOnClose)
        {
            PostQuitMessage(0);
        }
        return 0;

    case WM_NCDESTROY:
        SetWindowLongPtr(Hwnd, GWLP_USERDATA, 0);
        WindowHandle = nullptr;
        break;

    case WM_GETMINMAXINFO:
        if (WorkspaceSize_.cx)
        {
            auto& Limits = *reinterpret_cast<MINMAXINFO*>(Lparam);
            Limits.ptMinTrackSize = {WorkspaceSize_.cx, WorkspaceSize_.cy};
            Limits.ptMaxTrackSize = Limits.ptMinTrackSize;
            Limits.ptMaxSize = Limits.ptMinTrackSize;
            return 0;
        }
        break;
    case WM_WINDOWPOSCHANGING:
        if (WorkspaceSize_.cx && !IsIconic(Hwnd))
        {
            auto& Position = *reinterpret_cast<WINDOWPOS*>(Lparam);
            if (!(Position.flags & SWP_NOSIZE))
            {
                Position.cx = WorkspaceSize_.cx;
                Position.cy = WorkspaceSize_.cy;
            }
        }
        break;
    case WM_SYSCOMMAND:
        if (WorkspaceSize_.cx && ((Wparam & 0xfff0) == SC_MAXIMIZE || (Wparam & 0xfff0) == SC_SIZE))
        {
            return 0;
        }
        break;
    case WM_NCLBUTTONDBLCLK:
        if (WorkspaceSize_.cx && Wparam == HTCAPTION)
        {
            return 0;
        }
        break;
    case WM_ENTERSIZEMOVE:
        MovingWorkspace_ = WorkspaceSize_.cx != 0;
        break;
    case WM_EXITSIZEMOVE:
        MovingWorkspace_ = false;
        FitWorkspace();
        break;
    case WM_MOVE: // 同 DPI 的快捷键跨屏移动可能没有 WM_DPICHANGED 或 WM_EXITSIZEMOVE。
    case WM_DISPLAYCHANGE:
        FitWorkspace();
        break;
    case WM_SETTINGCHANGE:
        if (Wparam == SPI_SETWORKAREA)
        {
            FitWorkspace();
        }
        break;
    case WM_SHOWWINDOW:
        if (Wparam)
        {
            FitWorkspace();
        }
        break;
    case WM_DPICHANGED: {
        const auto& Frame = *reinterpret_cast<const RECT*>(Lparam);
        if (WorkspaceSize_.cx)
        {
            FitWorkspace(LOWORD(Wparam), &Frame);
            return 0;
        }
        SetWindowPos(Hwnd, nullptr, Frame.left, Frame.top, Frame.right - Frame.left, Frame.bottom - Frame.top,
            SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_SIZE: {
        if (WorkspaceSize_.cx && Wparam == SIZE_MINIMIZED)
        {
            // 保留 Flutter 子视图的正常尺寸，恢复时再按最新工作区排版。
            return 0;
        }
        if (Wparam == SIZE_RESTORED)
        {
            FitWorkspace();
        }
        RECT Rect = GetClientArea();
        if (ChildContent != nullptr)
        {
            // Size and position the child window.
            MoveWindow(ChildContent, Rect.left, Rect.top, Rect.right - Rect.left, Rect.bottom - Rect.top,
                TRUE);
        }
        return 0;
    }

    case WM_ACTIVATE:
        // 隐藏的 Flutter 浮窗也会收到激活消息。只在可见窗口取得激活时交还子视图焦点。
        if (LOWORD(Wparam) != WA_INACTIVE && ChildContent && IsWindowVisible(Hwnd))
        {
            SetFocus(ChildContent);
        }
        return 0;

    case WM_DWMCOLORIZATIONCOLORCHANGED:
        return 0;
    }

    return DefWindowProc(Hwnd, Message, Wparam, Lparam);
}

void Win32Window::Destroy()
{
    if (WindowHandle)
    {
        DestroyWindow(WindowHandle);
    }
}

Win32Window* Win32Window::GetThisFromHandle(HWND const Window) noexcept
{
    return reinterpret_cast<Win32Window*>(GetWindowLongPtr(Window, GWLP_USERDATA));
}

void Win32Window::SetChildContent(HWND Content, bool TakeFocus)
{
    ChildContent = Content;
    if (!Content)
        return;
    SetParent(Content, WindowHandle);
    RECT Frame = GetClientArea();

    MoveWindow(Content, Frame.left, Frame.top, Frame.right - Frame.left, Frame.bottom - Frame.top, true);

    if (TakeFocus)
        SetFocus(ChildContent);
}

RECT Win32Window::GetClientArea()
{
    RECT Frame;
    GetClientRect(WindowHandle, &Frame);
    return Frame;
}

HWND Win32Window::GetHandle()
{
    return WindowHandle;
}

void Win32Window::SetQuitOnClose(bool Enabled)
{
    QuitOnClose = Enabled;
}

bool Win32Window::OnCreate()
{
    // No-op; provided for subclasses.
    return true;
}

void Win32Window::OnDestroy()
{
    // No-op; provided for subclasses.
}

void Win32Window::UpdateTheme(HWND const Window)
{
    DWORD LightMode;
    DWORD LightModeSize = sizeof(LightMode);
    LSTATUS Result = RegGetValue(HKEY_CURRENT_USER, KGetPreferredBrightnessRegKey,
        KGetPreferredBrightnessRegValue, RRF_RT_REG_DWORD, nullptr, &LightMode, &LightModeSize);

    if (Result == ERROR_SUCCESS)
    {
        BOOL EnableDarkMode = LightMode == 0;
        DwmSetWindowAttribute(Window, DWMWA_USE_IMMERSIVE_DARK_MODE, &EnableDarkMode, sizeof(EnableDarkMode));
    }
}
