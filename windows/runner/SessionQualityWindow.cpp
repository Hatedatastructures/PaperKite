#include "SessionQualityWindow.hpp"

#include <platform/windows/System.hpp>
#include <platform/windows/detail/SessionStyle.hpp>
#include "WorkspaceText.hpp"

#include <dwmapi.h>
#include <flutter/event_stream_handler_functions.h>

#include <utility>

SessionQualityWindow::SessionQualityWindow(HWND Owner, const std::filesystem::path& Assets,
    std::uint64_t Generation, bool Dark, bool ShowDisplays, Snapshot Snapshot, Apply Apply,
    std::function<void(HWND, bool)> SetPanel)
    : Owner(Owner), DarkTheme(Dark), Displays(ShowDisplays), Project(Assets.wstring()),
      ReadSnapshot(std::move(Snapshot)), ApplyCommand(std::move(Apply)), SetLocalPanel(std::move(SetPanel))
{
    Project.set_impeller_switch(flutter::ImpellerSwitch::Disabled);
    Project.set_dart_entrypoint_arguments(
        {(Displays ? "--display-window=" : "--quality-window=") + std::to_string(Generation),
            Dark ? "--theme=dark" : "--theme=light"});
}

SessionQualityWindow::~SessionQualityWindow()
{
    Destroy();
}

bool SessionQualityWindow::Open()
{
    return CreatePopup(Displays ? L"虚拟屏设置" : L"详细画质", Owner, {Displays ? 420u : 300u, Displays ? 440u : 492u});
}

void SessionQualityWindow::Focus()
{
    if (Tool && IsWindowVisible(Tool) && Controller && Controller->view())
        SetFocus(Controller->view()->GetNativeWindow());
}

SessionQualityWindow::Value SessionQualityWindow::Palette() const
{
    const auto Accents = lr::windows::detail::ReadWindowAccents();
    return Value(flutter::EncodableMap{
        {Value("transparency"), Value(Acrylic_)}, {Value("dark"), Value(DarkTheme)},
        {Value("accentLight"), Value(Accents.Argb(false))}, {Value("accentDark"), Value(Accents.Argb(true))}});
}

void SessionQualityWindow::SetDarkTheme(bool Dark)
{
    if (std::exchange(DarkTheme, Dark) != Dark && Tool && !Closing_)
        UpdateMaterial();
}

void SessionQualityWindow::UpdateMaterial()
{
    namespace Style = lr::windows::detail;
    const auto Colors = Style::SelectSessionPalette(DarkTheme, Style::HighContrast());
    Acrylic_ = Style::ApplyWin11PopupMaterial(Tool, DarkTheme,
        !Colors.Contrast && Style::SystemTransparencyEnabled(), Colors.Edge);
    if (Appearance_)
    {
        Appearance_->InvokeMethod("systemChanged", std::make_unique<Value>(Palette()));
    }
}

bool SessionQualityWindow::OnCreate()
{
    // CreatePopup 会先清理旧窗口。每次创建单独持有首帧标记，旧回调不能唤起新窗口。
    Closing_ = false;
    Alive_ = std::make_shared<std::atomic_bool>(true);
    Tool = GetHandle();
    UpdateMaterial();
    const auto Bounds = GetClientArea();
    Controller = std::make_unique<flutter::FlutterViewController>(Bounds.right - Bounds.left,
        Bounds.bottom - Bounds.top, Project);
    if (!Controller->engine() || !Controller->view())
        return false;
    auto* Messenger = Controller->engine()->messenger();
    const auto& Codec = flutter::StandardMethodCodec::GetInstance();
    Appearance_ = std::make_unique<flutter::MethodChannel<Value>>(Messenger, "lanremote/appearance", &Codec);
    Appearance_->SetMethodCallHandler([this](const auto& Call, auto Result)
    {
        if (Call.method_name() == "transparency")
            Result->Success(Value(Acrylic_));
        else if (Call.method_name() == "palette")
            Result->Success(Palette());
        else
            Result->NotImplemented();
    });
    Commands = std::make_unique<flutter::MethodChannel<Value>>(Messenger, "lanremote/workspace", &Codec);
    Events = std::make_unique<flutter::EventChannel<Value>>(Messenger, "lanremote/workspace/events", &Codec);
    Commands->SetMethodCallHandler(
        [this](const auto& Call, auto Result)
        {
            try
            {
                if (Call.method_name() == "snapshot")
                {
                    Result->Success(ReadSnapshot());
                }
                else if ((!Displays && Call.method_name() == "quality") ||
                    (Displays &&
                        (Call.method_name() == "displaySelect" || Call.method_name() == "displayList" ||
                            Call.method_name() == "displayCreate" || Call.method_name() == "displayRemove")))
                {
                    ApplyCommand(Call.method_name(), Call.arguments());
                    Result->Success();
                }
                else if (Call.method_name() == "close")
                {
                    if (!PostMessageW(Tool, WM_CLOSE, 0, 0))
                        throw std::runtime_error("无法关闭会话设置。");
                    Result->Success();
                }
                else if (Call.method_name() == "fullscreen")
                {
                    if (PostMessageW(Owner, WM_KEYDOWN, VK_F11, 0))
                        PostMessageW(Owner, WM_KEYUP, VK_F11, 0);
                    Result->Success();
                }
                else
                {
                    Result->NotImplemented();
                }
            }
            catch (const std::exception& Error)
            {
                Result->Error("invalidOperation", lr::windows::Utf8(lr::windows::StatusText(Error.what())));
            }
        });
    Events->SetStreamHandler(std::make_unique<flutter::StreamHandlerFunctions<Value>>(
        [this](const Value*, std::unique_ptr<flutter::EventSink<Value>>&& Subscriber)
            -> std::unique_ptr<flutter::StreamHandlerError<Value>>
        {
            Sink = std::move(Subscriber);
            LastSnapshot.reset();
            // The initial Dart snapshot already holds the draft. Later publishes
            // update availability and peer details without replacing its edits.
            PostMessageW(Tool, WM_APP + 11, 0, 0);
            return {};
        },
        [this](const Value*) -> std::unique_ptr<flutter::StreamHandlerError<Value>>
        {
            Sink.reset();
            LastSnapshot.reset();
            return {};
        }));

    // 未显示的子视图提前抢焦点，会触发远控窗口的 WA_INACTIVE 并关闭控制中心。
    SetChildContent(Controller->view()->GetNativeWindow(), false);
    PanelEngaged = true;
    if (SetLocalPanel)
        SetLocalPanel(Tool, false);

    Controller->engine()->SetNextFrameCallback(
        [this, Alive = Alive_]
        {
            if (Alive->load(std::memory_order_acquire) && Tool && IsWindow(Tool))
            {
                ShowWindow(Tool, SW_SHOWNA);
                Focus();
            }
        });
    Controller->ForceRedraw();
    return true;
}

