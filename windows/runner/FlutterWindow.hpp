#pragma once

#include <flutter/dart_project.h>
#include <flutter/flutter_view_controller.h>

#include <memory>

#include "Win32Window.hpp"
#include "WindowChrome.hpp"
#include "WorkspaceBridge.hpp"

// A window that does nothing but host a Flutter view.
class FlutterWindow : public Win32Window
{
public:
    // Creates a new FlutterWindow hosting a Flutter view running |project|.
    explicit FlutterWindow(const flutter::DartProject& Project, bool Receiver = false, bool StartHidden = false);
    virtual ~FlutterWindow();

protected:
    // Win32Window:
    bool OnCreate() override;
    void OnDestroy() override;
    LRESULT MessageHandler(HWND Window, UINT const Message, WPARAM const Wparam,
        LPARAM const Lparam) noexcept override;

private:
    /// 选择器退出前保留主窗口的关闭意图，托盘退出优先于隐藏。
    enum class CloseAction
    {
        None,
        Hide,
        Exit
    };

    /// 首帧和兜底定时器共用一次启动显示机会。
    auto ShowOnStartup() noexcept
        -> void;
    /// 选择器交还窗口后执行待处理的关闭操作。
    auto CompleteClose() noexcept
        -> void;
    auto AddTrayIcon() noexcept
        -> bool;
    auto RemoveTrayIcon() noexcept
        -> void;
    auto ShowTrayMenu() noexcept
        -> void;
    auto CancelTraySelect() noexcept
        -> void;
    auto EnsureTrayMenuWindow() noexcept
        -> HWND;
    auto OpenWorkspace() noexcept
        -> void;
    auto HideWorkspace() noexcept
        -> void;
    auto NavigateWorkspace(UINT Message) noexcept
        -> void;

    // The project to run.
    flutter::DartProject Project;
    bool Receiver;
    bool StartHidden_ = false;
    bool StartupShowPending_ = false;
    CloseAction PendingClose_ = CloseAction::None;

    // The Flutter instance hosted by this window.
    std::unique_ptr<flutter::FlutterViewController> FlutterController;
    std::unique_ptr<WorkspaceBridge> Workspace;
    std::unique_ptr<WindowChrome> Chrome;
    UINT TaskbarCreated_ = 0;
    UINT ActivateMessage_ = 0;
    bool TrayIcon_ = false;
    bool TrayMenuOpen_ = false;
    bool TraySelectPending_ = false;
    HWND TrayMenuWindow_ = nullptr;
    HWND TrayWindow_ = nullptr;
};
