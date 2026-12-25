#include "BridgeState.hpp"

#include "../../windows/runner/SessionQualityWindow.hpp"
#include "../../windows/runner/Utils.hpp"

#include <media/DeviceCaps.hpp>
#include <platform/windows/Credentials.hpp>
#include <platform/windows/InstalledReceiver.hpp>
#include <platform/windows/ReceiverPipe.hpp>
#include <platform/windows/System.hpp>
#include "WorkspaceText.hpp"
#include "WindowsRdp.hpp"

#include <flutter/event_stream_handler_functions.h>
#include <flutter/standard_method_codec.h>
#include <wtsapi32.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <span>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace
{

    namespace win = lr::windows;

    auto PollReceiverFiles(bool Machine, bool Enabled) -> std::optional<ReceiverSnapshot>
    {
        auto Snapshot = ReadReceiverSnapshot();
        if (!Machine || !Snapshot || !Snapshot->CanManage) return Snapshot;
        const auto Reply = win::CallReceiverPipe(Enabled ? "FILES 1" : "FILES 0");
        auto& Session = Snapshot->State.Session;
        if (!Reply) return Snapshot;
        std::istringstream In(*Reply);
        std::string Result;
        std::uint64_t Generation = 0, Pending = 0;
        unsigned Phase = 0;
        bool FilesOnly = false;
        lr::FileProgress File;
        if (!(In >> Result >> Pending) || Result != "OK") return Snapshot;
        auto& Approval = Snapshot->State.Confirmation;
        if (Pending && Approval && Approval->Id == Pending) Approval->Tool = win::SessionTool::Files;
        if (Session.Hosting && (In >> Generation >> FilesOnly >> File.Available >> Phase >> File.Id >> File.Total
                >> File.Transferred >> File.Kbps) && Generation == Session.Generation &&
            Phase <= static_cast<unsigned>(lr::FilePhase::Failed) && File.Transferred <= File.Total)
        {
            if (In.get() == ' ') std::getline(In, File.Name);
            File.Phase = static_cast<lr::FilePhase>(Phase);
            Session.File = std::move(File);
            if (FilesOnly) Session.Tool = win::SessionTool::Files;
        }
        return Snapshot;
    }

} // namespace

WorkspaceBridge::State::State(flutter::BinaryMessenger* Messenger, HWND Hwnd, bool InstalledWorker)
    : Window_(Hwnd),
      Receiver_(InstalledWorker),
      HasInstalledReceiver_(!Receiver_ && win::InstalledReceiverAvailable()),
      InstalledReception_(
          HasInstalledReceiver_ && win::IsInstalledReceiverDirectory(ExecutableDirectory())),
      MachineAgent_(InstalledReception_ &&
          GetFileAttributesW((ExecutableDirectory() / L"PaperKiteReceiverAgent.exe").c_str()) != INVALID_FILE_ATTRIBUTES),
      ReceiverPage_(Hwnd),
      Wake_(std::make_shared<workspace::WorkspaceWake>(Hwnd)),
      Channel_(Messenger, "lanremote/workspace", &flutter::StandardMethodCodec::GetInstance()),
      Appearance_(Messenger, "lanremote/appearance", &flutter::StandardMethodCodec::GetInstance()),
      Events_(Messenger, "lanremote/workspace/events", &flutter::StandardMethodCodec::GetInstance())
{
    Appearance_.SetMethodCallHandler(
        [this](const auto& Call, auto Result) { HandleAppearanceCall(Call, Result); });
    Channel_.SetMethodCallHandler(
        [this](const auto& Call, auto Result) { HandleWorkspaceCall(Call, Result); });
    using StreamError = std::unique_ptr<flutter::StreamHandlerError<workspace::Value>>;
    Events_.SetStreamHandler(std::make_unique<flutter::StreamHandlerFunctions<workspace::Value>>(
        [this](const workspace::Value*, std::unique_ptr<flutter::EventSink<workspace::Value>>&& Subscriber)
            -> StreamError
        {
            try
            {
                Initialize();
                Sink_ = std::move(Subscriber);
                LastSnapshot_.reset();
                Wake_->Post();
                return {};
            }
            catch (const std::exception& Error)
            {
                return std::make_unique<flutter::StreamHandlerError<workspace::Value>>(
                    "workspaceUnavailable", win::Utf8(win::WorkspaceError(Error)), nullptr);
            }
        },
        [this](const workspace::Value*) -> StreamError
        {
            Sink_.reset();
            LastSnapshot_.reset();
            return {};
        }));
}

