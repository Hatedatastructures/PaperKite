#include <network/signaling/Identity.hpp>
#include <platform/windows/Credentials.hpp>
#include <platform/windows/Runtime.hpp>
#include <platform/windows/detail/ReceiverInterface.hpp>
#include <platform/windows/detail/runtime/LanRoute.hpp>
#include <platform/windows/detail/runtime/Helpers.hpp>
#include "FileSession.hpp"
#include "WallpaperFixture.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <fstream>
#include <future>
#include <iostream>
#include <memory>
#include <random>
#include <string_view>
#include <thread>

using namespace lr;
using namespace lr::windows;
using namespace std::chrono_literals;

const Interface Loopback{{0x7f000001}, 32, 0, "Loopback fixture"};

void VerifyLanRoute()
{
    using runtime::SelectViewerPath;
    using runtime::ViewerCandidates;
    using runtime::ViewerPath;
    for (const auto Mode : {RouteMode::Automatic, RouteMode::Lan, RouteMode::Direct,
             RouteMode::Relay, RouteMode::Proxy, RouteMode::SplitProxy})
    {
        const bool Local = Mode != RouteMode::Relay && Mode != RouteMode::Proxy;
        for (unsigned Mask = 0; Mask < 32; ++Mask)
        {
            const ViewerCandidates Choices{bool(Mask & 1), bool(Mask & 2), bool(Mask & 4),
                bool(Mask & 8), bool(Mask & 16)};
            const auto Selected = SelectViewerPath(Mode, Choices);
            const bool Seen = Local && Choices.MatchingBeacon;
            const bool AllowAccountHub = Mode != RouteMode::Lan && Choices.OnlineAccount;
            if ((Selected == ViewerPath::PairedLan) != (Seen && Choices.Paired) ||
                (Selected == ViewerPath::AccountLan) != (Seen && !Choices.Paired && Choices.MatchingAccountTag) ||
                (Selected == ViewerPath::TrustedLan) != (Seen && !Choices.Paired &&
                    !Choices.MatchingAccountTag && Choices.TrustedLanDirect && !Choices.OnlineAccount) ||
                (Selected == ViewerPath::AccountHub) != (AllowAccountHub &&
                    (!Seen || (!Choices.Paired && !Choices.MatchingAccountTag))) ||
                (Selected == ViewerPath::Stored && !Choices.Paired) ||
                (Selected == ViewerPath::Unavailable && (AllowAccountHub || Choices.Paired)))
            {
                throw std::runtime_error("incorrect route for LAN discovery and account overlap");
            }
        }
    }
    std::cout << "192 viewer path combinations passed\n";
}

void VerifyReceiverPreference()
{
    constexpr std::string_view Adapter = "{00000000-0000-0000-0000-000000000001}";
    constexpr std::string_view Other = "{00000000-0000-0000-0000-000000000002}";
    const auto Identify = [=](unsigned Index) { return Index == 7 ? Adapter : Other; };
    const auto Previous = *IPv4::Parse("192.168.20.12");
    const auto Current = *IPv4::Parse("192.168.20.13");
    const auto Legacy = ReceiverInterfacePreference::Decode(Previous.Str());
    const ReceiverInterfacePreference Saved{std::string(Adapter), Previous};
    const auto Restored = ReceiverInterfacePreference::Decode(Saved.Encode());
    const std::array Interfaces{Interface{Previous, 24, 12, "Other"}, Interface{Current, 24, 7, "Selected"},
        Interface{Previous, 24, 7, "Selected"}};
    const std::span Available(Interfaces);
    if (!Legacy || !Restored || ReceiverInterfacePreference::Decode("") ||
        ReceiverInterfacePreference::Decode("stopped") || ReceiverInterfacePreference::Stopped != "stopped" ||
        Legacy->Find(Available, Identify) != &Interfaces[0] ||
        Restored->Find(Available.first(1), Identify) ||
        Restored->Find(Available.first(2), Identify) != &Interfaces[1] ||
        Restored->Find(Available, Identify) != &Interfaces[2])
    {
        throw std::runtime_error("receiver interface restore did not preserve the saved adapter selection");
    }
}

template <class Check>
void WaitFor(Check Condition, DesktopService& Host, DesktopService& Viewer, std::string_view Label,
    int Seconds = 8)
{
    const auto Until = Clock::now() + std::chrono::seconds(Seconds);
    while (Clock::now() < Until)
    {
        if (Condition(Host.Snapshot(), Viewer.Snapshot()))
            return;
        std::this_thread::sleep_for(20ms);
    }
    throw std::runtime_error(
        std::string(Label) + " | host=" + Host.Snapshot().Status + " | viewer=" + Viewer.Snapshot().Status);
}

/** @brief 只提供内存合成规格，依次覆盖有效、空、无展示项、错误类型、损坏 JSON 和非法 UTF-8。 */
struct HardwareFixture
{
    static constexpr std::array<std::string_view, 6> Samples{
        R"({"os":"测试系统","cpu":"C","gpu":"G","ram":"8 GB","board":"B","nic":"N","uptime":"1 小时"})",
        "", R"({"uptime":"1 小时"})", R"({"gpu":[]})", "{", "{\"os\":\"\xff\"}"};
    std::atomic_size_t Selected{0};
    std::atomic_uint Reads{0};

