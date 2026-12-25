#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <objbase.h>

#include <platform/windows/CrashHandler.hpp>
#include <platform/windows/Credentials.hpp>
#include <platform/windows/detail/ReceiverPreferences.hpp>
#include <platform/windows/detail/ReceiverProfile.hpp>
#include <platform/windows/Discovery.hpp>
#include <platform/windows/InstalledReceiver.hpp>
#include <platform/windows/ReceiverPipe.hpp>
#include <platform/windows/ReceiverFiles.hpp>
#include <platform/windows/Runtime.hpp>
#include <platform/windows/TailnetDiscovery.hpp>
#include <platform/windows/detail/runtime/LanRoute.hpp>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <future>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>

namespace
{
    namespace Win = lr::windows;
    using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
    using namespace std::chrono_literals;

    auto AdapterId(unsigned Index) -> std::string
    {
        NET_LUID Luid{};
        GUID Guid{};
        wchar_t Name[39]{};
        if (ConvertInterfaceIndexToLuid(Index, &Luid) != NO_ERROR ||
            ConvertInterfaceLuidToGuid(&Luid, &Guid) != NO_ERROR ||
            !StringFromGUID2(Guid, Name, static_cast<int>(std::size(Name))))
        {
            return {};
        }
        return Win::Utf8(Name);
    }

    auto Options(const std::filesystem::path& Profile, const Win::InternetSettings& Network,
        HANDLE Sas, HWND Clipboard, const std::shared_ptr<Win::ReceiverFiles>& Files) -> Win::DesktopOptions
    {
        Win::DesktopOptions Result;
        Result.Internet = Network;
        Result.ManagedReceiver = true;
        Result.RequireLocalConsent = true;
        Result.AutoApproveDirectSessions = false;
        Result.PreferUnifiedNvenc = true;
        Result.ListDisplays = true;
        // 服务不接触用户路径。收件必须有当前用户界面续租和逐件确认。
        Result.FileTransfer = true;
        Result.FileRelay = Files;
        Result.AllowVirtualDisplay = true;
        Result.AllowScreenModes = true;
        Result.AllowScreenScaling = true;
        Result.ShareAudio = true;
        Result.DefaultClipboardShare = true;
        Result.AdaptiveFallback = true;
        Result.ClipboardOwner = Clipboard;
        Result.SecureDesktop = lr::LoadPermission(Profile / L"unattended.bin") &&
            lr::LoadPermission(Profile / L"secure-desktop.bin");
        Result.SendSas = [Sas] { SetEvent(Sas); };
        return Result;
    }

    class Agent
    {
    public:
        Agent(std::filesystem::path Profile, HANDLE Sas, HWND Clipboard)
            : Profile_(std::move(Profile)), Name_(Win::ComputerName()),
              Identity_(lr::IdentityStore(Profile_).LoadOrCreate("LanRemote Device")),
              Preferences_(Profile_, Win::CheckReceiverPreferencePaths),
              Service_(Profile_, Name_, Options(Profile_, Preferences_.Network(), Sas, Clipboard, Files_)), Advertise_()
        {
            Service_.SetUnattendedAccess(lr::LoadPermission(Profile_ / L"unattended.bin"));
            Service_.SetTrustedLanDirect(lr::LoadPermission(Profile_ / L"trusted-lan-direct.bin"));
        }

