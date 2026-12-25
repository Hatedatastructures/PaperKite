#include "BridgeState.hpp"
#include "../../windows/runner/SessionQualityWindow.hpp"

#include <platform/windows/Credentials.hpp>
#include <platform/windows/ReceiverPipe.hpp>
#include <platform/windows/System.hpp>
#include <network/signaling/Hub.hpp>

#include <dwmapi.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <stdexcept>
#include <thread>
#include <utility>

namespace
{

    namespace win = lr::windows;

} // namespace

auto WorkspaceBridge::State::HandleAppearanceCall(const flutter::MethodCall<workspace::Value>& Call,
    std::unique_ptr<flutter::MethodResult<workspace::Value>>& Result)
    -> void
{
    try
    {
        if (Call.method_name() == "read")
        {
            const auto Mode = AppearanceFile_.Read(win::AppDataDirectory() / L"appearance.bin", win::ReadAppearance);
            Result->Success(Mode == "light" || Mode == "dark" || Mode == "system"
                    ? workspace::Value(Mode)
                    : workspace::Value());
        }
        else if (Call.method_name() == "write")
        {
            const auto* Mode = Call.arguments() ? std::get_if<std::string>(Call.arguments()) : nullptr;
            if (!Mode || (*Mode != "light" && *Mode != "dark" && *Mode != "system"))
            {
                throw std::runtime_error("请选择有效的主题。");
            }
            // 首次读取未完成时用户也可能已选择主题，写入前独立确认可写路径。
            (void)AppearanceFile_.Read(win::AppDataDirectory() / L"appearance.bin", win::ReadAppearance);
            lr::SaveUserSettings(AppearanceFile_.ForSave(), lr::ToBytes(*Mode));
            Result->Success();
        }
        else if (Call.method_name() == "accent")
        {
            Result->Success(workspace::Value(win::detail::ReadWindowAccents().Argb(DarkMode_)));
        }
        else if (Call.method_name() == "palette")
        {
            const auto Accents = win::detail::ReadWindowAccents();
            Result->Success(workspace::EncodeMap({{"accentLight", Accents.Argb(false)}, {"accentDark", Accents.Argb(true)}}));
        }
        else if (Call.method_name() == "transparency")
        {
            Result->Success(workspace::Value(BackdropActive_));
        }
        else if (Call.method_name() == "apply")
        {
            const auto* Dark = Call.arguments() ? std::get_if<bool>(Call.arguments()) : nullptr;
            if (!Dark)
            {
                throw std::runtime_error("无法识别窗口主题。");
            }
            DarkMode_ = *Dark;
            const BOOL Immersive = DarkMode_;
            DwmSetWindowAttribute(Window_, DWMWA_USE_IMMERSIVE_DARK_MODE, &Immersive, sizeof(Immersive));
            PhoneControl_.SetDarkTheme(DarkMode_);
            if (QualityWindow_)
                QualityWindow_->SetDarkTheme(DarkMode_);
            if (Viewer_)
            {
                Viewer_->SetDarkTheme(DarkMode_);
            }
            for (auto& [DisplayId, Sub] : DetachedWindows_)
            {
                static_cast<void>(DisplayId);
                if (Sub)
                {
                    Sub->SetDarkTheme(DarkMode_);
                }
            }
            Result->Success();
        }
        else
        {
            Result->NotImplemented();
        }
    }
    catch (const std::exception&)
    {
        Result->Error("appearanceUnavailable", "无法读取或保存窗口主题。请重试。");
    }
}

auto WorkspaceBridge::State::NotifySystemAppearanceChanged() noexcept
    -> void
{
    try
    {
        const bool Transparent = BackdropActive_;
        const auto Accents = win::detail::ReadWindowAccents();
        if (LastSystemTransparent_ != Transparent || LastSystemAccents_ != Accents)
        {
            const bool Initial = !LastSystemTransparent_.has_value();
            LastSystemTransparent_ = Transparent;
            LastSystemAccents_ = Accents;
            if (Initial)
            {
                // 首次构建时 Flutter 会主动读取，避免把启动前的窗口状态排入消息队列。
                return;
            }
            Appearance_.InvokeMethod("systemChanged",
                std::make_unique<workspace::Value>(workspace::Map{
                    {workspace::Value("transparency"), workspace::Value(Transparent)},
                    {workspace::Value("accent"), workspace::Value(Accents.Argb(DarkMode_))},
                    {workspace::Value("accentLight"), workspace::Value(Accents.Argb(false))},
                    {workspace::Value("accentDark"), workspace::Value(Accents.Argb(true))},
                }));
        }
    }
    catch (const std::exception&)
    {
    }
}