    auto Read()
        -> Bytes
    {
        ++Reads;
        return ToBytes(Samples.at(Selected.load()));
    }
};

[[nodiscard]] auto HardwareResult(std::future<DeviceHardwareResult> Pending, std::chrono::seconds Limit = 6s)
    -> DeviceHardwareResult
{
    if (Pending.wait_for(Limit) != std::future_status::ready)
    {
        throw std::runtime_error("hardware request did not complete within budget");
    }
    return Pending.get();
}

auto RequireHardwareFailure(const DeviceHardwareResult& Result)
    -> void
{
    if (!Result.Json.empty() || Result.Error.empty() || Result.VerifiedAddress)
    {
        throw std::runtime_error("unavailable hardware was returned as valid data");
    }
}

/** @brief 经真实配对回环验证查询不会启动远控，异常载荷与受限路由可恢复。 */
auto VerifyHardware(DesktopService& Host, DesktopService& Viewer, HardwareFixture& Fixture)
    -> void
{
    const auto Id = Host.Fingerprint();
    const auto Before = Viewer.Snapshot();
    const auto Target = std::ranges::find(Before.Peers, Id, &Peer::Fingerprint);
    if (Target == Before.Peers.end()) throw std::runtime_error("missing paired hardware fixture");
    RequireHardwareFailure(HardwareResult(Viewer.QueryDeviceHardware(Id, {}, true)));
    RequireHardwareFailure(HardwareResult(Viewer.QueryDeviceHardware(Viewer.Fingerprint())));
    RequireHardwareFailure(HardwareResult(Viewer.QueryDeviceHardware(Digest{})));
    InternetSettings RelayOnly;
    RelayOnly.RouteMode = RouteMode::Relay;
    Viewer.ConfigureInternet(RelayOnly);
    RequireHardwareFailure(HardwareResult(Viewer.QueryDeviceHardware(Id)));
    RequireHardwareFailure(HardwareResult(Viewer.QueryDeviceHardware(Id, Target->Address, true)));
    if (Fixture.Reads != 0)
    {
        throw std::runtime_error("hardware request escaped its route or trust policy");
    }
    Viewer.ConfigureInternet({});
    for (std::size_t Index = 1; Index < HardwareFixture::Samples.size(); ++Index)
    {
        Fixture.Selected = Index;
        RequireHardwareFailure(HardwareResult(Viewer.QueryDeviceHardware(Id)));
    }
    Fixture.Selected = 0;
    const auto Details = HardwareResult(Viewer.QueryDeviceHardware(Id, Target->Address, true));
    const auto After = Viewer.Snapshot();
    if (Details.Json != HardwareFixture::Samples.front() || !Details.Error.empty() ||
        Details.VerifiedAddress != Loopback.Address ||
        Fixture.Reads != HardwareFixture::Samples.size() || After.Status != Before.Status ||
        After.Session.Phase != Phase::Disconnected || Host.Snapshot().Confirmation)
    {
        throw std::runtime_error("paired hardware retry changed the session or returned incorrect data");
    }
}

