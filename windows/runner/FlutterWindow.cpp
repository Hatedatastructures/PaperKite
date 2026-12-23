#include "FlutterWindow.hpp"
#include "Resource.h"
#include "Utils.hpp"

#include <shellapi.h>

#include <optional>
#include <utility>

#include <platform/windows/InstalledReceiver.hpp>
#include <platform/windows/detail/WindowMaterial.hpp>
#include "flutter/generated_plugin_registrant.h"

namespace
{
    constexpr UINT TrayMessage = WM_APP + 0x155;
    constexpr UINT TrayIconId = 1;
    constexpr UINT OpenWorkspaceCommand = 1;
    constexpr UINT ExitWorkspaceCommand = 0x4e81;
    constexpr UINT HideWorkspaceCommand = 0x4e83;
    constexpr UINT SettingsWorkspaceCommand = 0x4e84;
    constexpr UINT ReceiverWorkspaceCommand = 0x4e85;
    constexpr UINT_PTR FirstFrameShowTimer = 0x51A0u;
    constexpr UINT_PTR TraySelectTimer = 0x51A1u;
    constexpr UINT TraySelectDelayMs = 200;
}

FlutterWindow::FlutterWindow(const flutter::DartProject& Project, bool Receiver, bool StartHidden)
    : Project(Project), Receiver(Receiver), StartHidden_(StartHidden)
{
}

FlutterWindow::~FlutterWindow()
{
    Destroy();
}

bool FlutterWindow::OnCreate()
{
    TraceStartup("window.parent.created");
    if (!Win32Window::OnCreate())
    {
        return false;
    }

    RECT Frame = GetClientArea();
    TraceStartup("flutter.view.begin");

    // The size here must match the window dimensions to avoid unnecessary surface
    // creation / destruction in the startup path.
    FlutterController = std::make_unique<flutter::FlutterViewController>(Frame.right - Frame.left,
        Frame.bottom - Frame.top, Project);
    TraceStartup("flutter.view.done");
    // Ensure that basic setup of the controller was successful.
    if (!FlutterController->engine() || !FlutterController->view())
    {
        FlutterController.reset();
        return false;
    }
    RegisterPlugins(FlutterController->engine());
    Workspace =
        std::make_unique<WorkspaceBridge>(FlutterController->engine()->messenger(), GetHandle(), Receiver);
    const auto View = FlutterController->view()->GetNativeWindow();
    // 托盘自启和后台接收窗口不抢焦点，显示后由 WM_ACTIVATE 交给 Flutter。
    SetChildContent(View, IsWindowVisible(GetHandle()) != FALSE);
    Chrome = std::make_unique<WindowChrome>(GetHandle(), View, FlutterController->engine()->messenger());
    Chrome->Enable();
    Workspace->SetBackdropActive(Chrome->HasMica());
    TraceStartup("window.show.begin");

    // 首帧渲染就绪后再显示主窗口（配合 250ms 兜底定时器），消除冷启动白屏/黑屏闪烁；
    // 开机自启 (--auto-run) 时若托盘图标就绪则静默驻留托盘不弹窗。
    if (!Receiver)
    {
        TaskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
        ActivateMessage_ = RegisterWindowMessageW(L"LanRemote.DesktopClient.Activate");
        if (ActivateMessage_)
        {
            ChangeWindowMessageFilterEx(GetHandle(), ActivateMessage_, MSGFLT_ALLOW, nullptr);
        }
        TrayIcon_ = AddTrayIcon();
        StartupShowPending_ = !StartHidden_ || !TrayIcon_;
        if (StartupShowPending_)
        {
            SetTimer(GetHandle(), FirstFrameShowTimer, 250, nullptr);
        }
    }
    TraceStartup("window.show.done");
    FlutterController->engine()->SetNextFrameCallback(
        [this]()
        {
            TraceStartup("flutter.first.frame");
            ShowOnStartup();
        });

    // Flutter can complete the first frame before the "show window" callback is
    // registered. The following call ensures a frame is pending to ensure the
    // window is shown. It is a no-op if the first frame hasn't completed yet.
    FlutterController->ForceRedraw();

    return true;
}