auto WorkspaceBridge::State::RestoreReception(bool Refresh, bool NetworkChanged)
    -> void
{
    if (NetworkUnavailable_)
        return;
    const auto Path = Profile_ / L"receiver-interface.bin";
    if (!ReceptionPreferenceRead_)
    {
        try
        {
            ReceptionPreference_ =
                win::ReceiverInterfacePreference::Decode(lr::String(lr::LoadUserSettings(Path)));
            ReceptionPreferenceRead_ = true;
        }
        catch (const std::system_error&)
        {
            LocalStatus_ = "暂时无法读取接收网卡设置。";
            SetTimer(Window_, workspace::ReceptionRetry, 2000, nullptr);
            return;
        }
        catch (const std::exception&)
        {
            LocalStatus_ = "接收网卡设置无效，请重新选择。";
            KillTimer(Window_, workspace::ReceptionRetry);
            return;
        }
    }
    const auto Current = Service_->Snapshot();
    if (!ReceptionPreference_ || (Current.Accepting && !NetworkChanged))
    {
        KillTimer(Window_, workspace::ReceptionRetry);
        return;
    }
    SetTimer(Window_, workspace::ReceptionRetry, 2000, nullptr);
    if (Refresh)
    {
        RefreshDiscovery(Current, true, NetworkChanged);
    }
    if (const auto* Network = ReceptionPreference_->Find(Networks_, workspace::AdapterGuid))
    {
        const auto& Bound = Current.Network;
        const bool SameInterface = Bound && Bound->Index == Network->Index &&
            Bound->Address == Network->Address && Bound->Prefix == Network->Prefix;
        if (SameInterface)
        {
            Service_->RefreshHubRegistration();
        }
        else
        {
            Service_->Listen(*Network);
        }
        if (ReceptionPreference_->Adapter.empty())
        {
            auto Guid = workspace::AdapterGuid(Network->Index);
            if (!Guid.empty())
            {
                ReceptionPreference_->Adapter = std::move(Guid);
                try
                {
                    lr::SaveUserSettings(Path, lr::ToBytes(ReceptionPreference_->Encode()));
                }
                catch (const std::exception&)
                {
                    LocalStatus_ = "已开启接收，但无法保存网卡标识。";
                }
            }
        }
    }
    else if (Current.Accepting)
    {
        Service_->Listen(std::nullopt);
    }
}

auto WorkspaceBridge::State::UpdateKeepAwake(const win::DesktopState& Current)
    -> void
{
    const bool ShouldKeepAwake =
        Receiver_ && ReceptionPreference_.has_value() && Current.UnattendedAccessEnabled;
    if (ShouldKeepAwake != KeepAwake_.Active())
    {
        KeepAwake_ = win::ScopedSleepInhibitor(ShouldKeepAwake, false);
    }
}