auto VerifyWallpaper(DesktopService& Host, DesktopService& Viewer, wallpaper_fixture::Source& Source) -> void
{
    const auto Id = Host.Fingerprint();
    const auto Fetch = [&] { return Viewer.QueryDeviceWallpaper(Id).get().value_or(Bytes{}); };
    InternetSettings RelayOnly;
    RelayOnly.RouteMode = RouteMode::Relay;
    Viewer.ConfigureInternet(RelayOnly);
    if (!Fetch().empty() || Source.Reads != 0) throw std::runtime_error("wallpaper bypassed route policy");
    Viewer.ConfigureInternet({});
    const auto Before = Viewer.Snapshot();
    auto Specs = Viewer.QueryDeviceHardware(Id);
    const auto First = Fetch();
    if (First.size() <= MaxMessage || First.size() > PreviewSampler::DetailBytes || First.front() != 0xff ||
        First != Fetch() || HardwareResult(std::move(Specs)).Json.empty() || Source.Reads != 2 ||
        Host.Snapshot().Confirmation || Viewer.Snapshot().Status != Before.Status ||
        Viewer.Snapshot().Session.Phase != Phase::Disconnected)
        throw std::runtime_error("isolated wallpaper retrieval failed or interfered with other requests");
    PreviewSampler Check(WallpaperSize::Native);
    const auto Original = Check.LoadWallpaper(Source.Path.native());
    const auto Compact = PreviewSampler{}.LoadWallpaper(Source.Path.native());
    if (!Original || Original->Width != 1920 || Original->Height != 1080 || Original->JpegBytes != First ||
        !Compact || Compact->Width != 960 || Compact->Height != 540 || Compact->JpegBytes.size() > 40960)
        throw std::runtime_error("unexpected content or size of scaled remote wallpaper");
    const auto Tag = runtime::Sha256Concat({First});
    if (Viewer.QueryDeviceWallpaper(Id, {}, Tag).get() != Bytes{PreviewSampler::Unchanged})
        throw std::runtime_error("unchanged wallpaper transferred twice");
    std::cout << "Native wallpaper 1920x1080, JPEG " << First.size()
              << " bytes across multiple frames, cached response 1 byte, legacy 960x540 passed\n";
    wallpaper_fixture::WriteBitmap(Source.Path, 1280, 720, false);
    const auto Second = Viewer.QueryDeviceWallpaper(Id, {}, Tag).get().value_or(Bytes{});
    if (Second.empty() || Second == First || Second != Fetch()) throw std::runtime_error("wallpaper stayed stale");
    wallpaper_fixture::WriteBitmap(Source.Path, 1920, 1080, false, true);
    const auto Old = PreviewSampler{}.LoadWallpaper(Source.Path.native());
    const auto Previous = PreviewSampler(WallpaperSize::Detail).LoadWallpaper(Source.Path.native());
    const auto New = Check.LoadWallpaper(Source.Path.native());
    const auto Sharp = Fetch();
    if (!Old || !Previous || !New || New->Width != 1920 || New->Height != 1080 ||
        Sharp != New->JpegBytes || Sharp.size() > PreviewSampler::NativeBytes || Sharp.size() <= PreviewSampler::DetailBytes)
        throw std::runtime_error("textured wallpaper lost detail or exceeded its byte budget");
    std::cout << "Same textured image: original path " << Old->Width << 'x' << Old->Height << " ("
              << Old->JpegBytes.size() << " bytes), new TLS path " << New->Width << 'x' << New->Height
              << " (" << Sharp.size() << " bytes)\n";
    // 仅显式导出合成测试图，供 Windows 组件预览及同源比较。
    wchar_t Output[MAX_PATH]{};
    const auto Length = GetEnvironmentVariableW(L"LR_TEST_WALLPAPER_DIR", Output, MAX_PATH);
    if (Length && Length < MAX_PATH)
    {
        const auto Write = [&](const wchar_t* Name, const Bytes& Image)
        {
            std::ofstream File(std::filesystem::path(Output) / Name, std::ios::binary);
            File.exceptions(std::ios::failbit | std::ios::badbit);
            File.write(reinterpret_cast<const char*>(Image.data()), static_cast<std::streamsize>(Image.size()));
        };
        Write(L"fixture-a.jpg", First);
        Write(L"fixture-b.jpg", Second);
        Write(L"fixture-compact.jpg", Compact->JpegBytes);
        Write(L"texture-old.jpg", Old->JpegBytes);
        Write(L"texture-detail.jpg", Previous->JpegBytes);
        Write(L"texture-native.jpg", Sharp);
        const auto Light = PreviewSampler::SolidWallpaper(RGB(251, 252, 253));
        if (!Light) throw std::runtime_error("light background fixture missing");
        Write(L"fixture-light.jpg", Light->JpegBytes);
        // 可选的同图回放。只读测试目录内明确准备的两份样本，不读取实际系统壁纸。
        for (const auto Png : {false, true})
        {
            const auto Sample = std::filesystem::path(Output) / (Png ? L"mountain-input.png" : L"mountain-input.jpg");
            if (!std::filesystem::is_regular_file(Sample)) continue;
            std::filesystem::copy_file(Sample, Source.Path, std::filesystem::copy_options::overwrite_existing);
            const auto Picture = Fetch();
            const auto Native = Check.LoadWallpaper(Source.Path.native());
            if (!Native || Picture != Native->JpegBytes || Picture.size() < 24 ||
                Picture[0] != (Png ? 137 : 255) || String(Picture).find("TEST-REMOVE-WALLPAPER-METADATA") != std::string::npos)
                throw std::runtime_error("failed to return safe native wallpaper through TLS");
            Write(Png ? L"mountain-received.png" : L"mountain-received.jpg", Picture);
            std::cout << "Native reference " << (Png ? "PNG " : "JPEG ") << Native->Width << 'x' << Native->Height
                      << ", received " << Picture.size() << " bytes\n";
        }
        wallpaper_fixture::WriteBitmap(Source.Path, 1920, 1080, false);
    }
    for (unsigned Index = 1; Index <= 6; ++Index)
    {
        Source.Invalid = Index;
        const auto Reply = Viewer.QueryDeviceWallpaper(Id).get();
        if (!Reply || !Reply->empty()) throw std::runtime_error("invalid preview accepted");
    }
    Source.Invalid = 0;
    for (const auto& Test : std::array<std::array<unsigned, 4>, 3>{{
             {3840, 2160, 3840, 2160}, {2560, 1080, 2560, 1080}, {1440, 2560, 1440, 2560}}})
    {
        wallpaper_fixture::WriteBitmap(Source.Path, Test[0], Test[1], false);
        const auto Image = Check.LoadWallpaper(Source.Path.native());
        if (!Image || Image->Width != Test[2] || Image->Height != Test[3] || Fetch() != Image->JpegBytes)
            throw std::runtime_error("detail cover did not preserve visible pixels");
        std::cout << "Native TLS wallpaper " << Image->Width << 'x' << Image->Height << " preserved\n";
    }
    std::ofstream(Source.Path, std::ios::binary | std::ios::trunc) << "invalid image";
    if (!Fetch().empty()) throw std::runtime_error("invalid wallpaper triggered a default image");
    wallpaper_fixture::WriteBitmap(Source.Path, 240, 360, true);
    const auto Portrait = Check.LoadWallpaper(Source.Path.native());
    if (!Portrait || Portrait->Width != 240 || Portrait->Height != 360 || Fetch() != Portrait->JpegBytes ||
        Check.LoadWallpaper(L"\\\\example.invalid\\share\\missing.jpg"))
        throw std::runtime_error("portrait wallpaper or local-only policy failed");
    std::cout << "Wallpaper-only TLS, 4K, ultrawide, portrait, refresh, 6 invalid replies, "
                 "hardware coexistence and forced-route blocking passed\n";
}