        auto Refresh(bool NetworkChanged) -> void
        {
            std::scoped_lock Lock(Mutex_);
            const auto State = Service_.Snapshot();
            const bool CanListen = Preferences_.CanListen();
            const auto& Settings = Preferences_.Network();
            const bool EnableTailnet = CanListen && Settings.TailnetEnabled &&
                Win::runtime::AllowsLan(Settings.RouteMode);
            const bool RefreshTailnet = EnableTailnet && (NetworkChanged || lr::Clock::now() >= NextTailnet_);
            std::vector<Win::Interface> Networks;
            if (CanListen && (RefreshTailnet || NetworkChanged || !State.Accepting))
            {
                Networks = Win::LanInterfaces();
            }
            if (RefreshTailnet || (!EnableTailnet && TailnetRequested_))
            {
                // 受管代理是系统进程，只读取 IP Helper 的活动网卡，永不执行用户侧的 CLI。
                Service_.SetTailnetInterface(EnableTailnet ? Win::TailnetInterface(Networks) : std::nullopt);
                TailnetRequested_ = EnableTailnet;
                NextTailnet_ = EnableTailnet ? lr::Clock::now() + 10s : lr::Clock::time_point{};
            }
            if (!CanListen && State.Accepting)
            {
                Service_.Listen(std::nullopt);
            }
            else if (CanListen && (NetworkChanged || !State.Accepting))
            {
                const auto& Preference = Preferences_.Selected();
                const Win::Interface* Selected = Preference ? Preference->Find(Networks, AdapterId) : nullptr;
                if (!Selected && !Networks.empty())
                {
                    Selected = &Networks.front();
                }
                if (Selected)
                {
                    const auto& Bound = State.Network;
                    if (!Bound || Bound->Index != Selected->Index || Bound->Address != Selected->Address ||
                        Bound->Prefix != Selected->Prefix)
                    {
                        Service_.Listen(*Selected);
                    }
                    else if (NetworkChanged)
                    {
                        Service_.RefreshHubRegistration();
                    }
                }
                else if (State.Accepting)
                {
                    Service_.Listen(std::nullopt);
                }
            }
            TailnetResponder_.Advertise(EnableTailnet ? State.TailnetNetwork : std::nullopt,
                Name_, Service_.Fingerprint());
            const auto Network = CanListen && State.LanListening ? State.Network : std::nullopt;
            const auto Address = Network ? std::optional(Network->Address) : std::nullopt;
            if (Address != Advertised_ || State.Account.LanTag != AdvertisedAccountTag_ ||
                State.TrustedLanDirectEnabled != AdvertisedTrustedLanDirect_)
            {
                Advertise_.Advertise(Network, Name_, Service_.Fingerprint(), State.Account.LanTag,
                    State.TrustedLanDirectEnabled);
                Advertised_ = Address;
                AdvertisedAccountTag_ = State.Account.LanTag;
                AdvertisedTrustedLanDirect_ = State.TrustedLanDirectEnabled;
            }

            const bool KeepAwake = CanListen && State.Accepting && State.UnattendedAccessEnabled;
            if (KeepAwake != KeepAwake_.Active())
            {
                KeepAwake_ = Win::ScopedSleepInhibitor(KeepAwake, false);
            }
        }

        ~Agent() = default;