WorkspaceBridge::State::~State()
{
    Closing_ = true;
    Alive_->store(false, std::memory_order_release);
    QualityWindow_.reset();
    Wake_->Stop();
    TailnetBrowser_.Enable(false, {});
    TailnetResponder_.Advertise({}, {}, {});
    CancelDeviceHardware();
    CancelDeviceWallpaper();
    Events_.SetStreamHandler(nullptr);
    Channel_.SetMethodCallHandler(nullptr);
    Appearance_.SetMethodCallHandler(nullptr);
    Sink_.reset();
    KillTimer(Window_, workspace::DiscoveryTimer);
    KillTimer(Window_, workspace::PairingCountdown);
    KillTimer(Window_, workspace::ConnectionDeadline);
    KillTimer(Window_, workspace::ReceptionRetry);
    KillTimer(Window_, workspace::ReceiverNetworkRefresh);
    KillTimer(Window_, workspace::ReceiverStatusPoll);
    MachineDownload_.request_stop();
    KeepAwake_ = win::ScopedSleepInhibitor(false, false);
    WTSUnRegisterSessionNotification(Window_);
    if (LanInterfacesPoll_.valid())
    {
        try
        {
            LanInterfacesPoll_.wait();
        }
        catch (...)
        {
        }
    }
    MediaWarmup_ = {};
    // 先关闭并汇合所有独立 UI 线程的会话窗口，再销毁 Service_，彻底杜绝跨线程输入/重绘回调悬空指针。
    {
        std::scoped_lock Guard(CursorWindowsMutex_);
        CursorWindows_.clear();
    }
    DetachedWindows_.clear();
    ClosingDetachedWindows_.clear();
    Viewer_.reset();
    {
        std::scoped_lock Guard(WorkspaceTaskMutex_);
        WorkspaceTasks_.clear();
    }
    Discovery_.reset();
    Service_.reset();
}

auto WorkspaceBridge::State::LoadPersistedSettings()
    -> void
{
    Profile_ = win::AppDataDirectory();
    FileReceiving_ = !Receiver_ && lr::LoadPermission(Profile_ / L"file-receiving.bin", true);
    ReportAllowed_ = !Receiver_ && lr::LoadPermission(Profile_ / L"allow-report.bin");
    Machine_ = win::ComputerName();
    LocalStatus_.clear();
    if (!Startup_ || !Startup_->Snapshot.CanManage || PersonalMode_)
    {
        Internet_ = NetworkFile_.Read(Profile_ / L"internet.bin", win::LoadInternet);
        NetworkUnavailable_ = NetworkFile_.NeedsSetup();
    }
    if (NetworkUnavailable_)
        Internet_.RouteMode = win::RouteMode::Lan;
    Preferences_ = DeviceFile_.Read(Profile_ / L"device-preferences.bin", win::LoadDevicePreferences);
    DefaultQuality_ = win::LoadQuality(Profile_ / L"video-settings.txt", &DefaultPolicy_);
    SessionUi_ = SessionFile_.Read(Profile_ / L"session-ui.bin", win::ReadSessionPreferences);
    // 被控端默认始终共享系统声音，由主控端决定是否收听或静音。
    HostAudio_ = true;
    MuteHostAudio_ = !Receiver_ && lr::LoadPermission(Profile_ / L"mute-host-audio.bin");
    GamepadDeadzone_ = 0;
    try
    {
        const auto SavedDz = lr::LoadUserSettings(Profile_ / L"gamepad-deadzone.bin");
        if (SavedDz.size() == 2)
        {
            const auto Raw = static_cast<unsigned>(SavedDz[0]) | (static_cast<unsigned>(SavedDz[1]) << 8u);
            GamepadDeadzone_ = static_cast<std::uint16_t>(std::min<unsigned>(Raw, 16000u));
        }
    }
    catch (...)
    {
    }
    VirtualAllowed_ = true;
    ScreenModesAllowed_ = true;
    ScreenScalingAllowed_ = true;
    VirtualStatus_ = win::ProbeVirtualDisplay();
}

auto WorkspaceBridge::State::StartMediaWarmup()
    -> void
{
    const auto Registry = Profile_ / L"gst-registry-flutter-1.28.9-x64.bin";
    const auto GstRoot = ExecutableDirectory() / L"gstreamer";
    const auto GstPlugins = GstRoot / L"lib" / L"gstreamer-1.0";
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    SetEnvironmentVariableW(L"GST_REGISTRY", Registry.c_str());
    if (std::filesystem::is_directory(GstPlugins))
    {
        SetEnvironmentVariableW(L"GST_PLUGIN_PATH", nullptr);
        SetEnvironmentVariableW(L"GST_PLUGIN_PATH_1_0", nullptr);
        SetEnvironmentVariableW(L"GST_PLUGIN_SYSTEM_PATH_1_0", GstPlugins.c_str());
        SetEnvironmentVariableW(L"GST_REGISTRY_UPDATE", L"yes");
        SetEnvironmentVariableW(L"GST_REGISTRY_FORK", L"no");
    }
    TraceStartup("workspace.gstreamer.async");
    // 异步预热 GStreamer，消除主窗口冷启动卡顿（首次连接通过 std::call_once 自动同步等待就绪）。
    MediaWarmup_ = std::jthread(
        [GstRoot, CachePath = Profile_ / L"device_caps.json"](std::stop_token Stop)
        {
            try
            {
                lr::media::Initialize(GstRoot);
                (void)lr::media::LoadOrProbeDeviceCaps(CachePath);
                lr::media::PreloadVideoPlugins(false, Stop, {});
            }
            catch (const std::exception&)
            {
            }
        });
}

