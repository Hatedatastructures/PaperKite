#include "BridgeState.hpp"
#include "../../windows/runner/Utils.hpp"

#include <media/CodecQuirks.hpp>
#include <media/DeviceCaps.hpp>
#include <platform/windows/DriverHealth.hpp>
#include <platform/windows/ReceiverPipe.hpp>
#include <platform/windows/Credentials.hpp>
#include <platform/windows/System.hpp>
#include <platform/windows/Updater.hpp>
#include <platform/windows/detail/runtime/LanRoute.hpp>
#include "PairEntry.hpp"
#include "WorkspaceText.hpp"
#include "WindowsRdp.hpp"

#include <shellapi.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <stdexcept>
#include <utility>

namespace
{

    namespace win = lr::windows;

    auto ConnectionRows(const win::ConnectionHistory& History) -> workspace::Value
    {
        workspace::List Rows;
        for (const auto& Row : History.Rows)
        {
            workspace::List Issues;
            for (const auto& Event : Row.Issues)
            {
                if (Event.Kind == win::ConnectionEvent::None) continue;
                Issues.push_back(workspace::EncodeMap({{"second", static_cast<std::int64_t>(Event.Second)},
                    {"kind", static_cast<int>(Event.Kind)}, {"value", static_cast<std::int64_t>(Event.Value)}}));
            }
            Rows.push_back(workspace::EncodeMap({{"started", static_cast<std::int64_t>(Row.Started)},
                {"network", static_cast<int>(Row.Routes)}, {"files", Row.Files}, {"live", Row.Live},
                {"connected", Row.Connected}, {"lanMs", static_cast<std::int64_t>(Row.LanMs)},
                {"otherMs", static_cast<std::int64_t>(Row.OtherMs)}, {"lan", static_cast<std::int64_t>(Row.LanBytes)},
                {"other", static_cast<std::int64_t>(Row.OtherBytes)}, {"stalls", static_cast<std::int64_t>(Row.Stalls)},
                {"recoveries", static_cast<std::int64_t>(Row.Recoveries)}, {"lost", static_cast<std::int64_t>(Row.Lost)},
                {"dropped", static_cast<std::int64_t>(Row.Dropped)}, {"rtt", static_cast<std::int64_t>(Row.PeakRtt)},
                {"jitter", static_cast<std::int64_t>(Row.PeakJitter)}, {"events", std::move(Issues)}}));
        }
        return workspace::EncodeMap({{"rows", std::move(Rows)}, {"storageError", History.StorageError}});
    }

} // namespace