        auto Dispatch(Win::ReceiverCaller Caller, std::string_view Command) -> std::string
        {
            if (Command.starts_with("FILE "))
            {
                if (Caller == Win::ReceiverCaller::ConsoleUser || !Win::InputDesktopIsDefault()) return "ERR permission";
                return Files_->Handle(Command.substr(5));
            }
            std::unique_lock Lock(Mutex_);
            const auto State = Service_.Snapshot();
            const bool CanManage = Caller != Win::ReceiverCaller::ConsoleUser;
            if (Command == "STATUS")
            {
                return Status(State, CanManage);
            }
            if (Command == "CERTIFICATE")
            {
                return "OK " + Identity_.CertificatePem;
            }
            if (Command.starts_with("SIGN ") && Command.size() == 37)
            {
                if (!CanManage)
                {
                    return "ERR permission";
                }
                const auto Hash = lr::ToBytes(Command.substr(5));
                return "OK " + lr::String(lr::SignIdentityDigest(Identity_, Hash));
            }
            if (!CanManage || !Win::InputDesktopIsDefault())
            {
                return "ERR permission";
            }
            if (Command == "FILES 0" || Command == "FILES 1")
            {
                Files_->Enable(Command.ends_with('1'));
                const auto& File = State.Session.File;
                std::ostringstream Reply;
                const auto Pending = State.Confirmation && State.Confirmation->Tool == Win::SessionTool::Files
                    ? State.Confirmation->Id : 0;
                Reply << "OK " << Pending << ' ' << State.Session.Generation << ' ' << (State.Session.Tool == Win::SessionTool::Files)
                      << ' ' << File.Available << ' ' << static_cast<unsigned>(File.Phase) << ' ' << File.Id << ' '
                      << File.Total << ' ' << File.Transferred << ' ' << File.Kbps << ' ' << File.Name;
                return Reply.str();
            }
            if (Command == "NETWORK" || Command.starts_with("NETWORK ") || Command == "PREFERENCES-RELOAD")
            {
                return ConfigureNetwork(Command);
            }
            if (Command.starts_with("REMEMBER "))
            {
                auto Peers = lr::DecodePeers(lr::ToBytes(Command.substr(9)));
                if (Peers.size() != 1 || Peers.front().Fingerprint == Identity_.Fingerprint)
                {
                    return "ERR peer";
                }
                auto Change = Service_.RememberMachinePeer(std::move(Peers.front()));
                Lock.unlock();
                return Service_.AwaitReceiverChange(std::move(Change)) ? "OK" : "ERR trust-not-saved";
            }
            if (Command == "DISCONNECT")
            {
                Service_.Disconnect();
            }
            else if (Command == "CANCEL-CODE")
            {
                Service_.CancelPairing();
            }
            else if (Command == "PAIR LAN" || Command == "PAIR RELAY")
            {
                if (!Preferences_.CanListen() || !State.Accepting)
                {
                    return "ERR not-listening";
                }
                Service_.StartPairing(120s, Command == "PAIR RELAY", Win::PairingFormat::NumericPreferred);
            }
            else if (Command == "STOP" || Command.starts_with("LISTEN "))
            {
                return ConfigureListener(Command);
            }
            else if (Command == "CLIPBOARD 0" || Command == "CLIPBOARD 1")
            {
                Service_.AllowClipboard(Command.ends_with('1'), State.Session.Generation);
            }
            else if (Command == "UNATTENDED 0" || Command == "UNATTENDED 1")
            {
                if (State.Session.Phase != lr::Phase::Disconnected)
                {
                    return "ERR busy";
                }
                const bool Enabled = Command.ends_with('1');
                if (!Enabled)
                {
                    Service_.AllowSecureDesktop(false);
                    Service_.SetUnattendedAccess(false);
                    Win::CheckReceiverSettingUpdate(Profile_ / L"unattended.bin");
                    lr::SaveUserSettings(Profile_ / L"unattended.bin", lr::ToBytes("disabled"));
                    Win::CheckReceiverSettingUpdate(Profile_ / L"secure-desktop.bin");
                    lr::SaveUserSettings(Profile_ / L"secure-desktop.bin", lr::ToBytes("disabled"));
                }
                else
                {
                    Win::CheckReceiverSettingUpdate(Profile_ / L"unattended.bin");
                    lr::SaveUserSettings(Profile_ / L"unattended.bin", lr::ToBytes("enabled"));
                    Service_.SetUnattendedAccess(true);
                }
            }
            else if (Command == "TRUSTED-LAN 0" || Command == "TRUSTED-LAN 1")
            {
                const bool Enabled = Command.ends_with('1');
                if (Enabled && Preferences_.NetworkFile().NeedsSetup())
                {
                    return "ERR network-setup";
                }
                Win::CheckReceiverSettingUpdate(Profile_ / L"trusted-lan-direct.bin");
                lr::SaveUserSettings(Profile_ / L"trusted-lan-direct.bin",
                    lr::ToBytes(Enabled ? "enabled" : "disabled"));
                Service_.SetTrustedLanDirect(Enabled);
            }
            else if (Command == "SECURE-DESKTOP 0" || Command == "SECURE-DESKTOP 1")
            {
                const bool Enabled = Command.ends_with('1');
                if (Enabled && (!State.UnattendedAccessEnabled || State.Session.Phase != lr::Phase::Disconnected))
                {
                    return "ERR permission";
                }
                Win::CheckReceiverSettingUpdate(Profile_ / L"secure-desktop.bin");
                lr::SaveUserSettings(Profile_ / L"secure-desktop.bin",
                    lr::ToBytes(Enabled ? "enabled" : "disabled"));
                Service_.AllowSecureDesktop(Enabled);
            }
            else if (Command == "ACCOUNT-CLEAR")
            {
                Win::CheckReceiverSettingUpdate(Profile_ / L"account-lan.bin");
                auto Change = Service_.SetAccountLanCredentials({}, std::nullopt);
                Lock.unlock();
                return Service_.AwaitReceiverChange(std::move(Change)) ? "OK" : "ERR account-not-saved";
            }
            else if (Command.starts_with("ACCOUNT-SET ") || Command.starts_with("ACCOUNT-LOGIN "))
            {
                const bool ExplicitLogin = Command.starts_with("ACCOUNT-LOGIN ");
                std::istringstream Input{std::string(Command.substr(Command.find(' ') + 1))};
                std::string User, SecretHex, Extra;
                if (!(Input >> User >> SecretHex) || Input >> Extra || !lr::ValidAccountName(User))
                {
                    return "ERR account";
                }
                const auto Secret = lr::Unhex(SecretHex);
                if (!Secret)
                {
                    return "ERR account";
                }
                Win::CheckReceiverSettingUpdate(Profile_ / L"account-lan.bin");
                auto Change = Service_.SetAccountLanCredentials(std::move(User), *Secret, ExplicitLogin);
                Lock.unlock();
                return Service_.AwaitReceiverChange(std::move(Change)) ? "OK" : "ERR account-not-saved";
            }
            else if (Command.starts_with("CONFIRM ") || Command.starts_with("DIRECT ") ||
                Command.starts_with("REVOKE "))
            {
                return Authorize(Command, State, Lock);
            }
            else
            {
                return "ERR command";
            }
            return "OK";
        }