auto WorkspaceBridge::State::BuildDesktopOptions()
    -> win::DesktopOptions
{
    win::DesktopOptions Options;
    Options.ClipboardOwner = Window_;
    Options.Internet = Internet_;
    Options.ReceiveAudio = true;
    Options.ShareAudio = true;
    Options.MuteHostAudio = MuteHostAudio_;
    Options.GamepadDeadzone = GamepadDeadzone_;
    Options.PreferUnifiedNvenc = true;
    Options.ListDisplays = true;
    Options.FileTransfer = !Receiver_;
    Options.FileReceiving = FileReceiving_;
    Options.AdaptiveFallback = true;
    Options.AllowVirtualDisplay = !Receiver_ && VirtualAllowed_;
    Options.AllowScreenModes = !Receiver_ && ScreenModesAllowed_;
    Options.AllowScreenScaling = !Receiver_ && ScreenScalingAllowed_;
    Options.RequireLocalConsent = Receiver_;
    Options.ManagedReceiver = Receiver_;
    Options.DefaultClipboardShare = true;
    MachineIdentity_ = false;
    Managed_.reset();
    if (MachineAgent_ && !PersonalMode_)
    {
        if (!Startup_)
        {
            throw std::runtime_error("正在连接本机接收服务，请稍后重试。");
        }
        auto Startup = std::move(*Startup_);
        Startup_.reset();
        Managed_ = std::move(Startup.Snapshot);
        if (Managed_->CanManage && Startup.Identity)
        {
            MachineIdentity_ = true;
            Options.MachineIdentity = std::move(Startup.Identity);
            Options.MachinePeers = Managed_->State.Peers;
            Options.StoreMachinePeer = StoreReceiverPeer;
            // 机器配置不可读时绝不回退到另一身份的网络设置。
            NetworkUnavailable_ = Managed_->NetworkNeedsSetup || !Startup.Network;
            Internet_ = Startup.Network.value_or(win::InternetSettings{});
            if (NetworkUnavailable_)
            {
                Internet_.RouteMode = win::RouteMode::Lan;
            }
            Options.Internet = Internet_;
        }
    }
    Options.AutoDirectNewPeers = !Receiver_ && !NetworkUnavailable_ && !InstalledReception_;
    Options.AutoApproveDirectSessions = !Receiver_ && !NetworkUnavailable_ && !InstalledReception_;
    return Options;
}

auto WorkspaceBridge::State::Initialize()
    -> void
{
    if (Service_)
    {
        return;
    }
    TraceStartup("workspace.initialize.begin");
    LoadPersistedSettings();
    StartMediaWarmup();
    auto Options = BuildDesktopOptions();
    const auto Notify = [Signal = std::weak_ptr(Wake_)]() noexcept
    {
        if (const auto Alive = Signal.lock())
        {
            Alive->Post();
        }
    };
    Options.StateChanged = Notify;
    Options.CursorChanged = [this](lr::CursorShapeId Shape) { DispatchRemoteCursor(Shape); };
    auto DiscoveryService = std::make_unique<win::DiscoveryService>(Notify);
    auto DesktopService = std::make_unique<win::DesktopService>(Profile_, Machine_, Options);
    Discovery_ = std::move(DiscoveryService);
    Service_ = std::move(DesktopService);
    WTSRegisterSessionNotification(Window_, NOTIFY_FOR_THIS_SESSION);
    RefreshDiscovery(Service_->Snapshot(), true);
    Service_->SetTrustedLanDirect(!NetworkUnavailable_ && lr::LoadPermission(Profile_ / L"trusted-lan-direct.bin"));
    if (Receiver_ && !NetworkUnavailable_)
    {
        Service_->SetUnattendedAccess(lr::LoadPermission(Profile_ / L"unattended.bin"));
        RestoreReception();
    }
    else if (!Receiver_ && !InstalledReception_ && !NetworkUnavailable_)
    {
        const bool AutoReceive = lr::LoadPermission(Profile_ / L"receiving-enabled.bin", true);
        if (AutoReceive && !Networks_.empty())
        {
            std::optional<lr::IPv4> PreferredIp;
            bool Readable = true;
            try
            {
                const auto Text = lr::String(lr::LoadUserSettings(Profile_ / L"preferred-interface.bin"));
                PreferredIp = lr::IPv4::Parse(Text);
                if (!Text.empty() && !PreferredIp)
                    throw lr::ProtocolError("invalid preferred interface");
            }
            catch (const std::exception&)
            {
                Readable = false;
                LocalStatus_ = "接收网卡偏好不可用，自动接收已暂停，请重新选择网卡。";
            }
            auto Chosen = PreferredIp
                ? std::ranges::find(Networks_, *PreferredIp, &win::Interface::Address)
                : Networks_.end();
            if (Chosen == Networks_.end())
            {
                Chosen = Networks_.begin();
            }
            if (Readable)
                Service_->Listen(*Chosen);
        }
    }
    SetTimer(Window_, workspace::DiscoveryTimer, 20000, nullptr);
    if (MachineAgent_)
    {
        // SyncedAccount_ 初始为空，首次发布会同步已登录账号。只有失败后才提示重试。
        AccountSyncPending_ = false;
        static_cast<void>(PollMachineReceiver());
        SetTimer(Window_, workspace::ReceiverStatusPoll, 750, nullptr);
    }
    TraceStartup("workspace.initialize.done");
}

