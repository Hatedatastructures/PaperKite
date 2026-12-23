#include <network/signaling/Control.hpp>

#include <openssl/pem.h>
#include <openssl/rand.h>

#include <ctime>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <sstream>
#ifdef LR_TEST_WINDOWS_CREDENTIALS
#include <platform/windows/Credentials.hpp>
#include <platform/windows/detail/ReceiverPreferences.hpp>
#include <platform/windows/detail/ReceiverProfile.hpp>
#include <platform/windows/detail/WorkspacePreferences.hpp>
#include <windows.h>
#include <barrier>
#include <random>
#endif

using namespace lr;
using namespace std::chrono_literals;
constexpr IPv4 Loopback{0x7f000001};

#ifdef LR_TEST_WINDOWS_CREDENTIALS
struct Fixture
{
    std::filesystem::path Path;

    Fixture()
    {
        Path = std::filesystem::temp_directory_path() /
            ("LanRemote-tls-" + std::to_string(std::random_device{}()));
        if (!std::filesystem::create_directory(Path))
            throw std::runtime_error("test profile already exists");
    }

    ~Fixture()
    {
        std::error_code Ec;
        std::filesystem::remove_all(Path, Ec);
    }
};
#endif

void Check(bool Condition, const char* Label)
{
    if (!Condition)
        throw std::runtime_error(Label);
}