    private:
        auto Status(const Win::DesktopState& State, bool CanManage) const -> std::string
        {
            const auto& Network = Preferences_.NetworkFile();
            const auto& Interface = Preferences_.InterfaceFile();
            std::ostringstream Reply;
            Reply << "OK " << lr::Hex(Service_.Fingerprint()) << ' ' << State.Accepting << ' '
                  << State.LanListening << ' ' << State.HubOnline << ' ' << State.UnattendedAccessEnabled
                  << ' ' << State.SecureDesktopEnabled << ' ' << CanManage << ' '
                  << static_cast<unsigned>(State.Session.Phase) << ' '
                  << (State.Network ? State.Network->Address.Str() : "-") << ' '
                  << State.Session.Generation << ' ' << State.Session.ClipboardSupported << ' '
                  << State.Session.ClipboardAllowed << ' '
                  << std::max<std::int64_t>(0,
                         std::chrono::ceil<std::chrono::seconds>(State.PairUntil - lr::Clock::now()).count())
                  << ' ' << State.TrustedLanDirectEnabled << ' ' << State.Session.WirelessDisplay
                  << ' ' << Network.NeedsSetup() << ' ' << Interface.NeedsSetup()
                  << ' ' << Network.ReadOnly() << ' ' << Interface.ReadOnly()
                  << ' ' << Network.Retryable() << ' ' << Interface.Retryable();
            if (CanManage && State.TailnetNetwork)
            {
                Reply << " ts=" << State.TailnetNetwork->Address.Str();
            }
            Reply << '\n';
            if (CanManage)
            {
                const auto Code = State.ShortPairingCode.empty()
                    ? (State.Pairing ? State.Pairing->Str() : "-")
                    : State.ShortPairingCode;
                Reply << Code << '\n';
                if (State.Confirmation)
                {
                    Reply << State.Confirmation->Id << ' ' << State.Confirmation->Pairing << ' '
                          << lr::Hex(State.Confirmation->Peer.Fingerprint) << ' '
                          << State.Confirmation->Peer.Name << '\n';
                }
                else
                {
                    Reply << "-\n";
                }
                const auto Peers = lr::EncodePeers(State.Peers);
                Reply.write(reinterpret_cast<const char*>(Peers.data()), Peers.size());
            }
            return Reply.str();
        }