void FlutterWindow::OnDestroy()
{
    StartupShowPending_ = false;
    PendingClose_ = CloseAction::None;
    CancelTraySelect();
    if (GetHandle())
    {
        KillTimer(GetHandle(), FirstFrameShowTimer);
    }
    if (TrayMenuWindow_)
    {
        DestroyWindow(TrayMenuWindow_);
        TrayMenuWindow_ = nullptr;
    }
    RemoveTrayIcon();
    Chrome.reset();
    Workspace.reset();
    if (FlutterController)
    {
        FlutterController = nullptr;
    }

    Win32Window::OnDestroy();
}

auto FlutterWindow::ShowOnStartup() noexcept
    -> void
{
    if (!std::exchange(StartupShowPending_, false))
    {
        return;
    }
    KillTimer(GetHandle(), FirstFrameShowTimer);
    if (!IsWindowVisible(GetHandle()) && !Workspace->ReceiverViewVisible())
    {
        Show();
    }
}

auto FlutterWindow::CompleteClose() noexcept
    -> void
{
    if (PendingClose_ == CloseAction::None || (Workspace && Workspace->DeferCloseForFilePicker()))
    {
        return;
    }
    const auto Action = std::exchange(PendingClose_, CloseAction::None);
    if (Action == CloseAction::Hide && TrayIcon_)
    {
        ShowWindow(GetHandle(), SW_HIDE);
    }
    else
    {
        Destroy();
    }
}

auto FlutterWindow::AddTrayIcon() noexcept
    -> bool
{
    RemoveTrayIcon();
    NOTIFYICONDATAW Icon{};
    Icon.cbSize = sizeof(Icon);
    Icon.hWnd = GetHandle();
    Icon.uID = TrayIconId;
    Icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    Icon.uCallbackMessage = TrayMessage;
    Icon.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APP_ICON));
    wcscpy_s(Icon.szTip, lr::windows::WorkspaceWindowTitle);
    if (!Icon.hIcon || !Shell_NotifyIconW(NIM_ADD, &Icon))
    {
        return false;
    }
    // 显式订阅 v4 回调；否则 WM_CONTEXTMENU 还会由默认菜单处理再触发一次。
    Icon.uVersion = NOTIFYICON_VERSION_4;
    if (!Shell_NotifyIconW(NIM_SETVERSION, &Icon))
    {
        Shell_NotifyIconW(NIM_DELETE, &Icon);
        return false;
    }
    TrayWindow_ = Icon.hWnd;
    return true;
}

auto FlutterWindow::RemoveTrayIcon() noexcept
    -> void
{
    if (TrayIcon_)
    {
        NOTIFYICONDATAW Icon{};
        Icon.cbSize = sizeof(Icon);
        Icon.hWnd = TrayWindow_ ? TrayWindow_ : GetHandle();
        Icon.uID = TrayIconId;
        if (Icon.hWnd)
        {
            Shell_NotifyIconW(NIM_DELETE, &Icon);
        }
        TrayIcon_ = false;
        TrayWindow_ = nullptr;
    }
}