auto WorkspaceBridge::State::PollMachineReceiver()
    -> bool
{
    bool Updated = false;
    if (ReceiverPoll_.valid())
    {
        if (ReceiverPoll_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        {
            return false;
        }
        auto Received = ReceiverPoll_.get();
        if (std::exchange(DiscardReceiverPoll_, false))
        {
            ReceiverPoll_ = std::async(std::launch::async, PollReceiverFiles, MachineIdentity_, FileReceiving_);
            return false;
        }
        Managed_ = std::move(Received);
        Updated = true;
        if (Managed_ && MachineIdentity_ && Managed_->Fingerprint != Service_->Fingerprint())
        {
            Managed_.reset();
            LocalStatus_ = "本机接收身份已变更。请结束会话，在托盘退出界面后重新打开纸鸢。";
        }
        if (Managed_ && MachineIdentity_ && Managed_->CanManage)
        {
            if (Managed_->NetworkNeedsSetup && !NetworkUnavailable_)
            {
                NetworkUnavailable_ = true;
                Internet_ = {};
                Internet_.RouteMode = win::RouteMode::Lan;
                Service_->ConfigureInternet(Internet_);
                Discovery_->Browse({});
                Networks_.clear();
                CancelDeviceHardware();
                CancelDeviceWallpaper();
            }
            Service_->RefreshMachinePeers(Managed_->State.Peers);
        }
    }
    ReceiverPoll_ = std::async(std::launch::async, PollReceiverFiles, MachineIdentity_, FileReceiving_);
    return Updated;
}

auto WorkspaceBridge::State::UpdateInputPause()
    -> void
{
    // 仅在本地弹出系统文件选择框时暂停输入，避免主窗口/管理窗口可见导致误触发"无法输入"提示。
    if (Service_)
    {
        Service_->SetLocalInteraction(Picker_.Generation.has_value());
    }
}

auto WorkspaceBridge::State::ShowReceiver(bool Visible, HWND Workspace)
    -> void
{
    if (!Receiver_)
    {
        return;
    }
    ReceiverPage_.Bind(Workspace);
    if (Visible)
    {
        ShowWindow(Window_, IsIconic(Window_) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(Window_);
    }
    else
    {
        ShowWindow(Window_, SW_HIDE);
        UpdateInputPause();
    }
    ReceiverPage_.Publish(Visible);
}

auto WorkspaceBridge::State::NearbyDevices() const -> std::vector<win::DiscoveredDevice>
{
    auto Candidates = Discovery_->Devices();
    if (Internet_.TailnetEnabled && win::runtime::AllowsLan(Internet_.RouteMode) &&
        Tailnet_.Status.State == "connected" && !NetworkUnavailable_)
    {
        Candidates.insert(Candidates.end(), Tailnet_.Devices.begin(), Tailnet_.Devices.end());
    }
    return Candidates;
}

auto WorkspaceBridge::State::RefreshTailnet(const win::DesktopState& Current) -> void
{
    const bool Allowed = Internet_.TailnetEnabled && !NetworkUnavailable_ &&
        win::runtime::AllowsLan(Internet_.RouteMode);
    TailnetBrowser_.Enable(Allowed, [Wake = Wake_] { Wake->Post(); });
    auto Latest = TailnetBrowser_.Snapshot();
    if (Internet_.TailnetEnabled && !Allowed)
    {
        Latest.Status.State = "blocked";
    }
    if (!MachineAgent_)
    {
        const auto& Previous = Tailnet_.Network;
        const auto& Next = Latest.Network;
        if (Next.has_value() != Previous.has_value() || (Next && Previous &&
                (Next->Index != Previous->Index || Next->Address != Previous->Address)))
        {
            Service_->SetTailnetInterface(Next);
        }
        const bool Listening = Allowed && Next && Current.TailnetNetwork &&
            Next->Index == Current.TailnetNetwork->Index && Next->Address == Current.TailnetNetwork->Address;
        TailnetResponder_.Advertise(Listening ? Next : std::nullopt, Machine_, Service_->Fingerprint());
    }
    Tailnet_ = std::move(Latest);
}

auto WorkspaceBridge::State::RefreshDiscovery(const win::DesktopState& Current, bool Force, bool Sync)
    -> void
{
    RefreshTailnet(Current);
    if (NetworkUnavailable_)
        return;
    if (LanInterfacesPoll_.valid() &&
        LanInterfacesPoll_.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    {
        try
        {
            Networks_ = LanInterfacesPoll_.get();
            Discovery_->Browse(Networks_);
        }
        catch (...)
        {
        }
        NextDiscovery_ = lr::Clock::now() + std::chrono::seconds(20);
    }
    if (Force || lr::Clock::now() >= NextDiscovery_)
    {
        if (Sync || Networks_.empty())
        {
            Networks_ = win::LanInterfaces(Receiver_);
            Discovery_->Browse(Networks_);
            NextDiscovery_ = lr::Clock::now() + std::chrono::seconds(20);
        }
        else if (!LanInterfacesPoll_.valid())
        {
            // 将耗时的 COM 网卡/防火墙探测移至后台异步执行，彻底消除 UI 线程每 20s 的 50~300ms 冻结。
            LanInterfacesPoll_ = std::async(std::launch::async,
                [IsReceiver = Receiver_, WakeRef = Wake_]()
                {
                    auto List = win::LanInterfaces(IsReceiver);
                    if (WakeRef)
                    {
                        WakeRef->Post();
                    }
                    return List;
                });
            NextDiscovery_ = lr::Clock::now() + std::chrono::seconds(20);
        }
    }
    const auto Network = Current.LanListening ? Current.Network : std::nullopt;
    const auto Address = Network ? std::optional(Network->Address) : std::nullopt;
    if (Address != Advertised_ || Current.Account.LanTag != AdvertisedAccountTag_ ||
        Current.TrustedLanDirectEnabled != AdvertisedTrustedLanDirect_)
    {
        Discovery_->Advertise(Network, Machine_, Service_->Fingerprint(), Current.Account.LanTag,
            Current.TrustedLanDirectEnabled);
        Advertised_ = Address;
        AdvertisedAccountTag_ = Current.Account.LanTag;
        AdvertisedTrustedLanDirect_ = Current.TrustedLanDirectEnabled;
    }
}

auto WorkspaceBridge::State::DeviceReadAllowed(const lr::Digest& Id, const win::DesktopState& Current,
    bool Wallpaper) const
    -> bool
{
    if (Receiver_ || NetworkUnavailable_ || Id == Service_->Fingerprint() || (MachineIdentity_ &&
        (!Managed_ || !Managed_->CanManage || Managed_->NetworkNeedsSetup ||
            Managed_->Fingerprint != Service_->Fingerprint())))
    {
        return false;
    }
    if (std::ranges::find(Current.Peers, Id, &lr::Peer::Fingerprint) != Current.Peers.end())
    {
        return !MachineIdentity_ ||
            std::ranges::find(Managed_->State.Peers, Id, &lr::Peer::Fingerprint) != Managed_->State.Peers.end();
    }
    if (!Wallpaper || !Current.Account.LanTag || !win::runtime::AllowsLan(Internet_.RouteMode)) return false;
    const auto Nearby = Discovery_->Devices();
    const auto Seen = FindNearby(Nearby, Id);
    return Seen != Nearby.end() && !Seen->Tailnet && Seen->Address.Port == lr::ControlPort &&
        Seen->AccountTag == Current.Account.LanTag;
}

auto WorkspaceBridge::State::HandleDeviceRead(const flutter::MethodCall<workspace::Value>& Call,
    std::unique_ptr<flutter::MethodResult<workspace::Value>>& Result)
    -> void
{
    const auto* Args = Call.arguments() ? std::get_if<workspace::Map>(Call.arguments()) : nullptr;
    const auto Id = Args ? lr::Unhex(workspace::Text(*Args, "id")) : std::nullopt;
    if (!Id)
    {
        throw std::runtime_error("设备 ID 无效。");
    }
    if (Call.method_name() == "cancelDeviceWallpaper")
    {
        if (DeviceWallpaper_ && DeviceWallpaper_->Id == *Id) CancelDeviceWallpaper();
        Result->Success();
        return;
    }
    if (Call.method_name() == "cancelDeviceHardware")
    {
        if (DeviceHardware_ && DeviceHardware_->Id == *Id)
        {
            CancelDeviceHardware();
        }
        Result->Success();
        return;
    }
    if (!Service_ || !Discovery_)
    {
        throw std::runtime_error("设备列表尚未就绪，请稍后重试。");
    }
    if (NetworkUnavailable_)
    {
        throw std::runtime_error("原网络设置无法读取，请先在设置中确认并保存网络偏好。");
    }
    if (!DeviceReadAllowed(*Id, Service_->Snapshot(), Call.method_name() == "deviceWallpaper"))
    {
        if (Call.method_name() == "deviceWallpaper")
        {
            Result->Success(workspace::Value(lr::Bytes{}));
            return;
        }
        throw std::runtime_error("无法验证此设备的配对授权，请检查配对和本机接收服务状态。");
    }
    const auto Nearby = NearbyDevices();
    const auto Seen = FindNearby(Nearby, *Id);
    const auto Hint = Seen == Nearby.end() ? std::nullopt : std::optional(Seen->Address);
    if (Call.method_name() == "deviceWallpaper")
    {
        CancelDeviceWallpaper();
        const auto Cached = lr::Unhex(workspace::Text(*Args, "cached"));
        DeviceWallpaper_.emplace(*Id, Service_->QueryDeviceWallpaper(*Id, Hint, Cached), std::move(Result));
        return;
    }
    std::optional<lr::IPv4> Confirmed;
    if (Call.method_name() == "windowsRdp")
    {
        const auto Text = workspace::Text(*Args, "address");
        Confirmed = lr::IPv4::Parse(Text);
        if (!Confirmed || Confirmed->Str() != Text || !workspace::Provided(*Args, "confirmed") ||
            !workspace::Toggle(*Args, "confirmed"))
            throw std::runtime_error("请先在设备详情中确认远程桌面的地址。");
        CheckRdpTarget(*Id, *Confirmed);
    }
    CancelDeviceHardware();
    DeviceHardware_.emplace(*Id, Service_->QueryDeviceHardware(*Id, Hint, Confirmed.has_value()),
        std::move(Result), Confirmed);
}

auto WorkspaceBridge::State::CancelDeviceWallpaper() -> void
{
    if (!DeviceWallpaper_) return;
    auto Request = std::move(*DeviceWallpaper_);
    DeviceWallpaper_.reset();
    Service_->CancelDeviceWallpaper();
    Request.Result->Success();
}

auto WorkspaceBridge::State::FinishDeviceWallpaper(const win::DesktopState& Current) -> void
{
    if (!DeviceWallpaper_) return;
    if (!DeviceReadAllowed(DeviceWallpaper_->Id, Current, true))
    {
        CancelDeviceWallpaper();
        return;
    }
    if (DeviceWallpaper_->Completion.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    auto Request = std::move(*DeviceWallpaper_);
    DeviceWallpaper_.reset();
    try
    {
        auto Image = Request.Completion.get();
        if (Image) Request.Result->Success(workspace::Value(std::move(*Image)));
        else Request.Result->Success();
    }
    catch (const std::future_error&)
    {
        Request.Result->Success();
    }
}

auto WorkspaceBridge::State::CancelDeviceHardware()
    -> void
{
    if (DeviceHardware_)
    {
        auto Request = std::move(*DeviceHardware_);
        DeviceHardware_.reset();
        Service_->CancelDeviceHardware();
        Request.Result->Error("deviceHardwareCancelled", "已取消硬件查询。");
    }
}

auto WorkspaceBridge::State::FinishDeviceHardware(const win::DesktopState& Current)
    -> void
{
    if (!DeviceHardware_)
    {
        return;
    }
    if (!DeviceReadAllowed(DeviceHardware_->Id, Current))
    {
        CancelDeviceHardware();
        return;
    }
    if (DeviceHardware_->Completion.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
    {
        return;
    }
    auto Request = std::move(*DeviceHardware_);
    DeviceHardware_.reset();
    try
    {
        auto Reply = Request.Completion.get();
        if (!Reply.Error.empty())
        {
            Request.Result->Error("deviceHardware", Reply.Error);
            return;
        }
        if (Request.ConfirmedRdp)
        {
            // 发现报文只是候选。必须用同一地址的已配对 TLS 对端作证，禁止拿中继查询结果放行。
            if (Reply.VerifiedAddress != Request.ConfirmedRdp)
                throw std::runtime_error("未能直连核实这台电脑的地址。请确认双方在同一局域网或组网中。");
            CheckRdpTarget(Request.Id, *Request.ConfirmedRdp);
            workspace::WindowsRdp::Launch(*Request.ConfirmedRdp);
            Request.Result->Success();
            return;
        }
        Request.Result->Success(workspace::Value(std::move(Reply.Json)));
    }
    catch (const std::future_error&)
    {
        Request.Result->Error("deviceHardware", "硬件查询已中断，请重试。");
    }
    catch (const std::runtime_error& Error)
    {
        Request.Result->Error("windowsRdp", Error.what());
    }
}

auto WorkspaceBridge::State::UpdateReceiverAccount()
    -> void
{
    if (!MachineIdentity_)
    {
        return;
    }
    if (AccountDelivery_.valid())
    {
        if (AccountDelivery_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        {
            return;
        }
        if (AccountDelivery_.get())
        {
            SyncedAccount_ = SendingAccount_;
            AccountSyncPending_ = false;
            NextAccountRetry_ = {};
        }
        else
        {
            AccountSyncPending_ = true;
            if (!SignOutRequested_ || !SendingAccount_.second)
                NextAccountRetry_ = lr::Clock::now() + std::chrono::seconds(5);
        }
        SendingAccount_ = {};
    }
    const auto Local = Service_->AccountLanCredentials();
    if (SignOutRequested_ && !AccountSyncPending_ && !SyncedAccount_.second)
    {
        // 代理可能在个人工作区处理完退出之前确认清除，不能把仍在退出的旧账号重新同步回去。
        if (Local.second && ExplicitAccount_.empty())
            return;
        SignOutRequested_ = false;
    }
    const auto Wanted = SignOutRequested_ ? AccountIdentity{} : Local;
    if ((!AccountSyncPending_ && !SignOutRequested_ && Wanted == SyncedAccount_) ||
        !Managed_ || !Managed_->CanManage || Managed_->Fingerprint != Service_->Fingerprint() ||
        lr::Clock::now() < NextAccountRetry_)
    {
        return;
    }
    const bool Explicit = Wanted.second && !ExplicitAccount_.empty() && ExplicitAccount_ == Wanted.first;
    if (Explicit)
        ExplicitAccount_.clear();
    SendingAccount_ = Wanted;
    AccountDelivery_ = std::async(std::launch::async,
        [Wanted, Explicit, Wake = Wake_]
        {
            bool Stored = false;
            try
            {
                Stored = SyncReceiverAccount(Wanted.first, Wanted.second, Explicit);
            }
            catch (const std::exception&)
            {
            }
            Wake->Post();
            return Stored;
        });
}

auto WorkspaceBridge::State::Publish(bool Deadline)
    -> void
{
    FinishRelayJoin();
    FinishVirtualInstall();
    auto Current = Service_->Snapshot();
    FinishDeviceHardware(Current);
    FinishDeviceWallpaper(Current);
    UpdateReceiverAccount();
    UpdateKeepAwake(Current);
    if (Receiver_ && Current.Confirmation && Current.Confirmation->Id != ShownConfirmation_)
    {
        ShownConfirmation_ = Current.Confirmation->Id;
        ShowReceiver(true);
    }
    RefreshDiscovery(Current);
    UpdateViewer(Current, Deadline);
    if (QualityWindow_)
    {
        QualityWindow_->Publish();
    }
    auto Effective = WithMachineReceiver(std::move(Current));
    const auto& Active = Effective.Session;
    if (!Active.Hosting && Active.Tool == win::SessionTool::Files && Active.Phase == lr::Phase::Streaming &&
        Active.File.Available && OpenedFileSession_ != Active.Generation)
    {
        OpenedFileSession_ = Active.Generation;
        OpenPanel_ = "files";
        ++PanelRevision_;
    }
    if (FilePicker_ && (Active.Phase != lr::Phase::Streaming || Active.Generation != Picker_.Generation))
    {
        DismissFilePicker();
    }
    if (DownloadResult_->exchange(0) < 0) LocalStatus_ = "接收未完成，请确认目标不存在且空间足够。";
    if (FileReceiving_ && Active.File.Phase == lr::FilePhase::Incoming && Active.File.Available &&
        (SeenFile_ != Active.File.Id || SeenFileGeneration_ != Active.Generation))
    {
        SeenFile_ = Active.File.Id;
        SeenFileGeneration_ = Active.Generation;
        OpenPanel_ = "files";
        ++PanelRevision_;
        ShowWorkspace();
    }
    if (MachineAgent_ && Effective.Confirmation && Effective.Confirmation->Id != ShownConfirmation_)
    {
        ShownConfirmation_ = Effective.Confirmation->Id;
        ShowWorkspace();
    }
    if (!Effective.Confirmation)
        ShownConfirmation_ = 0;
    const bool NeedsCountdown =
        ((Effective.Pairing.has_value() || !Effective.ShortPairingCode.empty()) &&
            !Effective.PairingPermanent) ||
        Effective.Assistance.Key.has_value();
    if (NeedsCountdown != Countdown_)
    {
        Countdown_ = NeedsCountdown;
        if (Countdown_)
        {
            SetTimer(Window_, workspace::PairingCountdown, 1000, nullptr);
        }
        else
        {
            KillTimer(Window_, workspace::PairingCountdown);
        }
    }
    if (!Sink_)
    {
        return;
    }
    // 会话窗口继续实时刷新。工作区的纯遥测推送限制在 350ms 一次，控件状态变化立即发布。
    const auto NowPush = lr::Clock::now();
    const auto Controls = workspace::VisibleControls(Effective);
    if (Effective.Session.Phase == lr::Phase::Streaming && !Deadline && LastSnapshot_ &&
        NowPush - LastFlutterPush_ < std::chrono::milliseconds(350) && Controls == LastControls_ &&
        Effective.Status == LastFlutterStatus_ && Effective.Session.VideoTransition == LastFlutterTransition_)
    {
        return;
    }
    auto Next = WorkspaceSnapshot(Effective);
    if (LastSnapshot_ && *LastSnapshot_ == Next)
    {
        return;
    }
    LastFlutterPush_ = NowPush;
    LastControls_ = Controls;
    LastFlutterStatus_ = std::move(Effective.Status);
    LastFlutterTransition_ = std::move(Effective.Session.VideoTransition);
    LastSnapshot_ = std::move(Next);
    Sink_->Success(*LastSnapshot_);
}

WorkspaceBridge::WorkspaceBridge(flutter::BinaryMessenger* Messenger, HWND Window, bool Receiver)
    : Implementation(std::make_unique<State>(Messenger, Window, Receiver))
{
    if (Receiver)
    {
        ChangeWindowMessageFilterEx(Window, win::ShowReceiverMessage(), MSGFLT_ALLOW, nullptr);
        ChangeWindowMessageFilterEx(Window, win::TrackReceiverMessage(), MSGFLT_ALLOW, nullptr);
        try
        {
            Implementation->Initialize();
        }
        catch (const std::exception&)
        {
            Implementation->ShowReceiver(true);
        }
    }
    else if (Implementation->InstalledReception_ && !Implementation->MachineAgent_)
    {
        Implementation->ReceiverPage_.Track();
    }
}

WorkspaceBridge::~WorkspaceBridge() = default;

bool WorkspaceBridge::DeferCloseForFilePicker() noexcept
{
    return Implementation->DeferCloseForFilePicker();
}

void WorkspaceBridge::ShowReceiver(bool Visible, HWND Workspace) noexcept
{
    Implementation->ShowReceiver(Visible, Workspace);
}

bool WorkspaceBridge::ReceiverViewVisible() const noexcept
{
    return Implementation->ReceiverPage_.IsHidden();
}

void WorkspaceBridge::SetBackdropActive(bool Active) noexcept
{
    Implementation->BackdropActive_ = Active;
    Implementation->NotifySystemAppearanceChanged();
}

void WorkspaceBridge::HandleMessage(UINT Message, WPARAM Parameter, LPARAM Value) noexcept
{
    if (Implementation->Receiver_ && Message && Message == win::TrackReceiverMessage())
    {
        Implementation->ReceiverPage_.Bind(reinterpret_cast<HWND>(Parameter));
        if (IsWindowVisible(Implementation->Window_))
        {
            Implementation->ReceiverPage_.Publish(true);
        }
        return;
    }
    if (!Implementation->Receiver_ &&
        Implementation->ReceiverPage_.HandleMessage(Message, Parameter, Value))
    {
        return;
    }
    if (!Implementation->Service_)
    {
        return;
    }
    try
    {
        if (!Implementation->Receiver_ && (Message == ShowWorkspaceSettings || Message == ShowWorkspaceReceiver))
        {
            Implementation->OpenPanel_ = Message == ShowWorkspaceSettings ? "settings" : "receiver";
            ++Implementation->PanelRevision_;
            Implementation->Publish(true);
            return;
        }
        if (Message == WM_TIMER && Parameter == workspace::ReceiverStatusPoll &&
            Implementation->MachineAgent_)
        {
            if (Implementation->PollMachineReceiver())
            {
                Implementation->Publish();
            }
            return;
        }
        if (Message == ReceiverNetworkChanged && Implementation->Receiver_)
        {
            if (!Implementation->NetworkRefreshPending_)
            {
                Implementation->NetworkRefreshPending_ =
                    SetTimer(Implementation->Window_, workspace::ReceiverNetworkRefresh, 350, nullptr) != 0;
            }
            return;
        }
        if (Message == WM_TIMER && Parameter == workspace::ReceiverNetworkRefresh)
        {
            KillTimer(Implementation->Window_, workspace::ReceiverNetworkRefresh);
            Implementation->NetworkRefreshPending_ = false;
            Implementation->RestoreReception(true, true);
            Implementation->Publish();
            return;
        }
        if (Message == workspace::OpenFilePicker)
        {
            Implementation->OpenPendingFilePicker();
            return;
        }
        if (Message == workspace::RunWorkspaceTask)
        {
            Implementation->DrainWorkspaceTasks();
            return;
        }
        if (Message == workspace::WorkspaceChanged)
        {
            Implementation->Wake_->AllowNext();
            Implementation->Publish();
            return;
        }
        if (Message == WM_TIMER &&
            (Parameter == workspace::DiscoveryTimer || Parameter == workspace::PairingCountdown))
        {
            Implementation->Publish();
        }
        if (Message == WM_TIMER && Parameter == workspace::ReceptionRetry)
        {
            Implementation->RestoreReception(true);
            Implementation->Publish();
        }
        if (Message == WM_ACTIVATE && LOWORD(Parameter) != WA_INACTIVE && Implementation->Receiver_)
        {
            Implementation->RefreshDiscovery(Implementation->Service_->Snapshot(), true);
            Implementation->Publish(true);
        }
        if (Message == WM_TIMER && Parameter == workspace::ConnectionDeadline)
        {
            KillTimer(Implementation->Window_, workspace::ConnectionDeadline);
            Implementation->Publish(true);
        }
        if (Message == WM_DISPLAYCHANGE)
        {
            Implementation->CachedLocalMonitor_ = nullptr;
            Implementation->VirtualStatus_ = win::ProbeVirtualDisplay();
            Implementation->Service_->DisplayChanged();
            Implementation->Wake_->Post();
        }
        if (Message == WM_WTSSESSION_CHANGE && Parameter == WTS_SESSION_LOCK)
        {
            Implementation->Service_->Interrupted();
        }
        if (Message == WM_WTSSESSION_CHANGE && Parameter == WTS_SESSION_UNLOCK &&
            Implementation->Receiver_)
        {
            Implementation->RestoreReception(true);
        }
        if (Implementation->Receiver_ && (Message == WM_WINDOWPOSCHANGED || Message == WM_SIZE))
        {
            Implementation->UpdateInputPause();
        }
    }
    catch (const std::exception&)
    {
        Implementation->Service_->Disconnect();
    }
}
