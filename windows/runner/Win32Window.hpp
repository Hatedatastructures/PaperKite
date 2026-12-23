#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <string>

// A class abstraction for a high DPI-aware Win32 Window. Intended to be
// inherited from by classes that wish to specialize with custom
// rendering and input handling
class Win32Window
{
public:
    struct Size
    {
        unsigned int Width;
        unsigned int Height;

        Size(unsigned int Width, unsigned int Height) : Width(Width), Height(Height)
        {
        }
    };

    Win32Window();
    virtual ~Win32Window();

    /// 按主显示器工作区和 DPI 确定固定外框并居中创建主窗口。
    /// @param Title 创建期间借用的窗口标题。
    /// @return 原生窗口和内容是否均已创建。
    [[nodiscard]] auto CreateWorkspace(const std::wstring& Title)
        -> bool;
    bool CreatePopup(const std::wstring& Title, HWND Owner, const Size& Size);

    // Show the current window. Returns true if the window was successfully shown.
    bool Show();

    // Release OS resources associated with window.
    void Destroy();

    // Inserts |content| into the window tree.
    void SetChildContent(HWND Content, bool TakeFocus = true);

    // Returns the backing Window handle to enable clients to set icon and other
    // window properties. Returns nullptr if the window has been destroyed.
    HWND GetHandle();

    // If true, closing this window will quit the application.
    void SetQuitOnClose(bool Enabled);

    // Return a RECT representing the bounds of the current client area.
    RECT GetClientArea();

protected:
    // Processes and route salient window messages for mouse handling,
    // size change and DPI. Delegates handling of these to member overloads that
    // inheriting classes can handle.
    virtual LRESULT MessageHandler(HWND Window, UINT const Message, WPARAM const Wparam,
        LPARAM const Lparam) noexcept;

    // Called when CreateAndShow is called, allowing subclass window-related
    // setup. Subclasses should return false if setup fails.
    virtual bool OnCreate();

    /// 每个窗口在 WM_DESTROY 时调用一次，原生句柄保留到 WM_NCDESTROY。
    virtual void OnDestroy();

private:
    friend class WindowClassRegistrar;

    // OS callback called by message pump. Handles the WM_NCCREATE message which
    // is passed when the non-client area is being created and enables automatic
    // non-client DPI scaling so that the non-client area automatically
    // responds to changes in DPI. All other messages are handled by
    // MessageHandler.
    static LRESULT CALLBACK WndProc(HWND const Window, UINT const Message, WPARAM const Wparam,
        LPARAM const Lparam) noexcept;

    // Retrieves a class instance pointer for |window|
    static Win32Window* GetThisFromHandle(HWND const Window) noexcept;

    // Update the window frame's theme to match the system theme.
    static void UpdateTheme(HWND const Window);

    /// 在窗口线程按当前显示器重新适配主窗口，最小化期间推迟到恢复时处理。
    /// @param Dpi WM_DPICHANGED 的目标 DPI，零值表示使用窗口当前 DPI。
    /// @param Suggested 系统建议的目标外框，仅在调用中借用。为空时读取当前外框。
    auto FitWorkspace(UINT Dpi = 0, const RECT* Suggested = nullptr) noexcept
        -> void;

    bool QuitOnClose = false;

    /// 顶层工作区的物理尺寸，子窗口保留零值并由其宿主排版。
    SIZE WorkspaceSize_{};

    /// 系统拖动期间允许跨越显示器边界，松开后再限制位置。
    bool MovingWorkspace_ = false;

    /// SetWindowPos 同步派发的位置和尺寸消息不重复触发适配。
    bool FittingWorkspace_ = false;

    // window handle for top level window.
    HWND WindowHandle = nullptr;

    // window handle for hosted content.
    HWND ChildContent = nullptr;
};