/** @brief 回放旧版壁纸请求与损坏回复，不依赖待测接收端对消息的构造。 */
auto VerifyWallpaperProtocol(const std::filesystem::path& Directory) -> void
{
    asio::io_context Io;
    Tcp::acceptor Listener(Io, {asio::ip::address_v4::loopback(), 0}, false);
    const auto Host = CreateIdentity("Isolated wallpaper peer");
    TlsContext Tls(Host, true);
    DesktopOptions Options;
    Options.TestInterface = Loopback;
    Options.TestPattern = true;
    Options.Control = Listener.local_endpoint().port();
    Options.MachineIdentity = CreateIdentity("Viewer");
    Options.MachinePeers = {{Host.Fingerprint, "Peer", {Loopback.Address, Options.Control}}};
    DesktopService Viewer(Directory, "Viewer", Options);
    const auto Frame = PreviewSampler::SolidWallpaper(RGB(28, 172, 224));
    if (!Frame) throw std::runtime_error("could not produce compact wallpaper");
    for (unsigned Case = 0; Case < 5; ++Case)
    {
        const auto Serve = [&]() -> asio::awaitable<void>
        {
            for (unsigned Pass = 0; Pass < (Case == 0 ? 3u : 1u); ++Pass)
            {
                auto Wire = std::make_shared<ControlChannel>(Io.get_executor(), Tls, true);
                co_await Listener.async_accept(Wire->Socket(), asio::use_awaitable);
                co_await Wire->Handshake([&](const Digest& Peer) { return Peer == Viewer.Fingerprint(); }, 2s);
                const auto Request = co_await Wire->Read(2s);
                const auto Expected = Pass == 0 ? Bytes{1, 3} : Pass == 1 ? Bytes{1, 2} : Bytes{1};
                if (Request.Kind != Kind::PreviewSnapshotReq || Request.Body != Expected)
                    throw std::runtime_error("unexpected preview request, missing wallpaper-only parameter");
                if (Case == 0 && Pass == 2)
                    co_await Wire->Write(Kind::PreviewSnapshotData, EncodePreviewFrame(*Frame), 2s);
                else if (Case < 2)
                {
                    const auto Reason = Case == 0 ? Rejection::Protocol : Rejection::Untrusted;
                    co_await Wire->Write(Kind::Reject, Bytes{static_cast<std::uint8_t>(Reason)}, 2s);
                }
                else if (Case == 2)
                    co_await Wire->Write(Kind::PreviewSnapshotData, Bytes{255, 255, 255, 255, 0}, 2s);
                else if (Case == 3)
                    co_await Wire->Write(Kind::PreviewSnapshotData, Bytes{1}, 2s);
                else
                {
                    Bytes Part(PreviewSampler::ChunkBytes + 4);
                    Part[2] = 0xa0;
                    Part[3] = 16;
                    co_await Wire->Write(Kind::PreviewSnapshotData, std::move(Part), 2s);
                    co_await Wire->Write(Kind::PreviewSnapshotData, Bytes(17), 2s);
                }
                Wire->Close();
            }
        };
        Io.restart();
        auto Server = asio::co_spawn(Io, Serve, asio::use_future);
        auto Response = Viewer.QueryDeviceWallpaper(Host.Fingerprint);
        Io.run_for(5s);
        if (Server.wait_for(0s) != std::future_status::ready) throw std::runtime_error("protocol fixture stuck");
        Server.get();
        if (Response.wait_for(2s) != std::future_status::ready ||
            Response.get() != (Case == 0 ? Frame->JpegBytes : Bytes{}))
            throw std::runtime_error("incorrect wallpaper fallback or malformed response accepted");
    }
    std::cout << "Legacy wallpaper fallback, access denial, invalid total, unexpected cache hit and bad final chunk passed\n";
}