auto FlutterWindow::OpenWorkspace() noexcept
    -> void
{
    const auto Window = GetHandle();
    if (!Window || !IsWindow(Window))
    {
        return;
    }
    ShowWindow(Window, IsIconic(Window) ? SW_RESTORE : SW_SHOW);
    SetWindowPos(Window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetWindowPos(Window, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetForegroundWindow(Window);
}

auto FlutterWindow::HideWorkspace() noexcept
    -> void
{
    if (TrayIcon_)
    {
        ShowWindow(GetHandle(), SW_HIDE);
    }
}

auto FlutterWindow::NavigateWorkspace(UINT Message) noexcept
    -> void
{
    if (!Workspace || !IsWindow(GetHandle()))
    {
        return;
    }
    OpenWorkspace();
    // 切到已有主窗；由桥接在 Flutter 首帧/初始化后投递页面，不另建窗口。
    PostMessageW(GetHandle(), Message, 0, 0);
}

auto FlutterWindow::ShowTrayMenu() noexcept
    -> void
{
    if (TrayMenuOpen_)
    {
        return;
    }
    const auto Menu = CreatePopupMenu();
    if (!Menu)
    {
        return;
    }
    const struct
    {
        UINT Flags;
        UINT_PTR Command;
        const wchar_t* Text;
    } Entries[] = {
        {MF_STRING, OpenWorkspaceCommand, L"打开纸鸢"},
        {MF_SEPARATOR, 0, nullptr},
        {MF_STRING, ReceiverWorkspaceCommand, L"本机接收"},
        {MF_STRING, SettingsWorkspaceCommand, L"设置"},
        {MF_STRING | (IsWindowVisible(GetHandle()) ? 0u : MF_GRAYED), HideWorkspaceCommand, L"隐藏到托盘"},
        {MF_SEPARATOR, 0, nullptr},
        {MF_STRING, ExitWorkspaceCommand, L"退出界面"},
    };
    for (const auto& Entry : Entries)
    {
        if (!AppendMenuW(Menu, Entry.Flags, Entry.Command, Entry.Text))
        {
            DestroyMenu(Menu);
            return;
        }
    }
    POINT Cursor{};
    GetCursorPos(&Cursor);
    SetMenuDefaultItem(Menu, OpenWorkspaceCommand, FALSE);
    // 菜单在独立的隐藏宿主上弹出：不能为托盘菜单把主窗设为前台或激活它。
    const auto Owner = EnsureTrayMenuWindow();
    if (!Owner)
    {
        DestroyMenu(Menu);
        return;
    }
    const auto Previous = GetForegroundWindow();
    SetForegroundWindow(Owner);
    TrayMenuOpen_ = true;
    const auto Command = TrackPopupMenu(Menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
        Cursor.x, Cursor.y, 0, Owner, nullptr);
    TrayMenuOpen_ = false;
    DestroyMenu(Menu);
    PostMessageW(Owner, WM_NULL, 0, 0);
    if (!Command && Previous && Previous != Owner && IsWindow(Previous) && GetForegroundWindow() == Owner)
    {
        SetForegroundWindow(Previous);
    }
    if (Command == OpenWorkspaceCommand)
    {
        OpenWorkspace();
    }
    else if (Command == HideWorkspaceCommand)
    {
        HideWorkspace();
    }
    else if (Command == SettingsWorkspaceCommand)
    {
        NavigateWorkspace(WorkspaceBridge::ShowWorkspaceSettings);
    }
    else if (Command == ReceiverWorkspaceCommand)
    {
        NavigateWorkspace(WorkspaceBridge::ShowWorkspaceReceiver);
    }
    else if (Command == ExitWorkspaceCommand)
    {
        PostMessageW(GetHandle(), WM_COMMAND, ExitWorkspaceCommand, 0);
    }
}

auto FlutterWindow::CancelTraySelect() noexcept
    -> void
{
    if (TraySelectPending_)
    {
        TraySelectPending_ = false;
        KillTimer(GetHandle(), TraySelectTimer);
    }
}

auto FlutterWindow::EnsureTrayMenuWindow() noexcept
    -> HWND
{
    if (TrayMenuWindow_ && IsWindow(TrayMenuWindow_))
    {
        return TrayMenuWindow_;
    }
    TrayMenuWindow_ = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"PaperKite.TrayMenu", WS_POPUP,
        0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    return TrayMenuWindow_;
}

LRESULT
FlutterWindow::MessageHandler(HWND Hwnd, UINT const Message, WPARAM const Wparam,
    LPARAM const Lparam) noexcept
{
    if (Message == WorkspaceBridge::FinishClosing)
    {
        CompleteClose();
        return 0;
    }
    if (!Receiver && Message && Message == ActivateMessage_)
    {
        OpenWorkspace();
        return 0;
    }
    if (Message && Message == TaskbarCreated_)
    {
        // Explorer 重启会遗失图标；旧 HWND 不匹配也允许重新登记。
        TrayIcon_ = AddTrayIcon();
        if (!TrayIcon_ && !IsWindowVisible(Hwnd) &&
            (!Workspace || !Workspace->ReceiverViewVisible()))
        {
            OpenWorkspace();
        }
        return 0;
    }
    if (Message == WM_TIMER && Wparam == FirstFrameShowTimer)
    {
        ShowOnStartup();
        return 0;
    }
    if (Message == WM_TIMER && Wparam == TraySelectTimer)
    {
        KillTimer(Hwnd, TraySelectTimer);
        if (std::exchange(TraySelectPending_, false) && !TrayMenuOpen_)
        {
            OpenWorkspace();
        }
        return 0;
    }
    if (Message == TrayMessage)
    {
        // NOTIFYICON_VERSION_4：LOWORD(Lparam) 为事件，HIWORD(Lparam) 为图标 ID。
        // 左键为 NIN_SELECT、右键为 WM_CONTEXTMENU，均在 LOWORD(lParam)。
        const auto Event = LOWORD(Lparam);
        const auto IconId = HIWORD(Lparam);
        if (IconId != 0 && IconId != TrayIconId)
        {
            return 0;
        }
        if (Event == NIN_SELECT)
        {
            // 右键可能先发 NIN_SELECT 再发 WM_CONTEXTMENU；稍后确认选择，右键在定时器前结束它。
            if (!TrayMenuOpen_ && !TraySelectPending_)
            {
                TraySelectPending_ = true;
                SetTimer(Hwnd, TraySelectTimer, TraySelectDelayMs, nullptr);
            }
        }
        else if (Event == NIN_KEYSELECT)
        {
            CancelTraySelect();
            if (!TrayMenuOpen_)
            {
                OpenWorkspace();
            }
        }
        else if (Event == WM_CONTEXTMENU)
        {
            // 右键只弹菜单，绝不打开或激活主窗。
            CancelTraySelect();
            if (!TrayMenuOpen_)
            {
                ShowTrayMenu();
            }
        }
        return 0;
    }
    const bool Closing = Message == WM_CLOSE || (Message == WM_SYSCOMMAND && (Wparam & 0xfff0) == SC_CLOSE);
    if (Receiver && Workspace && (Closing || (Message && Message == lr::windows::ShowReceiverMessage())))
    {
        Workspace->ShowReceiver(!Closing, Closing ? nullptr : reinterpret_cast<HWND>(Wparam));
        return 0;
    }
    const bool Exit = !Receiver && Message == WM_COMMAND && Wparam == ExitWorkspaceCommand && !Lparam;
    if (Closing || Exit)
    {
        StartupShowPending_ = false;
        KillTimer(Hwnd, FirstFrameShowTimer);
        if (PendingClose_ != CloseAction::Exit)
        {
            PendingClose_ = Exit || !TrayIcon_ ? CloseAction::Exit : CloseAction::Hide;
        }
        CompleteClose();
        return 0;
    }
    if (Chrome)
    {
        if (auto Result = Chrome->HandleMessage(Message, Wparam, Lparam))
            return *Result;
    }
    if (Workspace)
    {
        if (Chrome && (Message == WM_ACTIVATE || lr::windows::detail::MaterialChanged(Message)))
        {
            Workspace->SetBackdropActive(Chrome->HasMica());
        }
        Workspace->HandleMessage(Message, Wparam, Lparam);
    }
    // Give Flutter, including plugins, an opportunity to handle window messages.
    if (FlutterController)
    {
        std::optional<LRESULT> Result =
            FlutterController->HandleTopLevelWindowProc(Hwnd, Message, Wparam, Lparam);
        if (Result && Message != WM_DESTROY)
        {
            return *Result;
        }
    }

    switch (Message)
    {
    case WM_FONTCHANGE:
        if (FlutterController)
            FlutterController->engine()->ReloadSystemFonts();
        break;
    }

    return Win32Window::MessageHandler(Hwnd, Message, Wparam, Lparam);
}