        auto ConfigureNetwork(std::string_view Command)
            -> std::string
        {
            if (Command == "NETWORK")
            {
                if (Preferences_.NetworkFile().NeedsSetup())
                {
                    return "ERR network-setup";
                }
                return "OK " + lr::String(Win::EncodeInternet(Preferences_.Network()));
            }
            if (Command == "PREFERENCES-RELOAD")
            {
                if (Preferences_.ReloadUnavailable())
                {
                    Service_.ConfigureInternet(Preferences_.Network());
                }
                return "OK";
            }
            if (Command.size() <= 8)
            {
                return "ERR command";
            }
            const auto Settings = Win::DecodeInternet(lr::ToBytes(Command.substr(8)));
            try
            {
                Preferences_.SaveNetwork(Settings);
            }
            catch (const std::exception&)
            {
                return "ERR preference-not-saved";
            }
            Service_.ConfigureInternet(Settings);
            NextTailnet_ = {};
            return "OK";
        }

        auto ConfigureListener(std::string_view Command) -> std::string
        {
            if (Command == "STOP")
            {
                Service_.Listen(std::nullopt);
                try
                {
                    Preferences_.SaveInterface(std::nullopt);
                }
                catch (const std::exception&)
                {
                    return "ERR stop-not-saved";
                }
                return "OK";
            }
            if (Preferences_.NetworkFile().NeedsSetup())
            {
                return "ERR network-setup";
            }
            const auto Address = lr::IPv4::Parse(Command.substr(7));
            const auto Networks = Win::LanInterfaces();
            const auto Selected = std::ranges::find_if(Networks,
                [&](const auto& Network) { return Address && Network.Address == *Address; });
            if (Selected == Networks.end())
            {
                return "ERR interface";
            }
            auto Id = AdapterId(Selected->Index);
            if (Id.empty())
            {
                return "ERR interface";
            }
            try
            {
                Preferences_.SaveInterface(Win::ReceiverInterfacePreference{std::move(Id), Selected->Address});
            }
            catch (const std::exception&)
            {
                return "ERR preference-not-saved";
            }
            Service_.Listen(*Selected);
            return "OK";
        }

        auto Authorize(std::string_view Command, const Win::DesktopState& State, std::unique_lock<std::mutex>& Lock)
            -> std::string
        {
            std::istringstream Input{std::string(Command)};
            std::string Action, Extra;
            Input >> Action;
            if (Action == "CONFIRM")
            {
                std::uint64_t Id = 0;
                unsigned Allow = 0;
                if (!(Input >> Id >> Allow) || Allow > 1 || Input >> Extra || !State.Confirmation ||
                    State.Confirmation->Id != Id)
                {
                    return "ERR confirmation";
                }
                Service_.Confirm(Id, Allow != 0);
                return "OK";
            }
            std::string Digest;
            if (!(Input >> Digest))
            {
                return "ERR peer";
            }
            const auto Peer = lr::Unhex(Digest);
            if (!Peer || std::ranges::find(State.Peers, *Peer, &lr::Peer::Fingerprint) == State.Peers.end())
            {
                return "ERR peer";
            }
            std::future<bool> Change;
            if (Action == "DIRECT")
            {
                unsigned Allow = 0;
                if (!(Input >> Allow) || Allow > 1 || Input >> Extra)
                {
                    return "ERR permission";
                }
                Change = Service_.SetDirect(*Peer, Allow != 0);
            }
            else if (!(Input >> Extra))
            {
                Change = Service_.Revoke(*Peer);
            }
            else
            {
                return "ERR command";
            }
            Lock.unlock();
            return Service_.AwaitReceiverChange(std::move(Change)) ? "OK" : "ERR trust-not-saved";
        }