auto WorkspaceBridge::State::HandleWorkspaceCall(const flutter::MethodCall<workspace::Value>& Call,
    std::unique_ptr<flutter::MethodResult<workspace::Value>>& Result)
    -> void
{
    try
    {
        if (Call.method_name() == "openInstalledReceiver")
        {
            if (!HasInstalledReceiver_ || !ReceiverPage_.Open())
            {
                throw std::runtime_error("被控服务还未就绪。请确认本机已登录，稍后重试。");
            }
            Result->Success();
            return;
        }
        if (Receiver_ && Call.method_name() == "closeInstalledReceiver")
        {
            ShowReceiver(false);
            Result->Success();
            return;
        }
        if (Call.method_name() == "windowsRdp" || Call.method_name() == "deviceHardware" ||
            Call.method_name() == "cancelDeviceHardware" ||
            Call.method_name() == "deviceWallpaper" || Call.method_name() == "cancelDeviceWallpaper")
        {
            HandleDeviceRead(Call, Result);
            return;
        }
        if (!Service_ && MachineAgent_ && !PersonalMode_)
        {
            if (Call.method_name() == "usePersonalWorkspace" && OfferPersonalMode_)
            {
                // 仅对当前进程生效。已有工作区或活动会话绝不热切换身份。
                PersonalMode_ = true;
                Startup_.reset();
                Result->Success();
                return;
            }
            if (Call.method_name() != "snapshot")
            {
                throw std::runtime_error("正在读取本机接收状态，请稍后重试。");
            }
            if (!StartupPoll_.valid())
            {
                StartupPoll_ = std::async(std::launch::async, ReadReceiverStartup);
            }
            if (StartupPoll_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            {
                Result->Error("receiverPending", "正在连接本机接收服务。");
                return;
            }
            try
            {
                Startup_ = StartupPoll_.get();
            }
            catch (const std::exception&)
            {
                Startup_.reset();
            }
            if (!Startup_)
            {
                OfferPersonalMode_ = true;
                Result->Error("receiverUnavailable", "正在重连本机接收服务。也可先用个人设备列表发起远控，原配对不会被删除。");
                return;
            }
            OfferPersonalMode_ = false;
        }
        Initialize();
        if (Call.method_name() == "snapshot")
        {
            auto Current = Service_->Snapshot();
            RefreshDiscovery(Current);
            // 恢复前台会主动读取快照。与事件推送使用同一接收状态，避免覆盖服务的真实开关。
            Result->Success(WorkspaceSnapshot(WithMachineReceiver(std::move(Current))));
        }
        else if (Call.method_name() == "connections" && !Receiver_)
        {
            std::optional<lr::Digest> Peer;
            if (Call.arguments() && !std::holds_alternative<std::monostate>(*Call.arguments()))
            {
                const auto* Data = std::get_if<workspace::Map>(Call.arguments());
                Peer = Data ? lr::Unhex(workspace::Text(*Data, "id")) : std::nullopt;
                if (!Peer) throw std::runtime_error("无效的连接记录查询。");
            }
            Result->Success(ConnectionRows(Service_->Connections(Peer)));
        }
        else if (Call.method_name() == "joinRelay")
        {
            JoinRelay(Call.arguments(), Result);
        }
        else if (Call.method_name() == "installVirtualDisplay")
        {
            InstallVirtualDisplay(Result);
        }
        else if (Call.method_name() == "driverHealth")
        {
            const auto Health = win::ProbeDriverHealth();
            const auto Caps = lr::media::LoadOrProbeDeviceCaps(Profile_ / L"device_caps.json");
            std::filesystem::path QuirksPath = ExecutableDirectory() / L"codec_quirks.json";
            if (!std::filesystem::is_regular_file(QuirksPath))
            {
                QuirksPath = std::filesystem::path(L"packaging") / L"Windows" / L"codec_quirks.json";
            }
            const auto Rules = std::filesystem::is_regular_file(QuirksPath)
                ? lr::media::LoadCodecQuirks(QuirksPath)
                : lr::media::DefaultCodecQuirks();
            const std::string PrimaryGpu = Caps.Adapters.empty() ? "" : Caps.Adapters.front().Name;
            const auto Decision = lr::media::EvaluateCodecQuirks(
                {PrimaryGpu, "host", "windows", ""}, Rules);
            workspace::List QuirkReasons;
            for (const auto& Reason : Decision.Reasons)
            {
                QuirkReasons.emplace_back(Reason);
            }
            workspace::List Topology;
            for (const auto& Item : Health.DisplayTopology)
            {
                Topology.push_back(workspace::EncodeMap({
                    {"source", Item.SourceDevice},
                    {"friendly", Item.FriendlyName},
                    {"width", static_cast<int>(Item.Width)},
                    {"height", static_cast<int>(Item.Height)},
                    {"refreshHz", static_cast<int>(Item.RefreshHz)},
                    {"rotation", static_cast<int>(Item.RotationDeg)},
                    {"primary", Item.Primary},
                    {"virtual", Item.IsVirtual},
                }));
            }
            const auto CrashDir = Profile_ / L"crashes";
            workspace::List Crashes;
            std::error_code Ec;
            if (std::filesystem::is_directory(CrashDir, Ec))
            {
                for (const auto& Entry : std::filesystem::directory_iterator(CrashDir, Ec))
                {
                    if (Ec || !Entry.is_regular_file(Ec))
                    {
                        continue;
                    }
                    const auto Ext = Entry.path().extension().wstring();
                    if (Ext == L".dmp" || Ext == L".json" || Ext == L".txt")
                    {
                        Crashes.emplace_back(win::Utf8(Entry.path().filename().wstring()));
                        if (Crashes.size() >= 10u)
                        {
                            break;
                        }
                    }
                }
            }
            Result->Success(workspace::EncodeMap({
                {"virtualState", std::string(win::VirtualDriverStateName(Health.VirtualState))},
                {"virtualName", Health.VirtualDriverName},
                {"virtualVersion", Health.VirtualDriverVersion},
                {"virtualSigner", Health.VirtualSigner},
                {"virtualTrusted", Health.VirtualTrustedSignature},
                {"virtualDeviceName", Health.VirtualDeviceName},
                {"virtualNextStep", Health.VirtualNextStep},
                {"gamepadBusPresent", Health.GamepadBusPresent},
                {"gamepadClientDll", Health.GamepadClientDllAvailable},
                {"gamepadName", Health.GamepadDriverName},
                {"gamepadNextStep", Health.GamepadNextStep},
                {"displayTopology", std::move(Topology)},
                {"gpuName", PrimaryGpu},
                {"gpuFingerprint", Caps.GpuFingerprint},
                {"gstreamerVersion", Caps.GstreamerVersion},
                {"quirkReasons", std::move(QuirkReasons)},
                {"crashDir", win::Utf8(CrashDir.wstring())},
                {"recentCrashes", std::move(Crashes)},
            }));
        }
        else if (Call.method_name() == "openCrashDir")
        {
            const auto CrashDir = Profile_ / L"crashes";
            std::error_code Ec;
            std::filesystem::create_directories(CrashDir, Ec);
            if (reinterpret_cast<INT_PTR>(ShellExecuteW(
                    Window_, L"open", CrashDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
            {
                throw std::runtime_error("无法打开崩溃诊断目录。");
            }
            Result->Success();
        }
        else if (Call.method_name() == "installGamepadDriver")
        {
            const auto ExeDir = ExecutableDirectory();
            std::filesystem::path ScriptPath = ExeDir / L"Install-GamepadDriver.ps1";
            std::filesystem::path DriverDir = ExeDir / L"drivers" / L"vigembus";
            if (!std::filesystem::is_regular_file(ScriptPath))
            {
                ScriptPath = std::filesystem::path(L"scripts") / L"Deploy" / L"Install-GamepadDriver.ps1";
            }
            if (!std::filesystem::is_regular_file(ScriptPath))
            {
                throw std::runtime_error("当前安装包未附带 ViGEmBus 手柄驱动安装脚本。");
            }
            std::wstring Params = L"-NoProfile -ExecutionPolicy Bypass -File \"" + ScriptPath.wstring() + L"\"";
            if (std::filesystem::is_directory(DriverDir))
            {
                Params += L" -DriverDirectory \"" + DriverDir.wstring() + L"\"";
            }
            if (reinterpret_cast<INT_PTR>(ShellExecuteW(
                    Window_, L"runas", L"powershell.exe", Params.c_str(), nullptr, SW_SHOWNORMAL)) <= 32)
            {
                throw std::runtime_error("已取消管理员授权或无法启动手柄驱动安装脚本。");
            }
            Result->Success();
        }
        else if (Call.method_name() == "checkForUpdate")
        {
            std::string FeedUrl;
            if (const auto* MapPtr = Call.arguments() ? std::get_if<workspace::Map>(Call.arguments()) : nullptr)
            {
                FeedUrl = workspace::Text(*MapPtr, "feedUrl");
            }
            if (FeedUrl.empty())
            {
                wchar_t EnvUrl[1024]{};
                const DWORD Len = GetEnvironmentVariableW(L"LR_UPDATE_FEED_URL", EnvUrl,
                    static_cast<DWORD>(std::size(EnvUrl)));
                if (Len > 0 && Len < std::size(EnvUrl))
                {
                    FeedUrl = win::Utf8(std::wstring_view(EnvUrl, Len));
                }
            }
            if (FeedUrl.empty())
            {
                FeedUrl = "https://github.com/PaperKite-Remote/PaperKite/releases/latest/download/update-manifest.json";
            }
            auto SharedResult = std::shared_ptr<flutter::MethodResult<workspace::Value>>(std::move(Result));
            auto Alive = Alive_;
            std::thread(
                [this, Alive, SharedResult, Url = std::move(FeedUrl)]() mutable
                {
                    std::string Err;
                    const auto Manifest = win::FetchUpdateManifestHttps(Url, Err);
                    if (!Alive->load(std::memory_order_acquire))
                    {
                        return;
                    }
                    PostWorkspaceTask(
                        [SharedResult, Manifest, Err = std::move(Err), Url]() mutable
                        {
                            constexpr std::string_view CurrentVersion = "0.6.65";
                            if (!Manifest)
                            {
                                SharedResult->Success(workspace::EncodeMap({
                                    {"currentVersion", std::string(CurrentVersion)},
                                    {"ok", false},
                                    {"updateAvailable", false},
                                    {"error", Err.empty() ? std::string("暂时无法获取更新清单。") : Err},
                                }));
                                return;
                            }
                            const bool Newer = win::CompareSemanticVersion(CurrentVersion, Manifest->Version) < 0;
                            SharedResult->Success(workspace::EncodeMap({
                                {"currentVersion", std::string(CurrentVersion)},
                                {"ok", true},
                                {"updateAvailable", Newer},
                                {"latestVersion", Manifest->Version},
                                {"downloadUrl", Manifest->DownloadUrl},
                                {"sha256", Manifest->Sha256},
                                {"notes", Manifest->ReleaseNotes},
                            }));
                        });
                })
                .detach();
            return;
        }
        else if (Command(Call.method_name(), Call.arguments()))
        {
            Result->Success();
            Wake_->Post();
        }
        else
        {
            Result->NotImplemented();
        }
    }
    catch (const std::exception& Error)
    {
        Result->Error("invalidOperation", win::Utf8(win::WorkspaceError(Error)),
            workspace::Value(workspace::Map{
                {workspace::Value("installedReceiverAvailable"), workspace::Value(HasInstalledReceiver_ && !MachineAgent_)},
            }));
    }
}

auto WorkspaceBridge::State::RequireStreaming(std::uint64_t Requested) const
    -> win::SessionInfo
{
    const auto Info = Service_->Snapshot().Session;
    if (!Requested || Info.Phase != lr::Phase::Streaming || Info.Generation != Requested)
    {
        throw std::runtime_error("会话已变化，请重试。");
    }
    return Info;
}

auto WorkspaceBridge::State::HandlePairingCommand(std::string_view Action, const workspace::Map& Args)
    -> void
{
    if (Action == "cancelCode")
    {
        Service_->CancelPairing();
        return;
    }
    if (Action == "makeCode")
    {
        const bool PublicCode = workspace::Toggle(Args, "public");
        const bool Permanent = workspace::Provided(Args, "permanent") && workspace::Toggle(Args, "permanent");
        const std::int64_t DurationSeconds = Permanent
            ? 0
            : (workspace::Provided(Args, "durationSeconds") ? workspace::Integer(Args, "durationSeconds")
                                                            : 0);
        if (DurationSeconds < 0)
        {
            throw std::runtime_error("添加码有效期必须大于或等于 0。");
        }
        const bool Reusable =
            workspace::Provided(Args, "reusable") ? workspace::Toggle(Args, "reusable") : true;
        auto Current = Service_->Snapshot();
        Current.Pairing.reset();
        if (PublicCode && !win::CanPairPublicly(Internet_, Current))
        {
            throw std::runtime_error("请先开启接收并等待自建服务注册。");
        }
        if (Receiver_ && !PublicCode && Internet_.RouteMode != win::RouteMode::Lan)
        {
            RefreshDiscovery(Current, true);
            if (LanPairingRestricted(Current))
            {
                throw std::runtime_error("当前网络的防火墙阻止所有入站连接。请通过中继配对。");
            }
        }
        Service_->StartPairing(std::chrono::seconds(DurationSeconds), PublicCode,
            win::PairingFormat::NumericPreferred, Reusable || DurationSeconds == 0);
        return;
    }
    auto Code = workspace::Text(Args, "code");
    const auto RequestId = workspace::Provided(Args, "pairRequestId")
        ? workspace::Integer(Args, "pairRequestId") : 0;
    const bool Targeted = workspace::Provided(Args, "tailnetPeer");
    if (Targeted && !Code.starts_with("LR1:"))
    {
        throw std::runtime_error("请选择这台电脑生成的局域网添加码。");
    }
    if (lr::ValidHubPairCode(Code))
    {
        if (!Internet_.Enabled || !Internet_.UseHub || Internet_.RouteMode == win::RouteMode::Lan ||
            !Internet_.HubCertificate)
        {
            throw std::runtime_error("请先连接对方使用的自建中继，再输入数字添加码。");
        }
        Service_->Pair(std::move(Code), RequestId);
        return;
    }
    auto Checked = win::CheckPairEntry(Code, Service_->Fingerprint(), std::nullopt, Internet_);
    if (!Checked.Code)
    {
        throw std::runtime_error(Checked.Feedback);
    }
    if (Targeted && lr::Unhex(workspace::Text(Args, "tailnetPeer")) != Checked.Code->Fingerprint)
    {
        throw std::runtime_error("添加码与所选电脑的身份不符，请向对方重新核对。");
    }
    if (!Checked.Code->HubCertificate && Checked.Code->Address.Ip.IsLocalRange())
    {
        // 只替换传输地址，首次配对仍需验证码中的证书、令牌和对端本机确认。
        const auto Nearby = NearbyDevices();
        const auto Match = FindNearby(Nearby, Checked.Code->Fingerprint);
        if (Match != Nearby.end() && Match->Address.Port == lr::ControlPort && Match->Tailnet &&
            Tailnet_.Network && win::RouteMatches(*Tailnet_.Network, Match->Address.Ip))
        {
            Checked.Code->Address.Ip = Match->Address.Ip;
        }
        else if (Targeted && (Match == Nearby.end() || Match->Tailnet ||
            Match->Address.Port != lr::ControlPort || Match->Address.Ip != Checked.Code->Address.Ip))
        {
            throw std::runtime_error("这台电脑的异地接收已不可用，请检查双方的 Tailscale 和本机接收。");
        }
    }
    else if (Targeted)
    {
        throw std::runtime_error("异地配对需要这台电脑的局域网添加码。");
    }
    Service_->Pair(*Checked.Code, RequestId);
}

auto WorkspaceBridge::State::HandleAccountCommand(std::string_view Action, const workspace::Map& Args)
    -> void
{
    if (Action == "accountLogin")
    {
        if (NetworkUnavailable_)
        {
            throw std::runtime_error("请先确认网络设置，避免使用错误的登录方式。");
        }
        const auto User = workspace::Text(Args, "user");
        const auto Invite = workspace::Text(Args, "invite");
        const auto Token = lr::Unhex(Invite);
        if (!Invite.empty() && !Token)
        {
            throw std::runtime_error("请检查管理员发放的 64 位注册邀请码。");
        }
        const auto Current = Service_->Snapshot();
        if (Current.Account.Busy || !Current.Account.User.empty())
        {
            throw std::runtime_error("先结束当前账号操作或退出已登录账号。");
        }
        if (Internet_.UseHub && Internet_.Enabled && Internet_.RouteMode != win::RouteMode::Lan &&
            workspace::Text(Args, "password").size() < 12)
        {
            throw std::runtime_error("登录自建服务时，密码需为 12 至 96 个 UTF-8 字节。");
        }
        Service_->LoginAccount(User, workspace::Text(Args, "password"), Token);
        if (MachineIdentity_)
        {
            ExplicitAccount_ = User;
            NextAccountRetry_ = {};
        }
        return;
    }
    if (Action == "accountLogout")
    {
        Service_->LogoutAccount();
        if (MachineIdentity_)
        {
            ExplicitAccount_.clear();
            SignOutRequested_ = true;
            AccountSyncPending_ = true;
            NextAccountRetry_ = {};
            UpdateReceiverAccount();
        }
        return;
    }
    const auto Id = lr::Unhex(workspace::Text(Args, "id"));
    if (!Id)
    {
        throw std::runtime_error("设备 ID 无效。");
    }
    Service_->RemoveAccountDevice(*Id);
}

auto WorkspaceBridge::State::HandleAssistanceCommand(std::string_view Action, const workspace::Map& Args)
    -> void
{
    if (Action == "assistanceStop")
    {
        Service_->StopAssistance();
        return;
    }
    if (Action == "assistanceStart")
    {
        const auto Invite = workspace::Text(Args, "invite");
        const auto Token = lr::Unhex(Invite);
        if (!Invite.empty() && !Token)
        {
            throw std::runtime_error("请检查管理员发放的 64 位协助邀请码。");
        }
        if (!Service_->Snapshot().Accepting)
        {
            throw std::runtime_error("请先在本机接收页开启接收。");
        }
        Service_->StartAssistance(
            Token, workspace::Toggle(Args, "fixed"), workspace::Toggle(Args, "rotate"));
        return;
    }
    const auto Id = lr::Unhex(workspace::Text(Args, "id"));
    const auto Key = lr::Unhex(workspace::Text(Args, "key"));
    if (!Id || !Key)
    {
        throw std::runtime_error("请检查对方提供的设备 ID 和协助密钥。");
    }
    if (*Id == Service_->Fingerprint())
    {
        throw std::runtime_error("请输入另一台设备的 ID。");
    }
    if (!Internet_.Enabled || Internet_.RouteMode == win::RouteMode::Lan)
    {
        throw std::runtime_error("先配置与对方相同的自建服务和证书指纹。");
    }
    StartViewer({*Id, "协助连接 " + lr::Hex(*Id).substr(0, 12), {}}, {},
        win::ConnectionOrigin::Assistance, Key);
}

auto WorkspaceBridge::State::HandleClipboardCommand(std::string_view Action, const workspace::Map& Args)
    -> void
{
    const auto Info = RequireStreaming(static_cast<std::uint64_t>(workspace::Integer(Args, "generation")));
    if (!Info.File.Available)
    {
        throw std::runtime_error("文件通道尚未就绪。");
    }
    if (Action == "clipboardInspect")
    {
        const auto Sequence = GetClipboardSequenceNumber();
        constexpr std::array Names{"empty", "text", "link", "image", "file"};
        ClipboardPreview_ = Names.at(static_cast<unsigned>(win::ClassifyClipboard(Window_)));
        if (!Sequence || Sequence != GetClipboardSequenceNumber())
        {
            throw std::runtime_error("剪贴板刚刚变化，请重新检查。");
        }
        ClipboardSequence_ = Sequence;
        ClipboardPreviewGeneration_ = Info.Generation;
        return;
    }
    if (ClipboardPreviewGeneration_ != Info.Generation ||
        ClipboardSequence_ != GetClipboardSequenceNumber())
    {
        throw std::runtime_error("剪贴板内容已变化，请重新检查。");
    }
    if (ClipboardPreview_ == "file")
    {
        const auto Path = win::ClipboardFile(Window_);
        if (!Path || ClipboardSequence_ != GetClipboardSequenceNumber())
        {
            throw std::runtime_error("请在资源管理器复制一个本地文件后重试。");
        }
        Service_->OfferFile(*Path, Info.Generation);
    }
    else if (ClipboardPreview_ == "image")
    {
        auto Image = win::ClipboardBitmap(Window_);
        if (Image.empty() || ClipboardSequence_ != GetClipboardSequenceNumber())
        {
            throw std::runtime_error("无法读取该图片。请保存为文件后发送，或复制小于 16 MiB 的位图。");
        }
        Service_->OfferClipboardBitmap(std::move(Image), Info.Generation);
    }
    else
    {
        throw std::runtime_error("没有可发送的文件或图片。");
    }
    ClipboardPreview_.clear();
}

auto WorkspaceBridge::State::HandleFileCommand(std::string_view Action, const workspace::Map& Args)
    -> void
{
    const auto Info = RequireStreaming(static_cast<std::uint64_t>(workspace::Integer(Args, "generation")));
    if (Action == "clipboardAllow")
    {
        if (!Info.Hosting || !Info.ClipboardSupported)
        {
            throw std::runtime_error("剪贴板权限由被控端管理。");
        }
        Service_->AllowClipboard(workspace::Toggle(Args, "enabled"), Info.Generation);
        return;
    }
    if (Action == "sendFile")
    {
        QueueFilePicker(Info, false);
        return;
    }
    const auto Id = static_cast<std::uint64_t>(workspace::Integer(Args, "id"));
    if (!Id || Id != Info.File.Id)
    {
        throw std::runtime_error("该文件请求已失效。");
    }
    if (Action == "cancelFile")
    {
        Service_->CancelFile(Info.Generation, Id);
    }
    else if (workspace::Toggle(Args, "allow"))
    {
        QueueFilePicker(Info, true);
    }
    else
    {
        Service_->ApproveFile(std::nullopt, Info.Generation, Id);
    }
}

auto WorkspaceBridge::State::HandleDeviceCommand(std::string_view Action, const workspace::Map& Args)
    -> void
{
    const auto Id = lr::Unhex(workspace::Text(Args, "id"));
    const auto Current = Service_->Snapshot();
    const auto Peer =
        std::ranges::find_if(Current.Peers, [&](const auto& Item) { return Id && Item.Fingerprint == *Id; });
    const auto Account = std::ranges::find_if(
        Current.Account.Devices, [&](const auto& Item) { return Id && Item.Fingerprint == *Id; });
    const auto Nearby = NearbyDevices();
    const auto DiscoveredHint = Id
        ? FindNearby(Nearby, *Id,
              Peer != Current.Peers.end() && !Peer->HubCertificate ? std::optional(Peer->Address)
                                                                   : std::nullopt)
        : Nearby.end();
    const bool SameAccountLan = DiscoveredHint != Nearby.end() && Current.Account.LanTag.has_value() &&
        DiscoveredHint->AccountTag == Current.Account.LanTag &&
        Service_->AccountLanCredentials().second.has_value();
    const bool TrustedLanDirect = DiscoveredHint != Nearby.end() && DiscoveredHint->TrustedLanDirect;
    const bool IsPhoneHost =
        DiscoveredHint != Nearby.end() && DiscoveredHint->Address.Port == lr::phone::PhoneControlPort;
    const bool AllowedPhoneHost =
        IsPhoneHost && (SameAccountLan || DiscoveredHint->LanShare || TrustedLanDirect);
    if (!Id ||
        (Peer == Current.Peers.end() && Account == Current.Account.Devices.end() && !SameAccountLan &&
            !TrustedLanDirect && !AllowedPhoneHost))
    {
        throw std::runtime_error("此设备需要重新配对或重新登录账号。");
    }
    if (Action == "openFiles")
    {
        if (Peer == Current.Peers.end() || IsPhoneHost)
        {
            throw std::runtime_error("独立文件传输需要先配对电脑。");
        }
        if (Viewer_ || Current.Session.Phase != lr::Phase::Disconnected || Current.Adding ||
            Current.Confirmation || (Managed_ && Managed_->State.Session.Hosting))
        {
            throw std::runtime_error("请先结束当前会话并关闭远控窗口。");
        }
        std::optional<lr::Address> Candidate;
        if (DiscoveredHint != Nearby.end() && DiscoveredHint->Fingerprint == Id &&
            DiscoveredHint->Address.Port == lr::ControlPort)
        {
            Candidate = DiscoveredHint->Address;
        }
        Service_->ConnectFiles(*Id, Candidate);
        return;
    }
    if (Action == "connect")
    {
        if (AllowedPhoneHost)
        {
            lr::phone::PhoneConnectOptions Opts;
            Opts.PhoneName = DiscoveredHint->Name;
            Opts.DisplayName = workspace::Text(Args, "phoneDisplayName");
            Opts.Address = DiscoveredHint->Address.Ip;
            Opts.Port = DiscoveredHint->Address.Port;
            Opts.ClientFingerprint = Service_->Fingerprint();
            Opts.ClientName = Machine_;
            if (SameAccountLan)
            {
                const auto [User, Secret] = Service_->AccountLanCredentials();
                static_cast<void>(User);
                Opts.AccountLanSecret = Secret;
            }
            Opts.StartScreenOff = true;
            Opts.DarkTheme = DarkMode_;
            Opts.OwnerWindow = Window_;
            Opts.OnStatus = [this](std::string Msg)
            {
                PostWorkspaceTask([this, M = std::move(Msg)]() mutable
                {
                    LocalStatus_ = std::move(M);
                    Wake_->Post();
                });
            };
            PhoneControl_.Connect(std::move(Opts));
            return;
        }
        const auto Manual = workspace::Text(Args, "address");
        const bool Paired = Peer != Current.Peers.end();
        if (!Manual.empty())
        {
            const auto Ip = lr::IPv4::Parse(Manual);
            if (!win::runtime::AllowsLan(Internet_.RouteMode))
            {
                throw std::runtime_error("当前连接方式不允许局域网直连，请先检查网络偏好。");
            }
            if (!Paired || !Ip || !Ip->IsLocalRange() || Peer->HubCertificate)
            {
                throw std::runtime_error("请输入已配对电脑的局域网 IPv4。");
            }
            StartViewer(*Peer, {*Ip, Peer->Address.Port});
            return;
        }
        const bool Discovered = DiscoveredHint != Nearby.end() && DiscoveredHint->Fingerprint == Id &&
            DiscoveredHint->Address.Port == lr::ControlPort;
        const auto Path = win::runtime::SelectViewerPath(Internet_.RouteMode,
            {.Paired = Paired, .MatchingBeacon = Discovered, .MatchingAccountTag = SameAccountLan,
                .TrustedLanDirect = TrustedLanDirect,
                .OnlineAccount = Account != Current.Account.Devices.end() && Account->Online &&
                    Internet_.Enabled && Internet_.UseHub});
        using win::runtime::ViewerPath;
        switch (Path)
        {
        case ViewerPath::PairedLan:
            StartViewer(*Peer, DiscoveredHint->Address, win::ConnectionOrigin::Paired, {}, Path);
            return;
        case ViewerPath::AccountLan:
            StartViewer({*Id, Account != Current.Account.Devices.end() ? Account->Name : DiscoveredHint->Name,
                            DiscoveredHint->Address}, DiscoveredHint->Address,
                win::ConnectionOrigin::Account, {}, Path);
            return;
        case ViewerPath::TrustedLan:
            StartViewer({*Id, DiscoveredHint->Name, DiscoveredHint->Address}, DiscoveredHint->Address,
                win::ConnectionOrigin::Paired, {}, Path);
            return;
        case ViewerPath::AccountHub:
            StartViewer({*Id, Account->Name, {}}, {}, win::ConnectionOrigin::Account, {}, Path);
            return;
        case ViewerPath::Stored:
            StartViewer(*Peer, Peer->Address);
            return;
        case ViewerPath::Unavailable:
            throw std::runtime_error(Discovered
                ? "当前连接方式或账号无法直连这台电脑，请检查网络偏好或在两端重新登录。"
                : "请确认对方已开启接收，或用添加码配对这台电脑。");
        }
    }
    if (Action == "direct")
    {
        const bool Enabled = workspace::Toggle(Args, "enabled");
        if (Receiver_ && Enabled &&
            (!IsWindowVisible(Window_) || Current.Session.Phase != lr::Phase::Disconnected))
        {
            throw std::runtime_error("请结束当前远控，并在被控机上为此设备启用免确认。");
        }
        Service_->SetDirect(*Id, Enabled);
        return;
    }
    if (Action == "revoke")
    {
        Service_->Revoke(*Id);
        return;
    }
    UpdateDevicePreference(Action, *Id, Args);
}

auto WorkspaceBridge::State::Command(std::string_view Action, const workspace::Value* Payload)
    -> bool
{
    static const workspace::Map NoArgs;
    const auto* Arguments = Payload ? std::get_if<workspace::Map>(Payload) : nullptr;
    const auto& Args = Arguments ? *Arguments : NoArgs;
    LocalStatus_.clear();
    if (!Receiver_ && (Action == "setFileReceiving" || Action == "setReportAllowed"))
    {
        const bool Enabled = workspace::Toggle(Args, "enabled");
        const bool File = Action == "setFileReceiving";
        lr::SaveUserSettings(Profile_ / (File ? L"file-receiving.bin" : L"allow-report.bin"),
            lr::ToBytes(Enabled ? "enabled" : "disabled"));
        if (File)
        {
            FileReceiving_ = Enabled;
            Service_->SetFileReceiving(Enabled);
            if (!Enabled) MachineDownload_.request_stop();
            if (MachineIdentity_ && MachineAgent_)
            {
                DiscardReceiverPoll_ = ReceiverPoll_.valid();
                static_cast<void>(PollMachineReceiver());
            }
        }
        else ReportAllowed_ = Enabled;
        return true;
    }
    if (!Receiver_ && !MachineAgent_ && Action == "setPortableAutoStart")
    {
        const bool Enabled = workspace::Toggle(Args, "enabled");
        wchar_t ExePath[MAX_PATH]{};
        const DWORD Len = GetModuleFileNameW(nullptr, ExePath, MAX_PATH);
        if (Len == 0 || Len >= MAX_PATH ||
            !win::SetPortableAutoStart(Enabled, std::filesystem::path(ExePath, ExePath + Len)))
        {
            throw std::runtime_error("无法更新便携版开机自启设置。");
        }
        return true;
    }
    if (!Receiver_ && Action == "setMuteHostAudio")
    {
        const bool Enabled = workspace::Toggle(Args, "enabled");
        lr::SaveUserSettings(Profile_ / L"mute-host-audio.bin", lr::ToBytes(Enabled ? "enabled" : "disabled"));
        MuteHostAudio_ = Enabled;
        Service_->SetMuteHostAudio(Enabled);
        return true;
    }
    if (!Receiver_ && Action == "setGamepadDeadzone")
    {
        const auto Raw = std::clamp<std::int64_t>(workspace::Integer(Args, "deadzone"), 0, 16000);
        const auto Dz = static_cast<std::uint16_t>(Raw);
        const lr::Bytes Encoded{static_cast<std::uint8_t>(Dz & 0xFFu),
            static_cast<std::uint8_t>((Dz >> 8u) & 0xFFu)};
        lr::SaveUserSettings(Profile_ / L"gamepad-deadzone.bin", Encoded);
        GamepadDeadzone_ = Dz;
        Service_->SetGamepadDeadzone(Dz);
        return true;
    }
    if (Action == "openTailscale")
    {
        if (reinterpret_cast<INT_PTR>(ShellExecuteW(Window_, L"open", L"https://tailscale.com/download/windows",
                nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
        {
            throw std::runtime_error("无法打开 Tailscale 官网，请用浏览器访问 tailscale.com/download/windows。");
        }
        return true;
    }
    if (Action == "reloadPreferences")
    {
        ReloadPreferences();
        return true;
    }
    if (NetworkUnavailable_ && (Action == "connect" || Action == "openFiles" || Action == "makeCode" || Action == "pair" ||
            Action == "assistanceStart" || Action == "assistanceConnect" ||
            ((Action == "trustedLanDirect" || Action == "accept") && workspace::Toggle(Args, "enabled"))))
    {
        throw std::runtime_error("原网络设置无法读取，请先在设置中确认并保存网络偏好。");
    }
    if (MachineIdentity_ && MachineCommand(Action, Args))
    {
        return true;
    }
    if (Receiver_)
    {
        constexpr std::string_view Actions[]{"discover", "localDialog", "accept", "makeCode",
            "cancelCode", "confirm", "disconnect", "hub", "network", "clipboardAllow", "hostAudio",
            "revoke", "direct", "unattendedAccess", "trustedLanDirect", "setAccessPassword",
            "setAccessLocked"};
        if (std::ranges::find(Actions, Action) == std::end(Actions))
        {
            throw std::runtime_error("此窗口只管理本机接收。");
        }
    }
    if (Action == "discover")
    {
        RefreshDiscovery(Service_->Snapshot(), true);
        Service_->RefreshAccountDirectory();
        VirtualStatus_ = win::ProbeVirtualDisplay();
        VirtualInstallerAvailable_ = workspace::FindVirtualDriverFiles().has_value();
    }
    else if (Action == "displayLayout")
    {
        // 仅打开 Windows 显示设置，屏幕排列和方向由用户在系统窗口中调整。
        if (reinterpret_cast<INT_PTR>(ShellExecuteW(Window_, L"open", L"ms-settings:display",
                nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
        {
            throw std::runtime_error("无法打开显示设置，请从 Windows 设置进入系统 → 显示。");
        }
    }
    else if (Action == "localDialog")
    {
        FlutterDialog_ = workspace::Toggle(Args, "engaged");
        UpdateInputPause();
    }
    else if (Action == "unattendedAccess")
    {
        SetUnattendedAccess(Args);
    }
    else if (Action == "trustedLanDirect")
    {
        SetTrustedLanDirect(Args);
    }
    else if (Action == "setAccessPassword")
    {
        Service_->SetAccessPassword(workspace::Text(Args, "password"));
    }
    else if (Action == "setAccessLocked")
    {
        Service_->SetAccessLocked(workspace::Toggle(Args, "enabled"));
    }
    else if (Action == "setClientAccessPassword")
    {
        Service_->SetClientAccessPassword(workspace::Text(Args, "password"));
    }
    else if (Action == "accept")
    {
        ConfigureReception(Args);
    }
    else if (Action == "makeCode" || Action == "cancelCode" || Action == "pair")
    {
        HandlePairingCommand(Action, Args);
    }
    else if (Action == "endTerminal")
    {
        const auto Id = workspace::Integer(Args, "id");
        if (Id > 0)
        {
            Service_->EndTerminal(static_cast<std::uint64_t>(Id));
        }
    }
    else if (Action == "confirm")
    {
        const auto Active = Service_->Snapshot().Confirmation;
        const auto Id = workspace::Integer(Args, "id");
        if (Id <= 0 || !Active || Active->Id != static_cast<std::uint64_t>(Id))
        {
            throw std::runtime_error("请求已失效。");
        }
        const bool Allow = workspace::Toggle(Args, "allow");
        if (Receiver_ && !IsWindowVisible(Window_))
        {
            throw std::runtime_error("请在被控机上打开本机接收确认。");
        }
        if (Receiver_ && !Active->Pairing && Allow)
        {
            ShowReceiver(false);
        }
        Service_->Confirm(Active->Id, Allow);
    }
    else if (Action == "disconnect" || Action == "cancelConnect")
    {
        if (Action == "cancelConnect")
        {
            Service_->CancelPairRequest();
        }
        if (Viewer_)
        {
            Closing_ = true;
            Viewer_->Close();
        }
        Service_->Disconnect();
    }
    else if (Action == "hub" || Action == "network")
    {
        ConfigureHub(Args);
    }
    else if (Action == "accountLogin" || Action == "accountLogout" || Action == "accountRemove")
    {
        HandleAccountCommand(Action, Args);
    }
    else if (Action == "assistanceStart" || Action == "assistanceStop" || Action == "assistanceConnect")
    {
        HandleAssistanceCommand(Action, Args);
    }
    else if (Action == "quality")
    {
        ConfigureQuality(Args);
    }
    else if (Action == "sessionPreferences")
    {
        ApplySessionPreferences(Args);
    }
    else if (Action == "hostAudio")
    {
        SetHostAudio(workspace::Toggle(Args, "enabled"));
    }
    else if (Action == "virtualDisplay")
    {
        AllowVirtual(true);
    }
    else if (Action == "refreshVirtualDisplay")
    {
        VirtualStatus_ = win::ProbeVirtualDisplay();
        if (VirtualStatus_ == lr::DisplayStatus::Available)
        {
            AllowVirtual(true);
        }
    }
    else if (Action == "activatePhoneHost")
    {
        wchar_t ExePath[MAX_PATH]{};
        GetModuleFileNameW(nullptr, ExePath, MAX_PATH);
        const auto AppDir = std::filesystem::path(ExePath).parent_path();
        const auto TargetAddress = workspace::Text(Args, "address");
        const auto TargetName = workspace::Text(Args, "name");
        const auto Res = lr::phone::ActivateUsbPhoneHost(AppDir, TargetAddress, TargetName);
        if (!Res.Ok)
        {
            throw std::runtime_error(Res.Message);
        }
        LocalStatus_ = Res.Message;
        Discovery_->Browse(Networks_);
    }
    else if (Action == "screenModes")
    {
        ScreenModesAllowed_ = true;
        ScreenScalingAllowed_ = true;
        Service_->AllowScreenModes(true);
    }
    else if (Action == "clipboardInspect" || Action == "clipboardSendItem")
    {
        HandleClipboardCommand(Action, Args);
    }
    else if (Action == "clipboardAllow" || Action == "sendFile" || Action == "receiveFile" ||
        Action == "cancelFile")
    {
        HandleFileCommand(Action, Args);
    }
    else if (Action == "connect" || Action == "openFiles" || Action == "direct" ||
        Action == "revoke" || Action == "rename" || Action == "pin")
    {
        HandleDeviceCommand(Action, Args);
    }
    else
    {
        return false;
    }
    return true;
}

auto WorkspaceBridge::State::CheckRdpTarget(const lr::Digest& Id, lr::IPv4 Address) const -> void
{
    const auto Current = Service_->Snapshot();
    if (!DeviceReadAllowed(Id, Current) || !Address.IsLocalRange() || !win::runtime::AllowsLan(Internet_.RouteMode))
        throw std::runtime_error("请检查配对授权和直连设置。");
    if (Viewer_ || Current.Session.Phase != lr::Phase::Disconnected || Current.Adding ||
        Current.Confirmation || (Managed_ && (Managed_->State.Session.Hosting || Managed_->State.Confirmation)))
        throw std::runtime_error("请先结束当前远控并关闭远控窗口。");
    const auto Nearby = NearbyDevices();
    const auto Candidate = FindNearby(Nearby, Id);
    if (Candidate == Nearby.end() || Candidate->Fingerprint != Id || Candidate->Address.Port != lr::ControlPort ||
        Candidate->Address.Ip != Address || !workspace::WindowsRdp::IsWindowsSystem(Candidate->System))
        throw std::runtime_error("设备地址已变化，请重新确认。");
    const bool Routed = Candidate->Tailnet
        ? Internet_.TailnetEnabled && Tailnet_.Status.State == "connected" && Tailnet_.Network &&
            win::RouteMatches(*Tailnet_.Network, Address)
        : std::ranges::any_of(Networks_, [&](const win::Interface& Network)
            { return win::RouteMatches(Network, Address); });
    if (!Routed) throw std::runtime_error("当前网络路由不允许连接这台电脑的远程桌面。");
}

auto WorkspaceBridge::State::MachineCommand(std::string_view Action, const workspace::Map& Args)
    -> bool
{
    std::string Request;
    if ((Action == "receiveFile" || Action == "cancelFile") && Managed_ && Managed_->State.Session.Hosting &&
        Service_->Snapshot().Session.Phase == lr::Phase::Disconnected)
    {
        const auto& Active = Managed_->State.Session;
        const auto Id = static_cast<std::uint64_t>(workspace::Integer(Args, "id"));
        if (Active.Generation != static_cast<std::uint64_t>(workspace::Integer(Args, "generation")) ||
            !Managed_->CanManage || !Active.File.Available || Active.File.Id != Id || !Id ||
            (Action == "receiveFile" && Active.File.Phase != lr::FilePhase::Incoming))
            throw std::runtime_error("该文件请求已失效。");
        if (Action == "receiveFile" && workspace::Toggle(Args, "allow") && FileReceiving_)
            QueueFilePicker(Active, true);
        else
        {
            MachineDownload_.request_stop();
            (void)win::CallReceiverPipe("FILE CANCEL " + std::to_string(Id) + " 0");
        }
        return true;
    }
    if (Action == "accept")
    {
        if (workspace::Toggle(Args, "enabled"))
        {
            auto Interface = workspace::Text(Args, "interface");
            if (Interface.empty())
            {
                const auto ActiveNetworks = win::LanInterfaces();
                if (!ActiveNetworks.empty())
                {
                    Interface = ActiveNetworks.front().Address.Str();
                }
            }
            if (Interface.empty())
            {
                throw std::runtime_error("没有可用的局域网 IPv4 接口，请检查网络连接。");
            }
            Request = "LISTEN " + Interface;
        }
        else
        {
            Request = "STOP";
        }
    }
    else if (Action == "makeCode")
    {
        Request = workspace::Toggle(Args, "public") ? "PAIR RELAY" : "PAIR LAN";
    }
    else if (Action == "cancelCode")
    {
        Request = "CANCEL-CODE";
    }
    else if (Action == "unattendedAccess")
    {
        Request = workspace::Toggle(Args, "enabled") ? "UNATTENDED 1" : "UNATTENDED 0";
    }
    else if (Action == "trustedLanDirect")
    {
        Request = workspace::Toggle(Args, "enabled") ? "TRUSTED-LAN 1" : "TRUSTED-LAN 0";
    }
    else if (Action == "secureDesktop")
    {
        Request = workspace::Toggle(Args, "enabled") ? "SECURE-DESKTOP 1" : "SECURE-DESKTOP 0";
    }
    else if (Action == "confirm" && Managed_ && Managed_->State.Confirmation &&
        !Service_->Snapshot().Confirmation)
    {
        const auto Id = workspace::Integer(Args, "id");
        if (Id <= 0 || Managed_->State.Confirmation->Id != static_cast<std::uint64_t>(Id))
        {
            throw std::runtime_error("请求已失效。");
        }
        Request = "CONFIRM " + std::to_string(Id) + (workspace::Toggle(Args, "allow") ? " 1" : " 0");
    }
    else if (Action == "disconnect" && Managed_ && Managed_->State.Session.Hosting &&
        Service_->Snapshot().Session.Phase == lr::Phase::Disconnected)
    {
        Request = "DISCONNECT";
    }
    else if (Action == "clipboardAllow" && Managed_ && Managed_->State.Session.Hosting)
    {
        if (static_cast<std::uint64_t>(workspace::Integer(Args, "generation")) !=
            Managed_->State.Session.Generation)
        {
            throw std::runtime_error("请求已失效。");
        }
        Request = workspace::Toggle(Args, "enabled") ? "CLIPBOARD 1" : "CLIPBOARD 0";
    }
    else if (Action == "direct" || Action == "revoke")
    {
        const auto Fingerprint = lr::Unhex(workspace::Text(Args, "id"));
        if (!Fingerprint)
        {
            throw std::runtime_error("无效的设备标识。");
        }
        if (Action == "direct")
        {
            Request = "DIRECT " + lr::Hex(*Fingerprint) + (workspace::Toggle(Args, "enabled") ? " 1" : " 0");
        }
        else
        {
            Request = "REVOKE " + lr::Hex(*Fingerprint);
        }
    }
    else
    {
        return false;
    }
    if (!Managed_ || !Managed_->CanManage || Managed_->Fingerprint != Service_->Fingerprint())
    {
        throw std::runtime_error("暂时无法确认接收服务的管理权限，请稍后重试。");
    }
    const auto Reply = win::CallReceiverPipe(Request);
    if (!Reply)
    {
        throw std::runtime_error("本机接收服务暂不可用，请重试。");
    }
    if (*Reply == "ERR permission")
    {
        throw std::runtime_error("请在本机桌面使用已获接收管理授权的 Windows 帐户操作。");
    }
    if (*Reply == "ERR interface")
    {
        throw std::runtime_error("所选网卡不可用，请在设置中重新选择网络接口。");
    }
    if (*Reply == "ERR stop-not-saved")
    {
        throw std::runtime_error("本次接收已关闭，但未能保存停用状态。重启前请检查接收服务的配置目录。");
    }
    if (*Reply == "ERR network-setup")
    {
        throw std::runtime_error("请先在设置中确认并保存本机网络偏好。");
    }
    if (*Reply == "ERR preference-not-saved")
    {
        throw std::runtime_error("未能保存本机接收设置。原文件已保留，请在设置中重新读取。");
    }
    if (*Reply == "ERR trust-not-saved")
    {
        throw std::runtime_error("接收服务未能确认保存。请核对设备的信任状态，必要时先关闭本机接收。");
    }
    if (*Reply != "OK")
    {
        throw std::runtime_error("本机接收服务未接受此操作。");
    }
    // 清除变更前仍在途的状态，防止下一轮发布把已撤销的设备重新加入。
    DiscardReceiverPoll_ = ReceiverPoll_.valid();
    if (Action == "revoke")
    {
        if (const auto Fingerprint = lr::Unhex(workspace::Text(Args, "id")))
        {
            std::erase_if(Managed_->State.Peers, [&](const auto& Peer) { return Peer.Fingerprint == *Fingerprint; });
            Service_->Revoke(*Fingerprint);
        }
    }
    if (Action == "accept")
    {
        // 代理异步应用监听操作。即使目标状态已生效，也要把权威值重新发给请求方。
        LastSnapshot_.reset();
    }
    static_cast<void>(PollMachineReceiver());
    return true;
}