#ifdef LR_TEST_WINDOWS_CREDENTIALS
void VerifyCredentialFailures(const std::filesystem::path& Root)
{
    const auto Settings = Root / "settings.bin";
    Check(LoadUserSettings(Settings).empty(), "missing settings did not return defaults");
    SaveUserSettings(Settings, {});
    Check(LoadUserSettings(Settings).empty(), "valid encrypted empty settings did not round trip");

    const auto CheckFailure = [](const auto& Load, std::string_view Expected)
    {
        try
        {
            Load();
        }
        catch (const std::runtime_error& Error)
        {
            Check(std::string_view(Error.what()).starts_with(Expected), "unexpected credential error");
            return;
        }
        throw std::runtime_error("invalid credential file was accepted");
    };
    std::ofstream(Settings, std::ios::binary).close();
    CheckFailure([&] { (void)LoadUserSettings(Settings); }, "empty credential file");
    std::ofstream(Settings, std::ios::binary) << "invalid DPAPI";
    CheckFailure([&] { (void)LoadUserSettings(Settings); }, "CryptUnprotectData failed");
    std::filesystem::resize_file(Settings, 1024 * 1024);
    CheckFailure([&] { (void)LoadUserSettings(Settings); }, "credential file is too large");

    const auto Directory = Root / "damaged";
    std::filesystem::create_directory(Directory);
    const auto Path = Directory / "identity.bin";
    std::ofstream(Path, std::ios::binary).close();
    const auto LoadIdentity = [&] { (void)IdentityStore(Directory).LoadOrCreate("Test identity"); };
    CheckFailure(LoadIdentity, "empty credential file");
    Check(std::filesystem::file_size(Path) == 0, "empty identity was replaced");
    std::ofstream(Path, std::ios::binary) << "invalid identity";
    CheckFailure(LoadIdentity, "invalid identity file");
    {
        const auto Handle = CreateFileW(Path.c_str(), GENERIC_READ, 0, nullptr,
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        Check(Handle != INVALID_HANDLE_VALUE, "could not lock the identity file");
        const std::unique_ptr<void, decltype(&CloseHandle)> Locked(Handle, CloseHandle);
        CheckFailure(LoadIdentity, "cannot open credential file");
    }
    std::ifstream Preserved(Path, std::ios::binary);
    Check(std::string(std::istreambuf_iterator<char>(Preserved), {}) == "invalid identity",
        "unreadable or corrupt identity was replaced");
}

void VerifyPreferenceRecovery(const std::filesystem::path& Root)
{
    using namespace lr::windows;
    const auto Devices = Root / "device-preferences.bin";
    const auto Session = Root / "session-ui.bin";
    const auto Appearance = Root / "appearance.bin";
    const auto Network = Root / "internet.bin";
    const auto Permission = Root / "receiving-enabled.bin";
    PreferenceFile DeviceFile, SessionFile, AppearanceFile, NetworkFile;
    Check(DeviceFile.Read(Devices, LoadDevicePreferences).empty() && !DeviceFile.Recovered() &&
            DeviceFile.ForSave() == Devices && !std::filesystem::exists(Devices), "new profile changed during read");
    SaveUserSettings(Appearance, ToBytes("system"));
    const auto Invalid = std::string("unreadable preference fixture");
    for (const auto& File : {Devices, Session, Network, Permission})
        std::ofstream(File, std::ios::binary) << Invalid;
    Check(DeviceFile.Read(Devices, LoadDevicePreferences).empty() && DeviceFile.Error() &&
            DeviceFile.Recovered() && DeviceFile.NeedsSetup(), "unreadable preferences blocked startup");
    Check(SessionFile.Read(Session, ReadSessionPreferences).Launch == SessionLaunch::Window &&
            SessionFile.Recovered(), "unreadable window preference did not fall back");
    Check(AppearanceFile.Read(Appearance, ReadAppearance) == "system" && !AppearanceFile.Recovered(),
        "independent window setting was lost");
    Check(!NetworkFile.Read(Network, LoadInternet).Enabled && NetworkFile.NeedsSetup(),
        "failed network settings must suspend automatic reception");
    Check(!LoadPermission(Permission, true), "invalid permissions enabled receiving");
    Check(!LoadPermission(Root / "unattended.bin") && !LoadPermission(Root / "trusted-lan-direct.bin") &&
            LoadPermission(Root / "new-optional.bin", true),
        "default setting mismatch");
    for (const auto* Flag : {"enabled", "disabled", "unknown", ""})
    {
        SaveUserSettings(Permission, ToBytes(Flag));
        Check(LoadPermission(Permission, true) == (std::string_view(Flag) == "enabled"),
            "a disabled or malformed flag grants access");
    }
    Check(!std::filesystem::exists(DeviceFile.ForSave()) && !std::filesystem::exists(SessionFile.ForSave()),
        "reading damaged preferences created files");
    const Digest Id{};
    SaveDevicePreferences(DeviceFile.ForSave(), {{Id, {"Desk", true, 123}}});
    SaveUserSettings(SessionFile.ForSave(), Bytes{1, 2, 1, 0, 1, 0});
    SaveInternet(NetworkFile.ForSave(), InternetSettings{});
    for (const auto& File : {Devices, Session, Network})
    {
        std::ifstream Original(File, std::ios::binary);
        Check(std::string(std::istreambuf_iterator<char>(Original), {}) == Invalid,
            "recovery replaced protected data");
    }
    const auto Reloaded = DeviceFile.Read(Devices, LoadDevicePreferences);
    const auto Ui = SessionFile.Read(Session, ReadSessionPreferences);
    Check(Reloaded.at(Id).Pinned && Reloaded.at(Id).Alias == "Desk" && Ui.LastFullscreen &&
            Ui.Launch == SessionLaunch::Remember && Ui.CloseWithF9 && !DeviceFile.NeedsSetup(),
        "recovery preferences did not survive restart");
    Check(!NetworkFile.Read(Network, LoadInternet).Enabled && !NetworkFile.NeedsSetup(),
        "explicitly saved offline settings treated as unreadable");
    const auto DeniesWrite = [](const auto& File)
    {
        try { (void)File.ForSave(); }
        catch (const std::runtime_error&) { return true; }
        return false;
    };
    SaveUserSettings(NetworkFile.ForSave(), {});
    (void)NetworkFile.Read(Network, LoadInternet);
    Check(NetworkFile.NeedsSetup() && DeniesWrite(NetworkFile), "empty network recovery silently enabled defaults");
    SaveUserSettings(SessionFile.ForSave(), Bytes{1, 3, 1, 0, 1, 0});
    (void)SessionFile.Read(Session, ReadSessionPreferences);
    Check(SessionFile.NeedsSetup() && DeniesWrite(SessionFile), "damaged secondary file is writable");
    SaveDevicePreferences(Devices, {{Id, {"Restored", false, 8}}});
    Check(DeviceFile.Read(Devices, LoadDevicePreferences).at(Id).Alias == "Restored" &&
            DeviceFile.ForSave() == Devices, "restored original was ignored");
    {
        const auto Handle = CreateFileW(Devices.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        Check(Handle != INVALID_HANDLE_VALUE, "cannot open preference fixture for exclusive access");
        const std::unique_ptr<void, decltype(&CloseHandle)> Locked(Handle, CloseHandle);
        Check(DeviceFile.Read(Devices, LoadDevicePreferences).empty() && DeniesWrite(DeviceFile),
            "temporary lock should be read-only");
    }
    try
    {
        (void)TrustStore(Session).Load();
        throw std::runtime_error("invalid trust record accepted");
    }
    catch (const ProtectedDataError& Error)
    {
        Check(Error.Kind == ProtectedDataError::Record::TrustedPeers && Error.Code != 0,
            "trust validation lost its error details");
    }
    std::cout << "Optional Windows preferences isolated, originals preserved, access flags fail closed\n";
}

// 测试进程只拥有自己新建的临时目录。真实机器目录的保护策略另行验证，测试不需要管理员权限。
auto CheckFixturePreferencePaths(const std::filesystem::path& Original)
    -> void
{
    Check(Original.parent_path().filename() == L"Machine" &&
            (Original.filename() == L"internet.bin" || Original.filename() == L"receiver-interface.bin"),
        "unexpected receiver preference fixture");
    for (const auto& Path : {Original, lr::windows::PreferenceFile::RecoveryPath(Original)})
    {
        if (std::filesystem::exists(Path))
        {
            Check(std::filesystem::is_regular_file(Path) && std::filesystem::hard_link_count(Path) == 1,
                "invalid receiver fixture file");
        }
    }
}

[[nodiscard]] auto Rejected(auto Operation)
    -> bool
{
    try
    {
        Operation();
        return false;
    }
    catch (const std::runtime_error&)
    {
        return true;
    }
}

[[nodiscard]] auto FixtureBytes(const std::filesystem::path& Path)
    -> std::string
{
    std::ifstream Input(Path, std::ios::binary);
    Check(Input.is_open(), "missing receiver fixture");
    return std::string(std::istreambuf_iterator<char>(Input), {});
}

auto VerifyReceiverPreferenceRecovery(const std::filesystem::path& Root)
    -> void
{
    namespace Win = lr::windows;
    const auto Profile = Root / L"ReceiverData" / L"Machine";
    Check(std::filesystem::create_directories(Profile), "receiver profile fixture already exists");
    const auto Network = Profile / L"internet.bin";
    const auto Adapter = Profile / L"receiver-interface.bin";
    const auto NetworkCopy = Win::PreferenceFile::RecoveryPath(Network);
    const auto AdapterCopy = Win::PreferenceFile::RecoveryPath(Adapter);
    const auto Selection = Win::ReceiverInterfacePreference{
        "{00000000-0000-0000-0000-000000000001}", *IPv4::Parse("192.168.1.15")};
    Win::ReceiverPreferences Fresh(Profile, CheckFixturePreferencePaths);
    Check(Fresh.CanListen() && !Fresh.Selected() && std::filesystem::is_empty(Profile),
        "missing receiver settings should retain first-use behavior");
    Fresh.SaveInterface(Selection);
    Fresh.SaveInterface(std::nullopt);
    Win::ReceiverPreferences Stopped(Profile, CheckFixturePreferencePaths);
    Check(!Stopped.CanListen() && !Stopped.InterfaceFile().NeedsSetup() && !Stopped.Selected(),
        "an explicit stop was confused with first use");
    const auto Invalid = std::string("invalid protected preference");
    std::ofstream(Network, std::ios::binary) << Invalid;
    Win::ReceiverPreferences NetworkOnly(Profile, CheckFixturePreferencePaths);
    Check(NetworkOnly.NetworkFile().NeedsSetup() && !NetworkOnly.NetworkFile().ReadOnly() &&
            !NetworkOnly.CanListen() && !NetworkOnly.InterfaceFile().NeedsSetup(),
        "network failure lost the saved stop state");
    Win::InternetSettings Settings;
    Settings.RouteMode = Win::RouteMode::Relay;
    NetworkOnly.SaveNetwork(Settings);
    Check(!NetworkOnly.CanListen() && !NetworkOnly.NetworkFile().NeedsSetup() &&
            FixtureBytes(Network) == Invalid && Win::LoadInternet(NetworkCopy).RouteMode == Settings.RouteMode,
        "repairing the network enabled a stopped receiver or changed its original");

    SaveUserSettings(Adapter, ToBytes("LRINTERFACE1 {ZZZZZZZZ-0000-0000-0000-000000000001} 192.168.1.15"));
    const auto Malformed = FixtureBytes(Adapter);
    Win::ReceiverPreferences AdapterOnly(Profile, CheckFixturePreferencePaths);
    Check(!AdapterOnly.CanListen() && AdapterOnly.InterfaceFile().NeedsSetup() &&
            !AdapterOnly.NetworkFile().NeedsSetup() && !std::filesystem::exists(AdapterCopy),
        "a malformed adapter id fell back to another network");
    AdapterOnly.SaveInterface(std::nullopt);
    Check(FixtureBytes(Adapter) == Malformed, "saving a stop replaced an invalid primary adapter");
    SaveUserSettings(Adapter, ToBytes(Selection.Encode()));
    Win::ReceiverPreferences RestoredPrimary(Profile, CheckFixturePreferencePaths);
    Check(!RestoredPrimary.CanListen() && !RestoredPrimary.Selected() &&
            String(LoadUserSettings(AdapterCopy)) == Win::ReceiverInterfacePreference::Stopped,
        "an old primary setting undid a later stop");
    RestoredPrimary.SaveInterface(Selection);
    Win::ReceiverPreferences Resumed(Profile, CheckFixturePreferencePaths);
    Check(Resumed.CanListen() && Resumed.Selected() && Resumed.Selected()->Address == Selection.Address &&
            Resumed.Network().RouteMode == Settings.RouteMode,
        "explicit receiver settings failed to survive restart");

    std::ofstream(Adapter, std::ios::binary) << Malformed;
    SaveUserSettings(AdapterCopy, {});
    SaveUserSettings(NetworkCopy, ToBytes("bad network version"));
    const auto BadNetworkCopy = FixtureBytes(NetworkCopy);
    const auto BadAdapterCopy = FixtureBytes(AdapterCopy);
    Win::ReceiverPreferences Damaged(Profile, CheckFixturePreferencePaths);
    Check(!Damaged.CanListen() && Damaged.NetworkFile().ReadOnly() && Damaged.InterfaceFile().ReadOnly() &&
            !Damaged.NetworkFile().Retryable() && !Damaged.InterfaceFile().Retryable(),
        "unreadable receiver copies became writable or retryable");
    Check(!Damaged.ReloadUnavailable() && !Damaged.ReloadUnavailable() &&
            Rejected([&] { Damaged.SaveNetwork(Settings); }) &&
            Rejected([&] { Damaged.SaveInterface(std::nullopt); }) &&
            FixtureBytes(Network) == Invalid && FixtureBytes(Adapter) == Malformed &&
            FixtureBytes(NetworkCopy) == BadNetworkCopy && FixtureBytes(AdapterCopy) == BadAdapterCopy,
        "repeated repair attempts replaced damaged settings");
}

auto VerifyReceiverPreferenceLocks(const std::filesystem::path& Root, bool Recovery)
    -> void
{
    namespace Win = lr::windows;
    const auto Profile = Root / L"ReceiverData" / L"Machine";
    Check(std::filesystem::create_directories(Profile), "receiver lock fixture already exists");
    const auto Network = Profile / L"internet.bin";
    const auto Adapter = Profile / L"receiver-interface.bin";
    const auto Target = Recovery ? Win::PreferenceFile::RecoveryPath(Network) : Network;
    if (Recovery)
    {
        std::ofstream(Network, std::ios::binary) << "bad primary";
    }
    Win::InternetSettings Settings;
    Settings.RouteMode = Win::RouteMode::Relay;
    Win::SaveInternet(Target, Settings);
    SaveUserSettings(Adapter, ToBytes("192.168.1.5"));
    const auto Original = FixtureBytes(Target);
    const auto Lock = [](const std::filesystem::path& Path)
    {
        const auto File = CreateFileW(Path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        Check(File != INVALID_HANDLE_VALUE, "cannot lock receiver fixture");
        return std::unique_ptr<void, decltype(&CloseHandle)>(File, CloseHandle);
    };
    auto NetworkLock = Lock(Target);
    auto AdapterLock = Lock(Adapter);
    Win::ReceiverPreferences Preferences(Profile, CheckFixturePreferencePaths);
    Check(!Preferences.CanListen() && Preferences.NetworkFile().ReadOnly() &&
            Preferences.NetworkFile().Retryable() && Preferences.InterfaceFile().Retryable() &&
            !Preferences.ReloadUnavailable() && !Preferences.CanListen(),
        "sharing violations did not suspend receiver settings");
    NetworkLock.reset();
    Check(Rejected([&] { Preferences.SaveNetwork({}); }) && FixtureBytes(Target) == Original,
        "stale defaults replaced settings after unlock");
    Check(Preferences.ReloadUnavailable() && Preferences.Network().RouteMode == Settings.RouteMode &&
            !Preferences.NetworkFile().ReadOnly() && Preferences.InterfaceFile().Retryable() &&
            !Preferences.CanListen(), "partial reload started reception");
    AdapterLock.reset();
    Check(!Preferences.ReloadUnavailable() && !Preferences.ReloadUnavailable() && Preferences.Selected() &&
            !Preferences.CanListen() && FixtureBytes(Target) == Original,
        "repeated reload enabled the receiver or wrote the network");
    Preferences.SaveInterface(Win::ReceiverInterfacePreference{
        "{00000000-0000-0000-0000-000000000001}", *IPv4::Parse("192.168.1.5")});
    Check(Preferences.CanListen(), "explicit listener enable was not accepted after reload");
    AdapterLock = Lock(Adapter);
    Check(Rejected([&] { Preferences.SaveInterface(std::nullopt); }) && !Preferences.CanListen() &&
            Preferences.InterfaceFile().Retryable() && Preferences.InterfaceFile().ReadOnly(),
        "failed stop persistence re-enabled reception");
}

auto VerifyReceiverNetworkConfirmation(const std::filesystem::path& Root)
    -> void
{
    namespace Win = lr::windows;
    const auto Profile = Root / L"ReceiverData" / L"Machine";
    Check(std::filesystem::create_directories(Profile), "receiver network fixture already exists");
    const auto Network = Profile / L"internet.bin";
    SaveUserSettings(Network, {});
    const auto Invalid = FixtureBytes(Network);
    Win::ReceiverPreferences Preferences(Profile, CheckFixturePreferencePaths);
    const Win::ReceiverInterfacePreference Selection{
        "{00000000-0000-0000-0000-000000000001}", *IPv4::Parse("192.168.1.15")};
    Check(!Preferences.CanListen() && Preferences.NetworkFile().NeedsSetup() &&
            Rejected([&] { Preferences.SaveInterface(Selection); }) &&
            !std::filesystem::exists(Profile / L"receiver-interface.bin"),
        "a network fault allowed automatic or manual reception before confirmation");
    Preferences.SaveNetwork({});
    Check(Preferences.CanListen() && FixtureBytes(Network) == Invalid,
        "explicit offline network settings did not unblock the default receiver");
    Win::InternetSettings Updated;
    Updated.RouteMode = Win::RouteMode::Relay;
    const auto Copy = Win::PreferenceFile::RecoveryPath(Network);
    Win::SaveInternet(Copy, Updated);
    const auto OtherSave = FixtureBytes(Copy);
    Check(Rejected([&] { Preferences.SaveNetwork({}); }) && !Preferences.CanListen() &&
            Preferences.NetworkFile().ReadOnly() && Preferences.ReloadUnavailable() &&
            Preferences.Network().RouteMode == Updated.RouteMode && !Preferences.CanListen() &&
            FixtureBytes(Copy) == OtherSave, "a stale save replaced a changed network preference");
}

auto VerifyMachinePreferences(const std::filesystem::path& Root)
    -> void
{
    namespace Win = lr::windows;
    VerifyReceiverPreferenceRecovery(Root / L"corrupt");
    VerifyReceiverNetworkConfirmation(Root / L"network");
    VerifyReceiverPreferenceLocks(Root / L"locked", false);
    VerifyReceiverPreferenceLocks(Root / L"locked-copy", true);
    const auto Data = Root / L"ReceiverData";
    const auto Profile = Data / L"Machine";
    Check(std::filesystem::create_directories(Profile), "receiver path fixture already exists");
    const auto Network = Profile / L"internet.bin";
    const auto Trust = Profile / L"trust.bin";
    const auto Recovery = Win::PreferenceFile::RecoveryPath(Network);
    Check(Rejected([&] { (void)Win::PrepareReceiverProfile(Data); }) &&
            Rejected([&] { Win::CheckReceiverPreferencePaths(Network); }) &&
            Rejected([&] { Win::CheckReceiverPreferencePaths(Trust); }) && std::filesystem::is_empty(Profile),
        "an unprotected profile was accepted or an absent machine identity was recreated");
    Win::ReceiverPreferences Preferences(Profile, CheckFixturePreferencePaths);
    std::ofstream(Trust, std::ios::binary) << "preserve trust";
    std::filesystem::create_hard_link(Trust, Recovery);
    try
    {
        Win::CheckReceiverFile(Recovery);
        throw std::runtime_error("hard-linked recovery accepted");
    }
    catch (const std::runtime_error& Failure)
    {
        Check(std::string_view(Failure.what()) == "invalid receiver profile path",
            "receiver recovery link passed file-type validation");
    }
    Check(Rejected([&] { Preferences.SaveNetwork({}); }) && !Preferences.CanListen() &&
            Preferences.NetworkFile().ReadOnly() && FixtureBytes(Trust) == "preserve trust" &&
            std::filesystem::hard_link_count(Recovery) == 2 && !std::filesystem::exists(Network),
        "a link added after loading was modified during save");
    std::cout << "Machine receiver preferences, locked reload, explicit stop and path checks passed\n";
}

void VerifyConcurrentIdentity(const std::filesystem::path& Path)
{
    constexpr std::size_t Workers = 8;
    std::barrier Start(static_cast<std::ptrdiff_t>(Workers));
    std::array<std::future<Digest>, Workers> Results;
    for (auto& Result : Results)
    {
        Result = std::async(std::launch::async, [&]
            {
                Start.arrive_and_wait();
                return IdentityStore(Path).LoadOrCreate("Concurrent identity").Fingerprint;
            });
    }
    const auto Winner = Results.front().get();
    for (std::size_t Index = 1; Index < Results.size(); ++Index)
    {
        Check(Results[Index].get() == Winner, "concurrent creator did not reuse the winning identity");
    }
    Check(IdentityStore(Path).LoadOrCreate("Recovered identity").Fingerprint == Winner,
        "winning identity did not survive reload");
    Check(std::distance(std::filesystem::directory_iterator(Path), std::filesystem::directory_iterator{}) == 1,
        "concurrent creation left temporary credential files");
}
#endif

void Trial(const Identity& Host, const Identity& Client, bool RejectHost, bool RejectClient, bool Stall)
{
    asio::io_context Io;
    TlsContext ServerContext(Host, true), ClientContext(Client, false);
    Tcp::acceptor Listener(Io, {asio::ip::address_v4::loopback(), 0});
    const Address Address{Loopback, Listener.local_endpoint().port()};
    auto Server = std::make_shared<ControlChannel>(Io.get_executor(), ServerContext, true);
    auto Viewer = std::make_shared<ControlChannel>(Io.get_executor(), ClientContext, false);
    auto HostJob = asio::co_spawn(
        Io,
        [&]() -> asio::awaitable<void>
        {
            co_await Listener.async_accept(Server->Socket(), asio::use_awaitable);
            const auto Peer = co_await Server->Handshake([&](const Digest& Id)
                { return !RejectClient && Id == Client.Fingerprint; }, 2s);
            Check(Peer == Client.Fingerprint, "mutual TLS peer pin");
            const auto Request = co_await Server->Read(Stall ? 120ms : 2s);
            Check(Request.Kind == Kind::Ping && String(Request.Body) == "ping", "bounded frame");
            co_await Server->Write(Kind::Pong, ToBytes("pong"), 2s);
            Server->Close();
        },
        asio::use_future);
    auto ViewJob = asio::co_spawn(
        Io,
        [&]() -> asio::awaitable<void>
        {
            co_await Viewer->Connect(Loopback, Address, 2s);
            const auto Peer = co_await Viewer->Handshake([&](const Digest& Id)
                { return !RejectHost && Id == Host.Fingerprint; }, 2s);
            Check(Peer == Host.Fingerprint, "host pin");
            if (!Stall)
            {
                co_await Viewer->Write(Kind::Ping, ToBytes("ping"), 2s);
                const auto Response = co_await Viewer->Read(2s);
                Check(Response.Kind == Kind::Pong && String(Response.Body) == "pong", "round-trip frame");
            }
            Viewer->Close();
        },
        asio::use_future);
    asio::steady_timer Shield(Io);
    Shield.expires_after(4s);
    Shield.async_wait(
        [&](boost::system::error_code Error)
        {
            if (!Error)
            {
                Server->Close();
                Viewer->Close();
            }
        });
    const auto Limit = Clock::now() + 5s;
    while (HostJob.wait_for(0s) != std::future_status::ready ||
        ViewJob.wait_for(0s) != std::future_status::ready)
    {
        if (Clock::now() > Limit)
            throw std::runtime_error("test did not terminate");
        Io.run_one();
    }
    auto Failed = [](std::future<void>& Result)
    {
        try
        {
            Result.get();
            return false;
        }
        catch (const boost::system::system_error&)
        {
            return true;
        }
    };
    if (RejectHost)
        Check(Failed(ViewJob) && Viewer->IdentityRejected(), "wrong host identity accepted");
    else if (RejectClient)
        Check(Failed(HostJob) && Server->IdentityRejected(), "unknown client accepted");
    else if (Stall)
        Check(Failed(HostJob), "missing frame accepted");
    else
    {
        ViewJob.get();
        HostJob.get();
    }
}

Identity LoadFixtureIdentity(const std::filesystem::path& Root, const std::string& Name)
{
    const auto Read = [&](const char* Extension)
    {
        std::ifstream Input(Root / (Name + Extension), std::ios::binary);
        Check(Input.is_open(), "could not open relay test identity");
        return std::string(std::istreambuf_iterator<char>(Input), {});
    };
    return RestoreIdentity(Read(".pem"), Read(".key"));
}

void ShortPairTrial(const std::filesystem::path& Root, std::uint16_t Port)
{
    const auto Hub = LoadFixtureIdentity(Root, "server"), Host = LoadFixtureIdentity(Root, "host");
    const auto Viewer = LoadFixtureIdentity(Root, "caller"), Other = LoadFixtureIdentity(Root, "legacy");
    TlsContext HostClient(Host, false), ViewerClient(Viewer, false);
    TlsContext HostInner(Host, true), WrongHostInner(Other, true), WrongViewerInner(Other, false);
    asio::io_context Io;
    const Address Service{Loopback, Port};
    const auto Link = [&](TlsContext& Context)
    { return std::make_shared<HubLink>(Io.get_executor(), Context); };
    const auto NewToken = []
    {
        Digest Token{};
        Check(RAND_bytes(Token.data(), static_cast<int>(Token.size())) == 1,
            "could not generate test pairing token");
        return Token;
    };
    auto Registration = Link(HostClient);
    auto Register = asio::co_spawn(
        Io,
        [&]() -> asio::awaitable<void>
        {
            auto WrongPin = Link(ViewerClient);
            try
            {
                co_await WrongPin->Open(Loopback, Service, Host.Fingerprint, 3s);
            }
            catch (const ProtocolError&)
            {
            }
            Check(WrongPin->CertificateRejected(), "wrong relay pin accepted");
            co_await Registration->Open(Loopback, Service, Hub.Fingerprint, 3s);
            co_await Registration->Write("LISTEN", 3s);
            CheckHubReply(co_await Registration->Read(3s), "READY");

            const auto Token = NewToken();
            auto Publisher = Link(HostClient);
            co_await Publisher->Open(Loopback, Service, Hub.Fingerprint, 3s);
            const auto Offer = co_await Publisher->PublishPairCode(Token, 30s, 3s);
            auto Canceller = Link(HostClient);
            co_await Canceller->Open(Loopback, Service, Hub.Fingerprint, 3s);
            co_await Canceller->CancelPairCode(Token, 3s);
            auto Dial = Link(ViewerClient);
            co_await Dial->Open(Loopback, Service, Hub.Fingerprint, 3s);
            try
            {
                co_await Dial->RedeemPairCode(Offer.Code, 3s);
            }
            catch (const ProtocolError&)
            {
                co_return;
            }
            throw std::runtime_error("cancelled code redeemed");
        },
        asio::use_future);
    Io.run();
    Register.get();

    enum class Mismatch
    {
        None,
        Host,
        Viewer
    };
    for (const auto Mode : {Mismatch::None, Mismatch::Host, Mismatch::Viewer})
    {
        const auto Token = NewToken();
        auto Receiver = std::make_shared<ControlChannel>(Io.get_executor(),
            Mode == Mismatch::Host ? WrongHostInner : HostInner, true);
        auto Sender = std::make_shared<ControlChannel>(Io.get_executor(),
            Mode == Mismatch::Viewer ? WrongViewerInner : ViewerClient, false);
        Io.restart();
        auto Publish = asio::co_spawn(
            Io,
            [&]() -> asio::awaitable<HubPairCode>
            {
                auto Publisher = Link(HostClient);
                co_await Publisher->Open(Loopback, Service, Hub.Fingerprint, 3s);
                co_return co_await Publisher->PublishPairCode(Token, 30s, 3s);
            },
            asio::use_future);
        Io.run();
        const auto Offer = Publish.get();
        Check(Offer.Ttl == 30s && ValidHubPairCode(Offer.Code), "invalid native short-code offer");

        Io.restart();
        auto HostJob = asio::co_spawn(
            Io,
            [&]() -> asio::awaitable<void>
            {
                std::istringstream Request(co_await Registration->Read(3s));
                std::string Op, Ticket, Peer, Purpose, Extra;
                Check(static_cast<bool>(Request >> Op >> Ticket >> Peer >> Purpose) && !(Request >> Extra) &&
                        Op == "IN" && Purpose == "pair-code",
                    "invalid native short-code invitation");
                const auto Expected = Unhex(Peer);
                Check(Expected == Viewer.Fingerprint,
                    "invitation was not bound to the redeeming certificate");
                auto Join = Link(HostClient);
                Receiver->AttachHub(Join);
                co_await Join->Open(Loopback, Service, Hub.Fingerprint, 3s);
                co_await Join->Write("JOIN " + Ticket, 3s);
                CheckHubReply(co_await Join->Read(3s), "OK");
                co_await Receiver->Handshake([&](const Digest& Id) { return Id == Expected; }, 3s);
                const auto First = co_await Receiver->Read(3s);
                Check(First.Kind == Kind::PairNamed && ReadPairRequest(First.Body).second == Token,
                    "inner pairing token mismatch");
                co_await Receiver->Write(Kind::Pending, {}, 3s);
            },
            asio::use_future);
        auto ViewerJob = asio::co_spawn(
            Io,
            [&]() -> asio::awaitable<void>
            {
                auto Dial = Link(ViewerClient);
                Sender->AttachHub(Dial);
                co_await Dial->Open(Loopback, Service, Hub.Fingerprint, 3s);
                const auto Target = co_await Dial->RedeemPairCode(Offer.Code, 3s);
                Check(Target.Token == Token && Target.Fingerprint == Host.Fingerprint,
                    "native redemption identity or token mismatch");
                co_await Sender->Handshake([&](const Digest& Id) { return Id == Target.Fingerprint; }, 3s);
                co_await Sender->Write(Kind::PairNamed, MakePairRequest("Viewer", Target.Token), 3s);
                Check((co_await Sender->Read(3s)).Kind == Kind::Pending,
                    "missing inner pairing confirmation frame");
            },
            asio::use_future);
        Io.run();
        const auto Rejected = [](std::future<void>& Job)
        {
            try
            {
                Job.get();
                return false;
            }
            catch (const boost::system::system_error&)
            {
                return true;
            }
        };
        if (Mode == Mismatch::Host)
            Check(Rejected(ViewerJob) && Sender->IdentityRejected(), "wrong inner host accepted");
        else if (Mode == Mismatch::Viewer)
            Check(Rejected(HostJob) && Receiver->IdentityRejected(), "wrong inner viewer accepted");
        else
        {
            HostJob.get();
            ViewerJob.get();
        }
        Receiver->Close();
        Sender->Close();
    }
}

int main(int Count, char** Args)
try
{
    if (Count == 4 && std::string_view(Args[1]) == "--hub-pair-code")
    {
        ShortPairTrial(Args[2], static_cast<std::uint16_t>(std::stoul(Args[3])));
        std::cout << "Pinned relay lookup, cancellation and inner TLS peer binding passed\n";
        return 0;
    }
#ifdef LR_TEST_WINDOWS_CREDENTIALS
    Fixture Fixture;
    VerifyMachinePreferences(Fixture.Path / "receiver");
    if (Count == 2 && std::string_view(Args[1]) == "--receiver-preferences")
    {
        return 0;
    }
    VerifyCredentialFailures(Fixture.Path);
    VerifyPreferenceRecovery(Fixture.Path);
    VerifyConcurrentIdentity(Fixture.Path / "concurrent");
    const auto Host = IdentityStore(Fixture.Path / "host").LoadOrCreate("Host");
    const auto Client = IdentityStore(Fixture.Path / "viewer").LoadOrCreate("Viewer");
    const auto Restored = IdentityStore(Fixture.Path / "host").LoadOrCreate("Host after restart");
    TrustStore Trust(Fixture.Path / "trust.bin");
    Trust.Save(std::array{Peer{Client.Fingerprint, "Viewer", {Loopback, ControlPort}, true}});
    Check(Trust.Load().front().Fingerprint == Client.Fingerprint, "persistent DPAPI trust");
    Trust.Save({});
    Check(Trust.Load().empty(), "atomic removal");
    std::cout << "Windows DPAPI identity and trust persistence passed\n";
#else
    const auto Host = CreateIdentity("Host");
    const auto Client = CreateIdentity("Viewer");
    const auto Restored = RestoreIdentity(Host.CertificatePem, Host.PrivateKeyPem);
#endif
    Check(Host.Fingerprint == Restored.Fingerprint && Host.Fingerprint != Client.Fingerprint,
        "unique identities and stable fingerprint after loading");
    const std::unique_ptr<BIO, decltype(&BIO_free)> Pem(
        BIO_new_mem_buf(Client.CertificatePem.data(), static_cast<int>(Client.CertificatePem.size())),
        BIO_free);
    Check(static_cast<bool>(Pem), "could not read issued certificate");
    const std::unique_ptr<X509, decltype(&X509_free)> Certificate(
        PEM_read_bio_X509(Pem.get(), nullptr, nullptr, nullptr), X509_free);
    const auto LocalTime = std::time(nullptr);
    for (int Lag = 0; Lag < 60; ++Lag)
    {
        auto PeerTime = LocalTime - Lag;
        Check(Certificate && X509_cmp_time(X509_get0_notBefore(Certificate.get()), &PeerTime) < 0,
            "new device certificate fails within the supported clock tolerance");
    }
    Trial(Host, Client, false, false, false);
    unsigned DelegatedSignatures = 0;
    const auto Delegated = RestoreDelegatedIdentity(Client.CertificatePem,
        [&](std::span<const std::uint8_t> Digest)
        {
            ++DelegatedSignatures;
            return SignIdentityDigest(Client, Digest);
        });
    Check(Delegated.PrivateKeyPem.empty() && Delegated.Fingerprint == Client.Fingerprint,
        "delegated identity changed the fingerprint or contained a private key");
    Trial(Host, Delegated, false, false, false);
    Trial(Delegated, Host, false, false, false);
    Check(DelegatedSignatures == 2, "TLS client and server did not use the delegated signer");
    Trial(Host, Client, true, false, false);
    Trial(Host, Client, false, true, false);
    Trial(Host, Client, false, false, true);
    std::cout << "Mutual TLS, host pin mismatch, unknown client and incomplete frame passed\n";
    return 0;
}
catch (const std::exception& Error)
{
    std::cerr << Error.what() << '\n';
    return 1;
}