        const std::filesystem::path Profile_;
        const std::string Name_;
        const lr::Identity Identity_;
        Win::ReceiverPreferences Preferences_;
        std::shared_ptr<Win::ReceiverFiles> Files_ = std::make_shared<Win::ReceiverFiles>();
        Win::DesktopService Service_;
        Win::DiscoveryService Advertise_;
        Win::TailnetResponder TailnetResponder_;
        lr::Clock::time_point NextTailnet_{};
        bool TailnetRequested_ = false;
        std::mutex Mutex_;
        std::optional<lr::IPv4> Advertised_;
        std::optional<Win::AccountTagDigest> AdvertisedAccountTag_;
        bool AdvertisedTrustedLanDirect_ = false;
        Win::ScopedSleepInhibitor KeepAwake_{false, false};
    };

    auto Run(const std::filesystem::path& Directory, const std::wstring& Event) -> DWORD
    {
        const Handle Stop(OpenEventW(SYNCHRONIZE | EVENT_MODIFY_STATE, FALSE, Event.c_str()), CloseHandle);
        const auto ChangedName = Event + Win::ReceiverNetworkSuffix;
        const Handle Changed(OpenEventW(SYNCHRONIZE, FALSE, ChangedName.c_str()), CloseHandle);
        const auto SasName = Event + Win::ReceiverSasSuffix;
        const Handle Sas(OpenEventW(EVENT_MODIFY_STATE, FALSE, SasName.c_str()), CloseHandle);
        if (!Stop || !Changed || !Sas || !SetDefaultDllDirectories(
                LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32))
        {
            return ERROR_ACCESS_DENIED;
        }
        const auto Profile = Win::PrepareReceiverProfile(Directory / L"ReceiverData");
        Win::RecoverHiddenHostCursors(Profile / L"cursor-hidden.flag");
        if (!SetEnvironmentVariableW(L"GST_REGISTRY", (Profile / L"gst-registry.bin").c_str()))
        {
            return GetLastError();
        }
        WSADATA Wsa{};
        if (WSAStartup(MAKEWORD(2, 2), &Wsa) != 0)
        {
            return ERROR_GEN_FAILURE;
        }
        struct WinsockCleanup
        {
            ~WinsockCleanup() { WSACleanup(); }
        } WsaGuard;
        const auto GstRoot = Directory / L"gstreamer";
        const auto GstPlugins = GstRoot / L"lib" / L"gstreamer-1.0";
        if (std::filesystem::is_directory(GstPlugins))
        {
            SetEnvironmentVariableW(L"GST_PLUGIN_PATH", nullptr);
            SetEnvironmentVariableW(L"GST_PLUGIN_PATH_1_0", nullptr);
            SetEnvironmentVariableW(L"GST_PLUGIN_SYSTEM_PATH_1_0", GstPlugins.c_str());
            SetEnvironmentVariableW(L"GST_REGISTRY_UPDATE", L"yes");
            SetEnvironmentVariableW(L"GST_REGISTRY_FORK", L"no");
        }
        // 异步预热 GStreamer，避免重启/升级后扫描插件阻塞命名管道就绪（首个远控连接经 std::call_once 自动等待完成）。
        std::jthread MediaWarmup([GstRoot](std::stop_token)
        {
            try
            {
                lr::media::Initialize(GstRoot);
            }
            catch (const std::exception&)
            {
            }
        });
        const std::unique_ptr<HWND__, decltype(&DestroyWindow)> Clipboard(
            CreateWindowExW(0, L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr),
            DestroyWindow);
        Agent Receiver(Profile, Sas.get(), Clipboard.get());
        DWORD PipeError = ERROR_SUCCESS;
        std::jthread Pipe([&]
            {
                PipeError = Win::ServeReceiverPipe(Stop.get(),
                    [&](Win::ReceiverCaller Caller, std::string_view Request)
                    {
                        return Receiver.Dispatch(Caller, Request);
                    });
                SetEvent(Stop.get());
            });
        const std::array Events{Stop.get(), Changed.get()};
        DWORD EventReady = WAIT_TIMEOUT;
        try
        {
            while (EventReady == WAIT_TIMEOUT || EventReady == WAIT_OBJECT_0 + 1)
            {
                Receiver.Refresh(EventReady == WAIT_OBJECT_0 + 1);
                EventReady = MsgWaitForMultipleObjectsEx(static_cast<DWORD>(Events.size()), Events.data(), 1000,
                    QS_ALLINPUT, MWMO_INPUTAVAILABLE);
                if (EventReady == WAIT_OBJECT_0 + Events.size())
                {
                    MSG Message{};
                    while (WaitForSingleObject(Stop.get(), 0) == WAIT_TIMEOUT &&
                        PeekMessageW(&Message, nullptr, 0, 0, PM_REMOVE))
                    {
                        DispatchMessageW(&Message);
                    }
                    EventReady = WAIT_TIMEOUT;
                }
            }
        }
        catch (const std::exception&)
        {
            EventReady = WAIT_FAILED;
        }
        SetEvent(Stop.get());
        Pipe.join();
        return EventReady == WAIT_FAILED ? ERROR_GEN_FAILURE : PipeError;
    }
}