void SessionQualityWindow::Publish()
{
    if (!Sink)
        return;
    auto Next = ReadSnapshot();
    if (LastSnapshot && *LastSnapshot == Next)
        return;
    LastSnapshot = std::move(Next);
    Sink->Success(*LastSnapshot);
}

void SessionQualityWindow::OnDestroy()
{
    if (!Tool)
        return;
    Alive_->store(false, std::memory_order_release);
    Closing_ = true;
    const bool Restore = Tool && GetActiveWindow() == Owner;
    Tool = nullptr;
    // Return focus before Flutter destroys the focused child view.
    if (std::exchange(PanelEngaged, false) && SetLocalPanel)
        SetLocalPanel(nullptr, Restore && IsWindow(Owner));
    if (Commands)
        Commands->SetMethodCallHandler(nullptr);
    if (Events)
        Events->SetStreamHandler(nullptr);
    if (Appearance_)
        Appearance_->SetMethodCallHandler(nullptr);
    Appearance_.reset();
    Sink.reset();
    Commands.reset();
    Events.reset();
    SetChildContent(nullptr);
    Controller.reset();
}

LRESULT SessionQualityWindow::MessageHandler(HWND Window, UINT Message, WPARAM Wparam, LPARAM Lparam) noexcept
{
    if (Tool && !Closing_ && lr::windows::detail::MaterialChanged(Message))
    {
        UpdateMaterial();
    }
    if (Message == WM_ERASEBKGND && Acrylic_)
        return 1;
    if (Message == WM_ACTIVATE && LOWORD(Wparam) == WA_INACTIVE)
    {
        const HWND Other = reinterpret_cast<HWND>(Lparam);
        const bool Related = Other &&
            (Other == Owner || Other == Window || IsChild(Window, Other) || GetWindow(Other, GW_OWNER) == Owner);
        if (!Related)
            PostMessageW(Window, WM_CLOSE, 0, 0);
        return 0;
    }
    if (Message == WM_CLOSE)
    {
        if (Closing_)
            return 0;
        Closing_ = true;
        Alive_->store(false, std::memory_order_release);
        Destroy();
        return 0;
    }
    if (Message == WM_APP + 11)
    {
        try
        {
            Publish();
        }
        catch (...)
        {
        }
        return 0;
    }
    if (Message == WM_GETMINMAXINFO)
    {
        const auto Dpi = GetDpiForWindow(Window);
        auto* Limits = reinterpret_cast<MINMAXINFO*>(Lparam);
        Limits->ptMinTrackSize = {MulDiv(Displays ? 410 : 280, Dpi ? Dpi : 96, 96), MulDiv(360, Dpi ? Dpi : 96, 96)};
        return 0;
    }
    if (Controller && Message != WM_DESTROY)
    {
        if (auto Handled = Controller->HandleTopLevelWindowProc(Window, Message, Wparam, Lparam))
        {
            return *Handled;
        }
    }
    return Win32Window::MessageHandler(Window, Message, Wparam, Lparam);
}