/** @brief 只在来访端记住主机不能获得授权，同网免配对也不能获取规格和壁纸。 */
auto VerifyHardwareTrust(DesktopService& Host, const std::filesystem::path& Directory,
    DesktopOptions Options, const HardwareFixture& Fixture)
    -> void
{
    const auto Id = Host.Fingerprint();
    auto Wrong = Id;
    Wrong.front() ^= 0xff;
    const Address Target{Loopback.Address, Options.Control};
    Options.MachineIdentity = CreateIdentity("Isolated visitor");
    Options.MachinePeers = {{Wrong, "Wrong identity", Target}, {Id, "Unpaired host", Target}};
    DesktopService Visitor(Directory, "Loopback visitor", std::move(Options));
    Host.SetTrustedLanDirect(true);
    WaitFor([](const auto& State, const auto&) { return State.TrustedLanDirectEnabled; }, Host, Visitor,
        "loopback direct permission did not become active");
    const auto Before = Fixture.Reads.load();
    const auto Mismatch = HardwareResult(Visitor.QueryDeviceHardware(Wrong));
    RequireHardwareFailure(Mismatch);
    RequireHardwareFailure(HardwareResult(Visitor.QueryDeviceHardware(Id)));
    if (!Visitor.QueryDeviceWallpaper(Wrong).get().value_or(Bytes{}).empty() ||
        !Visitor.QueryDeviceWallpaper(Id).get().value_or(Bytes{}).empty())
        throw std::runtime_error("unpaired or mismatched identity received wallpaper");
    if (Mismatch.Error.find("证书") == std::string::npos || Fixture.Reads != Before)
    {
        throw std::runtime_error("host details collected without mutually verified authorization");
    }
    Host.SetTrustedLanDirect(false);
}

auto VerifyAccountWallpaper(DesktopService& Host, const std::filesystem::path& Directory,
    DesktopOptions Options, wallpaper_fixture::Source& Source) -> void
{
    DesktopService AccountViewer(Directory, "Local account viewer", Options);
    const Address Hint{Loopback.Address, Options.Control};
    const auto Fetch = [&] { return AccountViewer.QueryDeviceWallpaper(Host.Fingerprint(), Hint).get().value_or(Bytes{}); };
    Digest Secret{};
    Secret.front() = 1;
    const auto Before = Source.Reads.load();
    if (!Host.SetAccountLanCredentials("fixture", Secret).get() ||
        !AccountViewer.SetAccountLanCredentials("fixture", Digest{}).get() || !Fetch().empty() ||
        Source.Reads != Before || !AccountViewer.SetAccountLanCredentials("fixture", Secret).get() ||
        Fetch().empty() || Source.Reads != Before + 1 || Host.Snapshot().Confirmation ||
        !AccountViewer.Snapshot().Peers.empty() || !Host.SetAccountLanCredentials({}, {}).get() ||
        !Fetch().empty() || Source.Reads != Before + 1)
        throw std::runtime_error("wallpaper did not follow verified account authorization");
    std::cout << "Verified same-account LAN wallpaper, wrong account and logout passed\n";
}

/** @brief 用不回应握手的回环端口验证超时、取消、配对撤销和服务关闭均能终止等待。 */
auto VerifyHardwareCancellation(const std::filesystem::path& Directory, const Digest& Id)
    -> void
{
    asio::io_context Io;
    Tcp::acceptor Listener(Io, {asio::ip::address_v4::loopback(), 0}, false);
    DesktopOptions Options;
    Options.Control = Listener.local_endpoint().port();
    Options.TestInterface = Loopback;
    Options.TestPattern = true;
    Options.MachineIdentity = CreateIdentity("Isolated viewer");
    Options.MachinePeers = {{Id, "Silent host", {Loopback.Address, Options.Control}}};
    std::future<DeviceHardwareResult> Pending;
    Tcp::socket First(Io), Second(Io), Third(Io), Fourth(Io);
    {
        DesktopService Viewer(Directory, "Isolated viewer", Options);
        const auto Start = [&](Tcp::socket& Socket)
        {
            Io.restart();
            Listener.async_accept(Socket, [](boost::system::error_code) {});
            Pending = Viewer.QueryDeviceHardware(Id);
            Io.run_for(2s);
            if (!Socket.is_open() || Pending.wait_for(0s) == std::future_status::ready)
            {
                throw std::runtime_error("silent hardware fixture did not start a handshake");
            }
        };
        Start(First);
        Tcp::socket Wall(Io);
        Io.restart();
        Listener.async_accept(Wall, [](boost::system::error_code) {});
        auto Wallpaper = Viewer.QueryDeviceWallpaper(Id);
        Io.run_for(2s);
        if (!Wall.is_open() || Wallpaper.wait_for(0s) == std::future_status::ready)
            throw std::runtime_error("silent wallpaper query did not begin");
        Viewer.CancelDeviceWallpaper();
        if (Wallpaper.wait_for(2s) != std::future_status::ready || Wallpaper.get() ||
            Pending.wait_for(0s) == std::future_status::ready)
            throw std::runtime_error("cancel wallpaper affected another request");
        Viewer.CancelDeviceHardware();
        RequireHardwareFailure(HardwareResult(std::move(Pending), 2s));
        Start(Second);
        Viewer.RefreshMachinePeers({});
        RequireHardwareFailure(HardwareResult(std::move(Pending), 2s));
        Viewer.RefreshMachinePeers(Options.MachinePeers);
        Start(Third);
        RequireHardwareFailure(HardwareResult(std::move(Pending)));
        Start(Fourth);
    }
    RequireHardwareFailure(HardwareResult(std::move(Pending), 2s));
}