int wmain(int Count, wchar_t** Values)
{
    {
        PROCESS_POWER_THROTTLING_STATE PowerState{};
        PowerState.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
        PowerState.ControlMask = 0x1u | 0x4u; // EXECUTION_SPEED | IGNORE_TIMER_RESOLUTION
        PowerState.StateMask = 0;
        SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &PowerState, sizeof(PowerState));
    }
    // 必须声明每监视器 DPI 感知 v2：否则 GetMonitorInfoW 在 125%/150%/200% 缩放下返回逻辑像素，
    // 会导致虚拟屏（如 2772×1240 / 2880×1800）的 MatchesMode 永不匹配、6 秒超时并回退到 16:9 物理屏。
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    constexpr std::wstring_view Prefix = L"--receiver-agent=";
    if (Count != 2 || !std::wstring_view(Values[1]).starts_with(Prefix) || !Win::IsLocalSystem())
    {
        return ERROR_ACCESS_DENIED;
    }
    const auto Event = std::wstring_view(Values[1]).substr(Prefix.size());
    DWORD Session = 0;
    wchar_t Path[MAX_PATH]{};
    const auto Length = GetModuleFileNameW(nullptr, Path, MAX_PATH);
    const auto Directory = std::filesystem::path(Path).parent_path();
    if (!Length || Length >= MAX_PATH || !Win::IsInstalledReceiverDirectory(Directory) ||
        !ProcessIdToSessionId(GetCurrentProcessId(), &Session) || !Session ||
        Session != WTSGetActiveConsoleSessionId() || !Event.starts_with(Win::ReceiverStopPrefix))
    {
        return ERROR_ACCESS_DENIED;
    }
    const auto Com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(Com))
    {
        return ERROR_GEN_FAILURE;
    }
    DWORD Result = ERROR_GEN_FAILURE;
    try
    {
        Win::InstallCrashHandler(Directory / L"ReceiverData" / L"crashes", "0.6.65+7");
        Result = Run(Directory, std::wstring(Event));
    }
    catch (const std::exception&)
    {
        OutputDebugStringW(L"LanRemote receiver agent could not initialize its machine profile.");
    }
    CoUninitialize();
    return static_cast<int>(Result);
}