auto WorkspaceBridge::State::ConfigureHub(const workspace::Map& Args)
    -> void
{
    if (RelayJoin_)
    {
        throw std::runtime_error("请等待当前中转登记完成。");
    }
    auto Updated = Internet_;
    if (workspace::Provided(Args, "tailnetEnabled"))
    {
        if (NetworkUnavailable_)
        {
            throw std::runtime_error("请先恢复原网络设置，再更改异地访问。");
        }
        Updated.TailnetEnabled = workspace::Toggle(Args, "tailnetEnabled");
        if (Updated.TailnetEnabled && !win::runtime::AllowsLan(Updated.RouteMode))
        {
            throw std::runtime_error("当前连接方式不允许直连。请在高级设置中选择自动选路。");
        }
        SaveNetwork(std::move(Updated));
        return;
    }
    const bool EditingServer = workspace::Provided(Args, "enabled");
    if (EditingServer)
    {
        Updated.Enabled = workspace::Toggle(Args, "enabled");
        Updated.UseHub = true;
    }
    if (workspace::Provided(Args, "routeMode"))
    {
        Updated.RouteMode = win::ParseRouteMode(workspace::Text(Args, "routeMode"));
    }
    if (workspace::Provided(Args, "portMapping"))
    {
        Updated.PortMapping = win::ParsePortMapping(workspace::Text(Args, "portMapping"));
    }
    if (workspace::Provided(Args, "mappedAddress"))
    {
        const auto Mapped = lr::IPv4::Parse(workspace::Text(Args, "mappedAddress"));
        if (!Mapped || !Mapped->IsPublicUnicast())
        {
            throw std::runtime_error("请输入路由器的公网 IPv4。");
        }
        Updated.MappedAddress = *Mapped;
    }
    auto Proxy = Updated.Proxy;
    if (workspace::Provided(Args, "proxyKind"))
    {
        Proxy.Type = lr::ParseProxyType(workspace::Text(Args, "proxyKind"));
        if (Proxy.Type == lr::ProxyType::None)
        {
            Proxy = {};
        }
    }
    if (Proxy.Type != lr::ProxyType::None)
    {
        if (workspace::Provided(Args, "proxyHost"))
        {
            Proxy.Host = workspace::Text(Args, "proxyHost");
        }
        if (workspace::Provided(Args, "proxyPort"))
        {
            Proxy.Port = workspace::Limit(Args, "proxyPort", Proxy.Port, 1, 65535);
        }
        if (workspace::Provided(Args, "proxyUser"))
        {
            Proxy.User = workspace::Text(Args, "proxyUser");
        }
        if (Proxy.Type != Updated.Proxy.Type || Proxy.Host != Updated.Proxy.Host ||
            Proxy.Port != Updated.Proxy.Port || Proxy.User != Updated.Proxy.User)
        {
            Proxy.Password.clear();
        }
        if (workspace::Provided(Args, "proxyPassword"))
        {
            Proxy.Password = workspace::Text(Args, "proxyPassword");
        }
    }
    Updated.Proxy = std::move(Proxy);
    if (EditingServer && Updated.Enabled)
    {
        const auto Address = lr::IPv4::Parse(workspace::Text(Args, "address"));
        const auto Port = workspace::Integer(Args, "port");
        const auto Pin = lr::Unhex(workspace::Text(Args, "pin"));
        if (!Address || !win::ValidHubAddress(*Address) || Port <= 0 || Port > 65535 || !Pin)
        {
            throw std::runtime_error("请检查服务器 IPv4、TCP 端口与 64 位十六进制证书指纹。");
        }
        Updated.HubAddress = *Address;
        Updated.HubPort = static_cast<unsigned>(Port);
        Updated.HubCertificate = Pin;
    }
    if (EditingServer && !Updated.Enabled && win::ProxyForHub(Updated.RouteMode))
    {
        Updated.RouteMode = win::RouteMode::Automatic;
    }
    if (win::ProxyForHub(Updated.RouteMode) && (!Updated.Enabled || !Updated.UseHub))
    {
        throw std::runtime_error("代理模式需要启用已核验证书的自建服务。");
    }
    SaveNetwork(std::move(Updated));
}

auto WorkspaceBridge::State::ReloadPreferences()
    -> void
{
    const auto Current = Service_->Snapshot();
    if (Current.Session.Phase != lr::Phase::Disconnected || Current.Adding || RelayJoin_ ||
        (Managed_ && Managed_->State.Session.Phase != lr::Phase::Disconnected))
    {
        throw std::runtime_error("请等待连接或会话结束后再重新读取设置。");
    }
    if (DeviceFile_.ReadOnly())
    {
        Preferences_ = DeviceFile_.Read(Profile_ / L"device-preferences.bin", win::LoadDevicePreferences);
    }
    if (SessionFile_.ReadOnly())
    {
        SessionUi_ = SessionFile_.Read(Profile_ / L"session-ui.bin", win::ReadSessionPreferences);
    }
    if (AppearanceFile_.ReadOnly() && AppearanceFile_.Recovered())
    {
        const auto Mode = AppearanceFile_.Read(Profile_ / L"appearance.bin", win::ReadAppearance);
        if (!Mode.empty())
        {
            Appearance_.InvokeMethod("preferenceReloaded", std::make_unique<workspace::Value>(Mode));
        }
    }
    std::optional<win::InternetSettings> Loaded;
    if (MachineIdentity_ && (NetworkUnavailable_ || (Managed_ && Managed_->InterfaceNeedsSetup)))
    {
        if (!Managed_ || !Managed_->CanManage || Managed_->Fingerprint != Service_->Fingerprint())
        {
            throw std::runtime_error("本机接收服务尚未就绪，请稍后重试。");
        }
        const auto Reply = win::CallReceiverPipe("PREFERENCES-RELOAD");
        auto Latest = ReadReceiverSnapshot();
        if (!Latest || !Latest->CanManage || Latest->Fingerprint != Service_->Fingerprint())
        {
            throw std::runtime_error("无法确认接收服务状态，请稍后重试。");
        }
        DiscardReceiverPoll_ = ReceiverPoll_.valid();
        Managed_ = std::move(Latest);
        if (!Reply || *Reply != "OK")
        {
            Wake_->Post();
            throw std::runtime_error("接收设置仍不可读，原文件已保留。请关闭占用它的程序再重试。");
        }
        if (NetworkUnavailable_ && !Managed_->NetworkNeedsSetup)
        {
            Loaded = ReadReceiverNetwork();
            if (!Loaded)
            {
                Wake_->Post();
                throw std::runtime_error("接收服务已恢复，但尚未读到原网络设置，请重新读取。");
            }
        }
    }
    else if (!MachineIdentity_ && NetworkUnavailable_)
    {
        auto Saved = NetworkFile_.Read(Profile_ / L"internet.bin", win::LoadInternet);
        if (!NetworkFile_.NeedsSetup())
        {
            Loaded = std::move(Saved);
        }
    }
    if (Loaded)
    {
        Service_->ConfigureInternet(*Loaded);
        Internet_ = std::move(*Loaded);
        NetworkUnavailable_ = false;
        RefreshDiscovery(Current, true);
    }
    Wake_->Post();
    if (DeviceFile_.ReadOnly() || SessionFile_.ReadOnly() ||
        (AppearanceFile_.Recovered() && AppearanceFile_.ReadOnly()) ||
        (!MachineIdentity_ && NetworkFile_.ReadOnly()) ||
        (MachineIdentity_ && Managed_ && (Managed_->InterfaceReadOnly || Managed_->NetworkReadOnly)))
    {
        throw std::runtime_error("部分设置仍不可读，已保留原件。请检查文件是否被占用后重试。");
    }
    LocalStatus_ = "已重新读取可用的设置。";
}