/** @brief 用不响应握手的本地端点卡住自动登录，在切换网络后确认旧请求无法锁死退出按钮。 */
auto VerifyInterruptedLogin(const std::filesystem::path& Directory, const Digest& Pin)
    -> void
{
    asio::io_context Io;
    Tcp::acceptor Listener(Io, {asio::ip::address_v4::loopback(), 0}, false);
    Tcp::socket Silent(Io);
    Listener.async_accept(Silent, [](boost::system::error_code) {});
    DesktopOptions Options;
    Options.TestPattern = true;
    Options.TestInternet = true;
    Options.TestInterface = Loopback;
    Options.Internet.Enabled = Options.Internet.UseHub = true;
    Options.Internet.HubAddress = Loopback.Address;
    Options.Internet.HubPort = Listener.local_endpoint().port();
    Options.Internet.HubCertificate = Pin;
    std::filesystem::create_directory(Directory);
    SaveUserSettings(Directory / L"account-lan.bin", ToBytes("LRLANACCT1 fixture-name " + Hex(Pin)));
    SaveUserSettings(Directory / L"account.bin", ToBytes("LRACCOUNT1 127.0.0.1 " +
        std::to_string(Options.Internet.HubPort) + " " + Hex(Pin) + " fixture-name " + Hex(Pin)));
    DesktopService Client(Directory, "Pending account fixture", Options);
    Io.run_for(2s);
    const auto Waiting = Client.Snapshot().Account;
    if (!Silent.is_open() || !Waiting.Busy || !Waiting.LanTag)
    {
        throw std::runtime_error("offline account fixture did not start refresh");
    }
    InternetSettings Lan;
    Lan.RouteMode = RouteMode::Lan;
    Client.ConfigureInternet(Lan);
    WaitFor([](const auto& View, const auto&)
        { return !View.Account.Busy && View.Account.User == "fixture-name" && View.Account.LanTag; },
        Client, Client, "route change left stale sign-in busy", 2);
    Client.LogoutAccount();
    WaitFor([](const auto& View, const auto&)
        { return !View.Account.Busy && View.Account.User.empty() && !View.Account.LanTag; },
        Client, Client, "logout failed after interrupted automatic sign-in", 2);
}