auto WorkspaceBridge::State::SaveNetwork(win::InternetSettings Updated)
    -> void
{
    win::ValidateInternet(Updated);
    if (MachineIdentity_)
    {
        if (!Managed_ || !Managed_->CanManage || Managed_->Fingerprint != Service_->Fingerprint() ||
            Managed_->NetworkReadOnly || (NetworkUnavailable_ && !Managed_->NetworkNeedsSetup))
        {
            throw std::runtime_error("当前接收服务网络设置不可写，请先重新读取原设置。");
        }
        const auto Reply = win::CallReceiverPipe("NETWORK " + lr::String(win::EncodeInternet(Updated)));
        if (Reply && *Reply == "ERR preference-not-saved")
        {
            throw std::runtime_error("无法保存接收服务网络偏好。原文件已保留，请在设置中重新读取。");
        }
        if (!Reply || *Reply != "OK")
        {
            throw std::runtime_error("本机接收服务未能确认网络设置，请稍后重新读取。");
        }
        DiscardReceiverPoll_ = ReceiverPoll_.valid();
        Managed_->NetworkNeedsSetup = false;
        Managed_->NetworkReadOnly = false;
        Managed_->NetworkRetryable = false;
    }
    else
    {
        win::SaveInternet(NetworkFile_.ForSave(), Updated);
        NetworkFile_.Saved();
    }
    Service_->ConfigureInternet(Updated);
    Internet_ = std::move(Updated);
    if (std::exchange(NetworkUnavailable_, false))
        RefreshDiscovery(Service_->Snapshot(), true);
    else
        RefreshTailnet(Service_->Snapshot());
}

auto WorkspaceBridge::State::JoinRelay(const workspace::Value* Payload,
    std::unique_ptr<flutter::MethodResult<workspace::Value>>& Result)
    -> void
{
    if (RelayJoin_)
    {
        throw std::runtime_error("请等待当前中转登记完成。");
    }
    const auto* Args = Payload ? std::get_if<workspace::Map>(Payload) : nullptr;
    const auto Code =
        Args ? lr::RelayConnectionCode::Parse(workspace::Text(*Args, "connectionCode")) : std::nullopt;
    if (!Code || !win::ValidHubAddress(Code->Service.Ip))
    {
        throw std::runtime_error("连接码不完整或格式有误，请重新复制。");
    }
    const auto Current = Service_->Snapshot();
    if (Current.HubOnline && Internet_.Enabled && Internet_.UseHub &&
        Internet_.HubAddress == Code->Service.Ip && Internet_.HubPort == Code->Service.Port &&
        Internet_.HubCertificate == Code->Certificate)
    {
        Result->Success();
        return;
    }
    if (Current.Session.Phase != lr::Phase::Disconnected)
    {
        throw std::runtime_error("请先结束当前远控，再更换中转服务。");
    }
    auto Updated = Internet_;
    Updated.Enabled = Updated.UseHub = true;
    Updated.HubAddress = Code->Service.Ip;
    Updated.HubPort = Code->Service.Port;
    Updated.HubCertificate = Code->Certificate;
    if (Updated.RouteMode == win::RouteMode::Lan)
    {
        Updated.RouteMode = win::RouteMode::Automatic;
    }
    auto Task = std::make_shared<std::promise<std::string>>();
    auto Completion = Task->get_future();
    Service_->VerifyRelayEnrollment(Updated, Code->Invitation,
        [Task, WakeRef = Wake_](std::string Error)
        {
            Task->set_value(std::move(Error));
            WakeRef->Post();
        });
    RelayJoin_.emplace(RelayJoinRequest{std::move(Updated), std::move(Completion), std::move(Result)});
}