/** @brief 只锁定隔离目录中的原件，允许读取但禁止原子替换。 */
[[nodiscard]] auto LockFixture(const std::filesystem::path& File)
    -> std::unique_ptr<void, decltype(&CloseHandle)>
{
    const auto Raw = CreateFileW(File.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (Raw == INVALID_HANDLE_VALUE)
    {
        throw std::runtime_error("could not lock the isolated receiver record");
    }
    return {Raw, CloseHandle};
}

/** @brief 接收服务写入回执必须与落盘结果一致，拒绝、原件被锁和重启均不增加权限。 */
auto VerifyReceiverChanges(const std::filesystem::path& Directory, const Digest& Id)
    -> void
{
    DesktopOptions Options;
    Options.TestInterface = Loopback;
    Options.TestPattern = true;
    Options.ManagedReceiver = true;
    const Peer Entry{Id, "Isolated peer", {Loopback.Address, Options.Control}, true};
    Digest Secret{};
    Secret.front() = 0x5a;
    {
        // 用已完成的回执验证服务线程拒绝等待，即使错误放行也不会阻塞该线程。
        std::atomic<DesktopService*> Probe{nullptr};
        std::atomic_bool RefusedWorkerWait{false};
        Options.StateChanged = [&]
        {
            if (const auto* Service = Probe.exchange(nullptr))
            {
                std::promise<bool> Ready;
                Ready.set_value(true);
                RefusedWorkerWait = !Service->AwaitReceiverChange(Ready.get_future());
            }
        };
        DesktopService Receiver(Directory, "Receiver fixture", Options);
        Options.StateChanged = {};
        Probe = &Receiver;
        auto Self = Entry;
        Self.Fingerprint = Receiver.Fingerprint();
        if (Receiver.AwaitReceiverChange(Receiver.RememberMachinePeer(Self)) ||
            !Receiver.AwaitReceiverChange(Receiver.RememberMachinePeer(Entry)) || !RefusedWorkerWait)
        {
            throw std::runtime_error("receiver pairing acknowledgement was incorrect");
        }
        auto Changed = Entry;
        Changed.Name = "Replacement";
        const auto Lock = LockFixture(Directory / L"trust.bin");
        if (Receiver.AwaitReceiverChange(Receiver.RememberMachinePeer(Changed)) ||
            Receiver.AwaitReceiverChange(Receiver.SetDirect(Id, true)) ||
            Receiver.AwaitReceiverChange(Receiver.Revoke(Id)))
        {
            throw std::runtime_error("locked trust record was acknowledged as saved");
        }
        const auto State = Receiver.Snapshot();
        if (State.Peers.size() != 1 || State.Peers.front().Name != Entry.Name || State.Peers.front().Direct)
        {
            throw std::runtime_error("unsaved trust changes altered the receiver snapshot");
        }
    }
    {
        DesktopService Receiver(Directory, "Receiver fixture", Options);
        const auto State = Receiver.Snapshot();
        if (State.Peers.size() != 1 || State.Peers.front().Fingerprint != Id ||
            State.Peers.front().Name != Entry.Name || State.Peers.front().Direct ||
            !Receiver.AwaitReceiverChange(Receiver.SetDirect(Id, true)) ||
            !Receiver.AwaitReceiverChange(Receiver.SetAccountLanCredentials("fixture-one", Secret)))
        {
            throw std::runtime_error("receiver changes did not recover after releasing the lock");
        }
        {
            const auto Lock = LockFixture(Directory / L"account-lan.bin");
            if (Receiver.AwaitReceiverChange(Receiver.SetAccountLanCredentials("fixture-two", Secret)) ||
                Receiver.AccountLanCredentials().second)
            {
                throw std::runtime_error("failed account synchronization retained authorization");
            }
        }
        if (!Receiver.AwaitReceiverChange(Receiver.SetAccountLanCredentials("fixture-two", Secret)))
        {
            throw std::runtime_error("retry after failed account synchronization did not commit");
        }
    }
    {
        DesktopService Receiver(Directory, "Receiver fixture", Options);
        const auto State = Receiver.Snapshot();
        if (State.Peers.size() != 1 || !State.Peers.front().Direct ||
            State.Account.User != "fixture-two" || Receiver.AccountLanCredentials().second != Secret)
        {
            throw std::runtime_error("acknowledged trust or account update did not survive restart");
        }
        const auto Marker = Directory / L"account-lan-signed-out.bin";
        if (!std::filesystem::create_directory(Marker) ||
            Receiver.AwaitReceiverChange(Receiver.SetAccountLanCredentials({}, std::nullopt)) ||
            Receiver.AccountLanCredentials().second || !std::filesystem::remove(Marker))
        {
            throw std::runtime_error("failed account clear was acknowledged or kept in memory");
        }
        if (!Receiver.AwaitReceiverChange(Receiver.SetAccountLanCredentials({}, std::nullopt)) ||
            !Receiver.AwaitReceiverChange(Receiver.Revoke(Id)) ||
            Receiver.AwaitReceiverChange(Receiver.Revoke(Id)))
        {
            throw std::runtime_error("receiver clear or revoke returned an incorrect acknowledgement");
        }
    }
    DesktopService Restored(Directory, "Receiver fixture", Options);
    std::promise<bool> Late;
    const auto Started = Clock::now();
    if (Restored.AwaitReceiverChange(Late.get_future()) || Clock::now() - Started > 2s ||
        Restored.AwaitReceiverChange({}))
    {
        throw std::runtime_error("late or invalid receiver acknowledgement was accepted");
    }
    Late.set_value(true);
    if (!Restored.Snapshot().Peers.empty() || Restored.AccountLanCredentials().second)
    {
        throw std::runtime_error("an acknowledged receiver revocation was lost at restart");
    }
}

#include "TailnetListen.hpp"

int main()
try
{
    VerifyLanRoute();
    VerifyReceiverPreference();
    const auto Path = std::filesystem::temp_directory_path() /
        ("LanRemote-runtime-" + std::to_string(std::random_device{}()));
    if (!std::filesystem::create_directory(Path))
        throw std::runtime_error("test profile already exists");

    struct Cleanup
    {
        std::filesystem::path Path;

        ~Cleanup()
        {
            std::error_code Error;
            std::filesystem::remove_all(Path, Error);
        }
    } Cleanup{Path};

    Digest Certificate{};
    Certificate[0] = 0x42;
    const InternetSettings Saved{true, *IPv4::Parse("1.0.0.1"), *IPv4::Parse("8.8.4.4"), 3478, 5349,
        "local fixture", "never-log-this-test-password", Certificate};
    const auto SettingsFile = Path / "internet.bin";
    SaveInternet(SettingsFile, Saved);
    const auto Settings = LoadInternet(SettingsFile);
    std::ifstream Encrypted(SettingsFile, std::ios::binary);
    const std::string Content(std::istreambuf_iterator<char>(Encrypted), {});
    if (!Settings.Enabled || Settings.Address != Saved.Address || Settings.Relay != Saved.Relay ||
        Settings.User != Saved.User || Settings.Password != Saved.Password ||
        Settings.RelayCertificate != Certificate || Content.empty() ||
        Content.find(Saved.Password) != Content.npos ||
        !TurnUri(Settings, 50000).starts_with("turn://local%20fixture:"))
    {
        throw std::runtime_error("TURN settings encryption or restoration failed");
    }

    const auto [TestControl, TestPair] = []
    {
        asio::io_context Context;
        const Tcp::endpoint Address(asio::ip::address_v4::loopback(), 0);
        Tcp::acceptor Control(Context, Address, false), Pairing(Context, Address, false);
        return std::pair{Control.local_endpoint().port(), Pairing.local_endpoint().port()};
    }();
    HardwareFixture Hardware;
    wallpaper_fixture::Source Wallpaper{Path / L"测试 壁纸.bmp", PreviewSampler(WallpaperSize::Native)};
    wallpaper_fixture::WriteBitmap(Wallpaper.Path, 1920, 1080, true);
    DesktopOptions Options{TestControl, TestPair, Loopback, true, {}, {}};
    Options.TestHostInfo = [&Hardware] { return Hardware.Read(); };
    Options.TestWallpaper = [&Wallpaper] { return Wallpaper.Read(); };
    DesktopService Viewer(Path / "viewer", "Loopback viewer", Options);
    const auto ViewerId = Viewer.Fingerprint();
    Digest HostId{};
    {
        DesktopService Host(Path / "host", "Loopback host", Options);
        HostId = Host.Fingerprint();
        Host.Listen(Loopback);
        WaitFor([](auto HostState, auto) { return HostState.LanListening; }, Host, Viewer,
            "loopback listener did not open");
        Host.StartPairing(1s);
        WaitFor([](auto HostState, auto) { return HostState.Pairing.has_value(); }, Host, Viewer,
            "pair entry did not open");
        const auto Expired = *Host.Snapshot().Pairing;
        WaitFor([](auto HostState, auto) { return !HostState.Pairing; }, Host, Viewer,
            "pair entry did not expire");
        Viewer.Pair(Expired);
        WaitFor(
            [](auto, auto ViewerState)
            {
                return ViewerState.Peers.empty() &&
                    ViewerState.Status == "pairing code passed its advertised deadline";
            },
            Host, Viewer, "expired pairing code was accepted");

        Host.StartPairing(10s);
        WaitFor([](auto HostState, auto) { return HostState.Pairing.has_value(); }, Host, Viewer,
            "pair entry did not reopen");
        const auto Code = *Host.Snapshot().Pairing;
        auto Wrong = Code;
        Wrong.Fingerprint[0] ^= 0xff;
        Viewer.Pair(Wrong);
        WaitFor([](auto, auto ViewerState)
            { return ViewerState.Status.find("certificate") != std::string::npos; }, Host, Viewer,
            "wrong certificate was accepted");

        Viewer.Pair(Code);
        WaitFor(
            [](auto HostState, auto ViewerState)
            {
                return HostState.Confirmation && HostState.Confirmation->Pairing &&
                    ViewerState.Status == "waiting for local confirmation: Loopback host";
            },
            Host, Viewer, "verified host name and local confirmation did not appear");
        Host.Confirm(Host.Snapshot().Confirmation->Id, true);
        WaitFor([](auto HostState, auto ViewerState)
            { return HostState.Peers.size() == 1 && ViewerState.Peers.size() == 1; }, Host, Viewer,
            "pairing was not persisted");
        VerifyHardware(Host, Viewer, Hardware);
        VerifyWallpaper(Host, Viewer, Wallpaper);
        const auto Reads = Wallpaper.Reads.load();
        VerifyHardwareTrust(Host, Path / "visitor", Options, Hardware);
        if (Wallpaper.Reads != Reads) throw std::runtime_error("unauthorized read touched wallpaper");
        VerifyAccountWallpaper(Host, Path / "account-viewer", Options, Wallpaper);
        Viewer.Pair(Code);
        WaitFor([](auto, auto ViewerState) { return ViewerState.Status == "pairing code already used"; },
            Host, Viewer, "pairing code replay succeeded");
        Host.SetDirect(ViewerId, true);
        WaitFor([](auto HostState, auto) { return HostState.Peers.front().Direct; }, Host, Viewer,
            "direct authorization was not persisted");
    }
    VerifyHardwareCancellation(Path / "silent", HostId);
    VerifyWallpaperProtocol(Path / "wallpaper-protocol");
    VerifyReceiverChanges(Path / "receiver-commit", ViewerId);
    VerifyInterruptedLogin(Path / "account-refresh", Certificate);
    tailnet_fixture::Verify(Path / "tailnet-listen");
    if (!std::filesystem::create_directory(Path / "file-session"))
        throw std::runtime_error("file session fixture directory already exists");
    filesession_fixture::Verify(Path / "file-session");
    DesktopService Restored(Path / "host", "Loopback host after restart", Options);
    if (Restored.Fingerprint() != HostId || Restored.Snapshot().Peers.size() != 1 ||
        !Restored.Snapshot().Peers.front().Direct)
    {
        throw std::runtime_error("trust record did not survive restart");
    }
    std::cout
        << "LAN route policy, pairing, hardware trust, timeout, cancellation, replay, receiver writes, interrupted login and DPAPI restart passed\n";
    return 0;
}
catch (const std::exception& Error)
{
    std::cerr << Error.what() << '\n';
    return 1;
}