auto WorkspaceBridge::State::FinishRelayJoin()
    -> void
{
    if (!RelayJoin_ ||
        RelayJoin_->Completion.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
    {
        return;
    }
    auto Request = std::move(*RelayJoin_);
    RelayJoin_.reset();
    try
    {
        const auto Error = Request.Completion.get();
        if (!Error.empty())
        {
            Request.Result->Error("relayEnrollment", Error);
            return;
        }
        if (Service_->Snapshot().Session.Phase != lr::Phase::Disconnected)
        {
            Request.Result->Error("relayEnrollment",
                "设备已通过中转验证。请结束当前远控，再用同一连接码保存设置。");
            return;
        }
        SaveNetwork(std::move(Request.Settings));
        LocalStatus_ = "本机已登记到中转服务。";
        Request.Result->Success();
    }
    catch (const std::exception&)
    {
        Request.Result->Error("relayEnrollment",
            "无法保存中转设置。请检查本机配置目录，并用同一连接码重试。");
    }
}

auto WorkspaceBridge::State::InstallVirtualDisplay(
    std::unique_ptr<flutter::MethodResult<workspace::Value>>& Result)
    -> void
{
    if (VirtualInstall_)
    {
        throw std::runtime_error("正在安装虚拟屏幕驱动，请完成管理员授权并稍候。");
    }
    VirtualStatus_ = win::ProbeVirtualDisplay();
    if (VirtualStatus_ == lr::DisplayStatus::Available)
    {
        AllowVirtual(true);
        LocalStatus_ = "SudoVDA 虚拟屏幕驱动已就绪。";
        Result->Success();
        Wake_->Post();
        return;
    }
    const auto Files = workspace::FindVirtualDriverFiles();
    if (!Files)
    {
        throw std::runtime_error("当前目录缺少虚拟屏幕驱动安装包（drivers\\SudoVDA）。");
    }
    auto Task = std::make_shared<std::promise<std::string>>();
    auto Completion = Task->get_future();
    const auto Owner = Window_;
    std::thread(
        [Task, WakeRef = Wake_, Owner, DriverFiles = *Files]()
        {
            Task->set_value(workspace::RunVirtualDriverInstaller(Owner, DriverFiles));
            WakeRef->Post();
        })
        .detach();
    VirtualInstall_.emplace(VirtualInstallRequest{std::move(Completion), std::move(Result)});
}

auto WorkspaceBridge::State::FinishVirtualInstall()
    -> void
{
    if (!VirtualInstall_ ||
        VirtualInstall_->Completion.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
    {
        return;
    }
    auto Request = std::move(*VirtualInstall_);
    VirtualInstall_.reset();
    const auto Error = Request.Completion.get();
    VirtualStatus_ = win::ProbeVirtualDisplay();
    if (!Error.empty())
    {
        Request.Result->Error("virtualInstall", Error);
        return;
    }
    if (VirtualStatus_ == lr::DisplayStatus::Available)
    {
        try
        {
            AllowVirtual(true);
        }
        catch (const std::exception&)
        {
        }
        LocalStatus_ = "SudoVDA 虚拟屏幕驱动已安装并就绪。";
        Request.Result->Success();
        return;
    }
    Request.Result->Error("virtualInstall",
        "驱动安装已完成但尚未检测到可用虚拟显示适配器，如系统提示请重启电脑后再试。");
}

auto WorkspaceBridge::State::ConfigureQuality(const workspace::Map& Args)
    -> void
{
    const auto Mode = workspace::Text(Args, "mode");
    const auto ResolveSettings = [&](const lr::VideoConfig& Base, lr::QualityPolicy Policy)
    {
        if (Mode == "performance" || Mode == "compatibility")
        {
            auto Video = lr::AutomaticVideo;
            Video.Chroma = Base.Chroma;
            auto Preset = Mode == "performance" ? lr::AutomaticQuality : lr::CompatibilityQuality;
            Preset.DataSaver = Policy.DataSaver;
            return std::pair{Video, Preset};
        }
        if (!Mode.empty())
        {
            throw std::runtime_error("请选择有效的画质模式。");
        }
        Policy.Mode = lr::QualityMode::Custom;
        return std::pair{workspace::ReadQuality(Args, Base), workspace::ReadPolicy(Args, Policy)};
    };
    const bool InSession = workspace::Provided(Args, "session") && workspace::Toggle(Args, "session");
    if (!InSession && workspace::Provided(Args, "dataSaver"))
    {
        auto Next = DefaultPolicy_;
        Next.DataSaver = workspace::Toggle(Args, "dataSaver");
        const auto Info = Service_->Snapshot().Session;
        const bool Viewing = Viewer_ && !ViewerEnded_ && !Closing_ && !Info.Hosting &&
            Info.Tool != win::SessionTool::Files && Info.Generation == Generation_ &&
            Info.Phase == lr::Phase::Streaming;
        if (Viewing && !Info.VideoTransition.empty())
            throw std::runtime_error("请等当前画面切换完成。");
        if (Viewing && Info.File.Phase >= lr::FilePhase::Queued && Info.File.Phase <= lr::FilePhase::Receiving)
            throw std::runtime_error("正在收发文件，请在传输结束后切换省流模式。");
        // 仅改偏好位，写盘失败时不动本次会话。当前会话可能有另外设置的手动画质。
        win::SaveQuality(Profile_ / L"video-settings.txt", DefaultQuality_, &Next);
        DefaultPolicy_ = Next;
        if (Viewing && Info.ConfiguredPolicy.DataSaver != Next.DataSaver)
        {
            auto Live = Info.ConfiguredPolicy;
            Live.DataSaver = Next.DataSaver;
            Service_->ChangeQuality(Info.ConfiguredVideo, Info.Generation, Live);
        }
        LocalStatus_ = Next.DataSaver ? "省流模式已开启。" : "省流模式已关闭。";
        return;
    }
    if (InSession)
    {
        if (!Viewer_ || ViewerEnded_ || Closing_)
        {
            throw std::runtime_error("请先连接可用的设备。");
        }
        const auto Selected = workspace::Provided(Args, "generation")
            ? static_cast<std::uint64_t>(workspace::Integer(Args, "generation"))
            : Generation_.load(std::memory_order_acquire);
        static_cast<void>(RequireStreaming(Selected));
        const auto Info = Service_->Snapshot().Session;
        if (!Info.VideoTransition.empty())
        {
            throw std::runtime_error("请等当前画面切换完成。");
        }
        const auto [Replacement, Policy] = ResolveSettings(Info.ConfiguredVideo, Info.ConfiguredPolicy);
        if (workspace::Provided(Args, "chroma") && DefaultQuality_.Chroma != Replacement.Chroma)
        {
            try
            {
                DefaultQuality_.Chroma = Replacement.Chroma;
                win::SaveQuality(Profile_ / L"video-settings.txt", DefaultQuality_, &DefaultPolicy_);
            }
            catch (const std::exception&)
            {
            }
        }
        Service_->ChangeQuality(Replacement, Selected, Policy);
    }
    else
    {
        const auto [Replacement, Policy] = ResolveSettings(DefaultQuality_, DefaultPolicy_);
        win::SaveQuality(Profile_ / L"video-settings.txt", Replacement, &Policy);
        DefaultQuality_ = Replacement;
        DefaultPolicy_ = Policy;
        LocalStatus_ = "默认画质已保存，将用于下次连接。";
    }
}

auto WorkspaceBridge::State::SaveSessionUi(const win::SessionPreferences& NextPreferences) const
    -> void
{
    if (!NextPreferences.ZoomOneToOne && NextPreferences.FollowCursorPan &&
        NextPreferences.TouchTargetFps == 120)
    {
        const lr::Bytes Settings{1, static_cast<std::uint8_t>(NextPreferences.Launch),
            static_cast<std::uint8_t>(NextPreferences.LastFullscreen),
            static_cast<std::uint8_t>(NextPreferences.PanelWithF8),
            static_cast<std::uint8_t>(NextPreferences.CloseWithF9),
            static_cast<std::uint8_t>(NextPreferences.ExitWithF10)};
        lr::SaveUserSettings(SessionFile_.ForSave(), Settings);
        return;
    }
    const auto Fps = static_cast<std::uint16_t>(NextPreferences.TouchTargetFps);
    const lr::Bytes Settings{2, static_cast<std::uint8_t>(NextPreferences.Launch),
        static_cast<std::uint8_t>(NextPreferences.LastFullscreen),
        static_cast<std::uint8_t>(NextPreferences.PanelWithF8),
        static_cast<std::uint8_t>(NextPreferences.CloseWithF9),
        static_cast<std::uint8_t>(NextPreferences.ExitWithF10),
        static_cast<std::uint8_t>(NextPreferences.ZoomOneToOne),
        static_cast<std::uint8_t>(NextPreferences.FollowCursorPan),
        static_cast<std::uint8_t>(Fps & 0xFFu),
        static_cast<std::uint8_t>((Fps >> 8u) & 0xFFu)};
    lr::SaveUserSettings(SessionFile_.ForSave(), Settings);
}

auto WorkspaceBridge::State::ApplySessionPreferences(const workspace::Map& Args)
    -> void
{
    auto Updated = SessionUi_;
    if (workspace::Provided(Args, "launch"))
    {
        const auto Mode = workspace::Integer(Args, "launch");
        if (Mode < 0 || Mode > static_cast<int>(win::SessionLaunch::Remember))
        {
            throw std::runtime_error("启动模式无效。");
        }
        Updated.Launch = static_cast<win::SessionLaunch>(Mode);
    }
    if (workspace::Provided(Args, "panelF8"))
    {
        Updated.PanelWithF8 = workspace::Toggle(Args, "panelF8");
    }
    if (workspace::Provided(Args, "closeF9"))
    {
        Updated.CloseWithF9 = workspace::Toggle(Args, "closeF9");
    }
    if (workspace::Provided(Args, "exitF10"))
    {
        Updated.ExitWithF10 = workspace::Toggle(Args, "exitF10");
    }
    if (workspace::Provided(Args, "zoomOneToOne"))
    {
        Updated.ZoomOneToOne = workspace::Toggle(Args, "zoomOneToOne");
    }
    if (workspace::Provided(Args, "followCursorPan"))
    {
        Updated.FollowCursorPan = workspace::Toggle(Args, "followCursorPan");
    }
    if (workspace::Provided(Args, "touchTargetFps"))
    {
        const auto Fps = workspace::Integer(Args, "touchTargetFps");
        if (Fps != 60 && Fps != 90 && Fps != 120 && Fps != 144)
        {
            throw std::runtime_error("触控目标帧率仅支持 60 / 90 / 120 / 144 fps。");
        }
        Updated.TouchTargetFps = static_cast<unsigned>(Fps);
    }
    SaveSessionUi(Updated);
    SessionUi_ = Updated;
    if (Viewer_)
    {
        Viewer_->SetPreferences(SessionUi_);
    }
    if (Service_)
    {
        Service_->SetZoomOneToOne(SessionUi_.ZoomOneToOne, Generation_.load(std::memory_order_acquire));
    }
}

auto WorkspaceBridge::State::SetHostAudio(bool Enabled)
    -> void
{
    lr::SaveUserSettings(Profile_ / L"audio.bin", lr::ToBytes(Enabled ? "enabled" : "disabled"));
    HostAudio_ = Enabled;
    Service_->AllowSystemAudio(Enabled);
}

auto WorkspaceBridge::State::AllowVirtual(bool Enabled)
    -> void
{
    VirtualStatus_ = win::ProbeVirtualDisplay();
    const auto Path = Profile_ / L"virtual-display.txt";
    const auto Temporary = Profile_ / L"virtual-display.tmp";
    std::ofstream File(Temporary, std::ios::trunc);
    File << Enabled << '\n';
    File.close();
    if (!File || !MoveFileExW(Temporary.c_str(), Path.c_str(), MOVEFILE_REPLACE_EXISTING))
    {
        throw std::runtime_error("无法保存虚拟屏权限。");
    }
    VirtualAllowed_ = Enabled;
    Service_->AllowVirtualDisplay(Enabled);
}

auto WorkspaceBridge::State::ConfigureReception(const workspace::Map& Args)
    -> void
{
    if (InstalledReception_)
    {
        throw std::runtime_error("请打开本机接收管理。");
    }
    if (!workspace::Toggle(Args, "enabled"))
    {
        Service_->Listen(std::nullopt);
        if (Receiver_)
        {
            ReceptionPreferenceRead_ = true;
            ReceptionPreference_.reset();
            KillTimer(Window_, workspace::ReceptionRetry);
            lr::SaveUserSettings(Profile_ / L"receiver-interface.bin", {});
        }
        else
        {
            try
            {
                lr::SaveUserSettings(Profile_ / L"receiving-enabled.bin", lr::ToBytes("disabled"));
            }
            catch (const std::exception&)
            {
                throw std::runtime_error("本次接收已关闭，但未能保存。重启前请检查本地配置目录的写入权限。");
            }
        }
        return;
    }
    if (NetworkUnavailable_)
        throw std::runtime_error("原网络设置无法读取，请先确认并保存网络设置，再开启接收。");
    Networks_ = win::LanInterfaces();
    const auto Address = lr::IPv4::Parse(workspace::Text(Args, "interface"));
    auto Network = std::ranges::find_if(
        Networks_, [&](const auto& Item) { return Address && Item.Address == *Address; });
    if (Network == Networks_.end() && !Networks_.empty())
    {
        Network = Networks_.begin();
    }
    if (Network == Networks_.end())
    {
        throw std::runtime_error("请选择可用的局域网 IPv4 接口。");
    }
    if (Receiver_)
    {
        auto Guid = workspace::AdapterGuid(Network->Index);
        if (Guid.empty())
        {
            throw std::runtime_error("暂时无法识别所选网卡，请重试。");
        }
        win::ReceiverInterfacePreference Preference{std::move(Guid), Network->Address};
        lr::SaveUserSettings(Profile_ / L"receiver-interface.bin", lr::ToBytes(Preference.Encode()));
        ReceptionPreference_ = std::move(Preference);
        ReceptionPreferenceRead_ = true;
        SetTimer(Window_, workspace::ReceptionRetry, 2000, nullptr);
    }
    else
    {
        lr::SaveUserSettings(Profile_ / L"preferred-interface.bin", lr::ToBytes(Network->Address.Str()));
        lr::SaveUserSettings(Profile_ / L"receiving-enabled.bin", lr::ToBytes("enabled"));
    }
    Service_->Listen(*Network);
}

auto WorkspaceBridge::State::SetUnattendedAccess(const workspace::Map& Args)
    -> void
{
    if (!Receiver_ || !IsWindowVisible(Window_))
    {
        throw std::runtime_error("请在被控机上打开安装版接收管理。");
    }
    const bool Enabled = workspace::Toggle(Args, "enabled");
    if (Enabled && Service_->Snapshot().Session.Phase != lr::Phase::Disconnected)
    {
        throw std::runtime_error("请先结束当前远控，再启用免确认。");
    }
    const auto Setting = Enabled ? lr::ToBytes("enabled") : lr::ToBytes("disabled");
    lr::SaveUserSettings(Profile_ / L"unattended.bin", Setting);
    Service_->SetUnattendedAccess(Enabled);
}

auto WorkspaceBridge::State::SetTrustedLanDirect(const workspace::Map& Args)
    -> void
{
    const bool Enabled = workspace::Toggle(Args, "enabled");
    if (Enabled && NetworkUnavailable_)
        throw std::runtime_error("请先确认并保存网络设置，再开启局域网直连。");
    const auto Setting = Enabled ? lr::ToBytes("enabled") : lr::ToBytes("disabled");
    lr::SaveUserSettings(Profile_ / L"trusted-lan-direct.bin", Setting);
    Service_->SetTrustedLanDirect(Enabled);
    auto Snap = Service_->Snapshot();
    Snap.TrustedLanDirectEnabled = Enabled;
    RefreshDiscovery(Snap);
}

auto WorkspaceBridge::State::UpdateDevicePreference(
    std::string_view Action, lr::Digest Id, const workspace::Map& Args)
    -> void
{
    auto Copy = Preferences_;
    auto& Item = Copy[Id];
    if (Action == "pin")
    {
        Item.Pinned = workspace::Toggle(Args, "enabled");
    }
    else
    {
        const auto Name = workspace::Text(Args, "name");
        if (win::Wide(Name).size() > 32)
        {
            throw std::runtime_error("设备备注最多 32 个字符。");
        }
        Item.Alias = Name.empty() ? std::string{} : lr::CleanName(Name);
    }
    win::SaveDevicePreferences(DeviceFile_.ForSave(), Copy);
    Preferences_ = std::move(Copy);
}
