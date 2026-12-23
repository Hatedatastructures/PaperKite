#include <platform/windows/Runtime.hpp>
#include <platform/windows/Credentials.hpp>
#include <platform/windows/detail/PreviewSnapshot.hpp>
#include "PortMapping.hpp"

#include <boost/asio.hpp>
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <thread>

namespace
{
    using namespace lr;
    using namespace lr::windows;
    using namespace std::chrono_literals;

    const Interface Loopback{{0x7f000001}, 32, 0, "Isolated loopback"};

    template <class Predicate>
    void Until(Predicate Check, std::string_view Label, std::chrono::seconds Limit = 12s)
    {
        const auto End = Clock::now() + Limit;
        while (Clock::now() < End)
        {
            if (Check())
                return;
            std::this_thread::sleep_for(20ms);
        }
        throw std::runtime_error(std::string(Label));
    }

    std::uint16_t FreePort()
    {
        asio::io_context Io;
        Tcp::acceptor Bound(Io, {asio::ip::address_v4::loopback(), 0});
        return Bound.local_endpoint().port();
    }

    struct Clipboard
    {
        std::mutex Mutex;
        Bytes Value;

        void Set(std::string_view Text)
        {
            std::scoped_lock Lock(Mutex);
            Value = ToBytes(Text);
        }

        std::string Get()
        {
            std::scoped_lock Lock(Mutex);
            return String(Value);
        }

        void Attach(DesktopOptions& Options)
        {
            Options.TestReadClipboard = [this]
            {
                std::scoped_lock Lock(Mutex);
                return ClipboardContent{Value.empty() ? ClipboardResult::Empty : ClipboardResult::Success,
                    Value};
            };
            Options.TestWriteClipboard = [this](std::span<const std::uint8_t> Text)
            {
                std::scoped_lock Lock(Mutex);
                Value.assign(Text.begin(), Text.end());
                return ClipboardResult::Success;
            };
        }
    };

    bool Streaming(const DesktopState& View)
    {
        return View.Session.Phase == Phase::Streaming && View.Session.Video.Frames > 0;
    }

    bool Online(DesktopService& Service, Digest Peer)
    {
        const auto State = Service.Snapshot().Account;
        const auto Device = std::ranges::find(State.Devices, Peer, &AccountDevice::Fingerprint);
        return Device != State.Devices.end() && Device->Online;
    }

    void Approve(DesktopService& Host, bool ExpectedAssistance, bool Allow)
    {
        Until([&] { return Host.Snapshot().Confirmation.has_value(); }, "local approval was not requested");
        const auto Request = Host.Snapshot().Confirmation;
        if (!Request || (Request->Origin == ConnectionOrigin::Assistance) != ExpectedAssistance)
            throw std::runtime_error("unexpected approval kind");
        Host.Confirm(Request->Id, Allow);
    }

    void PassFile(DesktopService& Sender, DesktopService& Receiver, const std::filesystem::path& Target)
    {
        Until([&] { return Receiver.Snapshot().Session.File.Phase == FilePhase::Incoming; },
            "file offer was not received");
        const auto Current = Receiver.Snapshot().Session;
        Receiver.ApproveFile(Target, Current.Generation, Current.File.Id);
        Until(
            [&]
            {
                return Sender.Snapshot().Session.File.Phase == FilePhase::Complete &&
                    Receiver.Snapshot().Session.File.Phase == FilePhase::Complete;
            },
            "file copy did not finish");
    }

    std::string ReadFile(const std::filesystem::path& Path)
    {
        std::ifstream File(Path, std::ios::binary);
        return {std::istreambuf_iterator<char>(File), {}};
    }

    auto LockAccountFile(const std::filesystem::path& Path, DWORD Share)
        -> std::unique_ptr<void, decltype(&CloseHandle)>
    {
        const auto Handle = CreateFileW(Path.c_str(), GENERIC_READ, Share, nullptr,
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (Handle == INVALID_HANDLE_VALUE)
        {
            throw std::runtime_error("could not lock the saved account fixture");
        }
        return {Handle, CloseHandle};
    }

    void VerifyPcp(unsigned Port)
    {
        asio::io_context Io;
        auto Lease = std::make_shared<PortLease>(Io.get_executor(), Loopback.Address,
            Address{Loopback.Address, static_cast<std::uint16_t>(Port)}, 45917);
        auto Result = asio::co_spawn(Io, Lease->Start(), asio::use_future);
        Io.run_one();
        while (Result.wait_for(0s) != std::future_status::ready)
            Io.run_one();
        const auto Address = Result.get();
        Lease->Close();
        Io.run();
        if (!Address || Address->Ip != *IPv4::Parse("45.70.10.25") || Address->Port != 52418)
            throw std::runtime_error("PCP mapping output does not match fixture");
    }

    // 同样的分流配置还要保留同网配对和直连，不能仅凭代理隧道成功判断分流已生效。
    void VerifySplitLan(const std::filesystem::path& Root, DesktopOptions Options, unsigned Socks)
    {
        Options.TestInternet = false;
        Options.RequireLocalConsent = true;
        DesktopService Host(Root / "local-host", "Local host", Options);
        Options.Internet.Proxy = {ProxyType::Socks5, "127.0.0.1", Socks, "path-user", "path-secret"};
        DesktopService Viewer(Root / "local-viewer", "Local viewer", Options);
        Host.Listen(Loopback);
        Until([&] { return Host.Snapshot().LanListening; }, "split proxy lost local reception");
        Host.StartPairing(15s);
        Until([&] { return Host.Snapshot().Pairing.has_value(); }, "split proxy lost local pairing");
        Viewer.Pair(*Host.Snapshot().Pairing);
        Approve(Host, false, true);
        Until([&] { return Viewer.Snapshot().Peers.size() == 1; }, "local pairing did not complete");
        const auto Image = Viewer.QueryDeviceWallpaper(Host.Fingerprint()).get();
        if (!Image || Image->empty() || Host.Snapshot().Confirmation)
            throw std::runtime_error("local wallpaper unavailable through split profile");
        Viewer.ConnectFiles(Host.Fingerprint());
        Approve(Host, false, true);
        Until([&] { return Viewer.Snapshot().Session.File.Available; }, "local file channel unavailable");
        const auto Info = Viewer.Snapshot().Session;
        if (Info.Proxied || Info.SignalingViaHub || Info.Route != MediaRoute::Lan ||
            Info.Tool != SessionTool::Files || Info.FilePeer != Host.Fingerprint())
            throw std::runtime_error("local peer took the proxy path");
        const auto Source = Root / "local-source.bin";
        const auto Destination = Root / "local-received.bin";
        const std::string Value(8192, 'S');
        std::ofstream(Source, std::ios::binary) << Value;
        Viewer.OfferFile(Source, Info.Generation);
        PassFile(Viewer, Host, Destination);
        if (ReadFile(Destination) != Value)
            throw std::runtime_error("local file mismatch");
        Viewer.Disconnect();
        Until([&] { return Host.Snapshot().Session.Phase == Phase::Disconnected; },
            "file session did not stop");
        std::cout << "PASS split proxy kept local pairing and standalone file transfer direct" << std::endl;
    }

    void Verify(const std::filesystem::path& Root, unsigned HubPort, Digest Pin, Digest Invite, unsigned Http,
        unsigned Socks, unsigned Pcp, bool GuestOnly, bool Split)
    {
        if (Pcp)
        {
            VerifyPcp(Pcp);
            std::cout << "PASS PCP request, validated mapped address, release" << std::endl;
        }
        DesktopOptions Options;
        Options.Control = FreePort();
        Options.Pair = FreePort();
        Options.TestInterface = Loopback;
        Options.TestPattern = true;
        const auto Solid = PreviewSampler::SolidWallpaper(RGB(217, 126, 86));
        if (!Solid) throw std::runtime_error("test wallpaper could not be encoded");
        Options.TestWallpaper = [&Solid] { return EncodePreviewFrame(*Solid); };
        Options.TestInternet = true;
        Options.FileTransfer = true;
        Options.Internet.Enabled = Options.Internet.UseHub = true;
        Options.Internet.HubAddress = Loopback.Address;
        Options.Internet.HubPort = HubPort;
        Options.Internet.HubCertificate = Pin;
        Options.Internet.RouteMode = Split ? RouteMode::SplitProxy : RouteMode::Proxy;
        std::cout << "Testing " << RouteModeName(Options.Internet.RouteMode) << std::endl;
        Options.Internet.Proxy = {ProxyType::HttpConnect, "127.0.0.1", Http, "path-user", "path-secret"};
        if (Split)
        {
            VerifySplitLan(Root, Options, Socks);
            Options.Control = FreePort();
            Options.Pair = FreePort();
        }
        std::atomic_uint InputCount = 0;
        // 同一办公画面走 TURN/TLS。由测试代理在主控一侧计量实际双向隧道负载。
        std::atomic_uint Scene = 0;
        Options.TestPixels = [&](std::uint64_t Frame, unsigned W, unsigned H, std::span<std::uint32_t> Image)
        {
            const auto Mode = Scene.load();
            std::fill(Image.begin(), Image.end(), 0xfff1f5f9u);
            for (unsigned Y = 28; Y + 30 < H; Y += 18)
                for (unsigned X = 20; X + 32 < W; X += 26)
                    std::fill_n(Image.begin() + Y * W + X, 17, 0xff21304bu);
            if (Mode == 1 && W > 180 && H > 160 && Frame / 6 % 2)
                for (unsigned Y = 110; Y < 134; ++Y)
                    std::fill_n(Image.begin() + Y * W + 140, 3, 0xff010203u);
            if (Mode == 2)
                for (unsigned Y = 0; Y < H; ++Y)
                    std::fill_n(Image.begin() + Y * W, W,
                        0xff000000u | ((static_cast<unsigned>(Frame * 5 + Y) & 255u) * 65793u));
        };
        Options.TestInput = [&](Input Input)
        {
            if (Input.Kind == InputKind::Move)
                ++InputCount;
        };
        Clipboard HostClipboard, ViewerClipboard;
        HostClipboard.Attach(Options);
        // 文件与剪贴板用可交互接收端，明确要求首次本地批准。
        Options.RequireLocalConsent = true;
        DesktopService Host(Root / "host", "Host test", Options);
        Options.RequireLocalConsent = false;
        Options.TestInput = {};
        Options.Internet.Proxy = {ProxyType::Socks5, "127.0.0.1", Socks, "path-user", "path-secret"};
        ViewerClipboard.Attach(Options);
        auto Viewer = std::make_unique<DesktopService>(Root / "viewer", "Viewer test", Options);
        Host.Listen(Loopback);
        Until([&] { return Host.Snapshot().Accepting; }, "host failed to receive");
        if (Host.Snapshot().LanListening != Split)
            throw std::runtime_error("LAN listener did not match the proxy policy");

        const auto Connect = [&](std::optional<Digest> Key = {})
        { Viewer->ConnectWorkspace(Host.Fingerprint(), Balanced, nullptr, Clock::now(), {}, Key); };
        const auto Ready = [&]
        {
            try
            {
                Until([&] { return Streaming(Viewer->Snapshot()) && Streaming(Host.Snapshot()); },
                    "no media after approval", 23s);
            }
            catch (...)
            {
                for (const auto& State : {Host.Snapshot(), Viewer->Snapshot()})
                {
                    std::cerr << "endpoint phase=" << static_cast<int>(State.Session.Phase)
                              << " pending=" << State.Confirmation.has_value()
                              << " frames=" << State.Session.Video.Frames
                              << " status=" << State.Status << '\n';
                }
                throw;
            }
            const auto Info = Viewer->Snapshot().Session;
            if (Info.Route != MediaRoute::Lan && (!Info.Traffic.OtherBytes || Info.Traffic.Lan))
                throw std::runtime_error("relay media does not appear in the non-LAN traffic bucket");
            for (const auto& End : {Info, Host.Snapshot().Session})
            {
                if (!End.Proxied || !End.SignalingViaHub || End.Route != MediaRoute::TurnTls ||
                    End.FastInputActive || End.TurnUdpPort != 0)
                    throw std::runtime_error("proxied session chose a path outside TURN TLS");
            }
            const auto Before = InputCount.load();
            Viewer->SendInputEvent({InputKind::Move, 1024, 2048}, Info.Generation);
            Until([&] { return InputCount > Before; }, "input did not reach isolated observer");
        };

        if (!GuestOnly)
        {
            constexpr auto User = "fixture-household";
            constexpr auto Password = "test-fixture-password-78";
            Host.LoginAccount(User, Password, Invite);
            Until([&] { return Host.Snapshot().Account.Online; },
                "host did not register and publish the account");
            Viewer->LoginAccount(User, Password);
            Until([&] { return Online(*Viewer, Host.Fingerprint()); },
                "viewer device directory did not populate");
            const auto Controller = Viewer->Fingerprint();
            Viewer.reset();
            const auto AccountPath = Root / "viewer" / "account.bin";
            const auto PreviousToken = LoadUserSettings(AccountPath);
            auto ReadBlocked = LockAccountFile(AccountPath, 0);
            Viewer = std::make_unique<DesktopService>(Root / "viewer", "Viewer test", Options);
            Until([&] { return Viewer->Snapshot().Account.Status.starts_with("cannot open credential file"); },
                "account restore did not report the temporary read failure");
            ReadBlocked.reset();
            auto ReplaceBlocked = LockAccountFile(AccountPath, FILE_SHARE_READ);
            Until([&] { return Online(*Viewer, Host.Fingerprint()); },
                "account did not retry restore while persistence was blocked", 18s);
            if (LoadUserSettings(AccountPath) != PreviousToken ||
                Viewer->Snapshot().Account.Status != "the latest account credentials could not be saved")
            {
                throw std::runtime_error("account rotation did not retain the new credentials in memory");
            }
            ReplaceBlocked.reset();
            Until([&] { return LoadUserSettings(AccountPath) != PreviousToken; },
                "rotated credentials were not retried independently");
            if (Viewer->Fingerprint() != Controller)
                throw std::runtime_error("restored device identity changed");
            Connect();
            Until([&] { return Host.Snapshot().Confirmation.has_value(); },
                "account request did not wait for local consent");
            const auto Approval = Host.Snapshot().Confirmation;
            if (!Approval || Approval->Origin != ConnectionOrigin::Account ||
                Approval->Peer.Fingerprint != Controller || Host.Snapshot().Session.File.Available)
                throw std::runtime_error("unexpected pre-consent account state");
            Host.Confirm(Approval->Id, true);
            Ready();
            if (Host.Snapshot().Confirmation)
                throw std::runtime_error("account connection asked twice for local confirmation");
            const auto Generation = Viewer->Snapshot().Session.Generation;
            QualityPolicy Metered;
            const VideoConfig Selected{960, 540, 30, 3000};
            Viewer->ChangeQuality(Selected, Generation, Metered);
            Until(
                [&]
                {
                    const auto State = Viewer->Snapshot();
                    return Streaming(State) && State.Session.Generation > Generation &&
                        State.Session.Video.Width == 960 && State.Session.DamageSupported &&
                        State.Session.TargetFps == 30 && State.Session.Requested.Kbps == 3000;
                },
                "authenticated media restart did not apply dimensions", 20s);
            const auto ActiveVideo = Viewer->Snapshot().Session;
            const auto EpochMs = []
            { return std::chrono::duration_cast<std::chrono::milliseconds>(
                  std::chrono::system_clock::now().time_since_epoch()).count(); };
            std::ofstream Meter(Root / "samples.txt");
            Meter.exceptions(std::ios::failbit | std::ios::badbit);
            for (unsigned Pass : {0u, 1u})
            {
                if (Pass)
                {
                    Metered.DataSaver = true;
                    Viewer->ChangeQuality(Selected, ActiveVideo.Generation, Metered);
                    Until([&] { return Host.Snapshot().Session.Video.DynamicSaver; }, "no dynamic refresh over TURN");
                }
                for (unsigned Mode : {0u, 1u, 2u})
                {
                    Scene = Mode;
                    std::this_thread::sleep_for(900ms);
                    const auto Before = Viewer->Snapshot().Session.Video;
                    const auto Stamp = EpochMs();
                    std::this_thread::sleep_for(3s);
                    Meter << Pass << ' ' << Mode << ' ' << Stamp << ' ' << EpochMs() << '\n';
                    const auto End = Viewer->Snapshot().Session;
                    const auto Updates = End.Video.Frames - Before.Frames;
                    const auto Patches = End.Video.RegionFrames - Before.RegionFrames;
                    std::cout << "TURN saver=" << Pass << " scene=" << Mode << " updates=" << Updates
                              << " partial=" << Patches << " repairs=" << End.Video.RegionRepairs << std::endl;
                    if (End.Phase != Phase::Streaming || End.Generation != ActiveVideo.Generation ||
                        End.TargetFps != 30 || End.Requested != ActiveVideo.Requested || End.Video.Width != 960 ||
                        End.Video.Height != 540 || (Mode == 2 && Updates < 72) ||
                        (Pass && Mode == 1 && Patches < 5))
                        throw std::runtime_error("TURN quality or region update mismatch");
                }
            }
            Scene = 0;
            const auto Moves = InputCount.load();
            Viewer->SendInputEvent({InputKind::Move, 3045, 130}, ActiveVideo.Generation);
            Until([&] { return InputCount > Moves; }, "input stalled during dynamic refresh");
            if (Host.Snapshot().Confirmation)
                throw std::runtime_error("media restart requested another authorization");
            std::cout << "PASS certificate-bound account, directory, DPAPI restore, HTTP CONNECT and SOCKS5, "
                         "TURN TLS, generation restart, dynamic data saver retained 960x540 30 fps 3000 kbps"
                      << std::endl;

            Until(
                [&]
                {
                    return Viewer->Snapshot().Session.File.Available &&
                        Host.Snapshot().Session.File.Available;
                },
                "account file tunnel not ready");
            Viewer->SetFileLimit(512);
            const auto Source = Root / L"校验文件.bin";
            const auto Destination = Root / L"收到的文件.bin";
            const std::string Value(256 * 1024, 'L');
            std::ofstream(Source, std::ios::binary) << Value;
            const auto Start = Clock::now();
            Viewer->OfferFile(Source, Viewer->Snapshot().Session.Generation);
            PassFile(*Viewer, Host, Destination);
            if (Clock::now() - Start < 3500ms || ReadFile(Destination) != Value)
                throw std::runtime_error("file limiter or saved data mismatch");
            const Bytes Bmp{0x42, 0x4d, 0x20, 0x00};
            Host.OfferClipboardBitmap(Bmp, Host.Snapshot().Session.Generation);
            const auto ReceivedImage = Root / L"剪贴板图片.bmp";
            PassFile(Host, *Viewer, ReceivedImage);
            if (ReadFile(ReceivedImage) != String(Bmp))
                throw std::runtime_error("clipboard image data mismatch");

            HostClipboard.Set("initial-host");
            ViewerClipboard.Set("initial-viewer");
            Host.AllowClipboard(true, Host.Snapshot().Session.Generation);
            Viewer->SyncClipboard(true, Viewer->Snapshot().Session.Generation);
            std::this_thread::sleep_for(2800ms);
            if (ViewerClipboard.Get() != "initial-viewer" || HostClipboard.Get() != "initial-host")
                throw std::runtime_error("pre-existing clipboard text synchronized without a change");
            ViewerClipboard.Set("viewer-text");
            Until([&] { return HostClipboard.Get() == "viewer-text"; },
                "viewer clipboard change did not arrive");
            HostClipboard.Set("host-text");
            Until([&] { return ViewerClipboard.Get() == "host-text"; },
                "host clipboard change did not arrive");
            Host.AllowClipboard(false, Host.Snapshot().Session.Generation);
            Until([&] { return !Viewer->Snapshot().Session.ClipboardSync; },
                "clipboard revocation did not stop synchronization");
            Viewer->RemoveAccountDevice(Host.Fingerprint());
            Until(
                [&]
                {
                    return Viewer->Snapshot().Session.Phase == Phase::Disconnected &&
                        Host.Snapshot().Session.Phase == Phase::Disconnected;
                },
                "account unbind did not terminate both endpoints");
            if (!Host.Snapshot().Peers.empty() || !Viewer->Snapshot().Peers.empty())
                throw std::runtime_error("account authorization escaped into offline device trust");
            std::cout << "PASS isolated clipboard consent and text sync, explicit bitmap offer, 512 Kbps "
                         "pacing, live account file/control revocation"
                      << std::endl;
        }

        const auto OpenGuest = [&](bool Fixed, bool Rotate)
        {
            const auto Previous = Host.Snapshot().Assistance.Key;
            Host.StartAssistance({}, Fixed, Rotate);
            Until(
                [&]
                {
                    const auto Current = Host.Snapshot().Assistance;
                    return Current.Key && !Current.Busy && (!Rotate || Current.Key != Previous);
                },
                "assistance key unavailable or the old key was not rotated");
            return *Host.Snapshot().Assistance.Key;
        };
        const auto GuestKey = OpenGuest(false, false);
        Connect(GuestKey);
        Approve(Host, true, false);
        Until([&] { return Viewer->Snapshot().Session.Phase == Phase::Disconnected; },
            "guest refusal did not end session");
        Connect(GuestKey);
        Approve(Host, true, true);
        Ready();
        if (Viewer->Snapshot().Session.File.Available || Viewer->Snapshot().Session.ClipboardSupported)
            throw std::runtime_error("guest acquired a workspace permission");
        Host.StopAssistance();
        Until(
            [&]
            {
                return Viewer->Snapshot().Session.Phase == Phase::Disconnected &&
                    Host.Snapshot().Session.Phase == Phase::Disconnected;
            },
            "guest revocation failed");
        Connect(GuestKey);
        Until([&] { return Viewer->Snapshot().Status == "assistance key or request rejected"; },
            "used assistance key replay succeeded");
        const auto Fixed = OpenGuest(true, false);
        Connect(Fixed);
        Approve(Host, true, false);
        Until([&] { return Viewer->Snapshot().Session.Phase == Phase::Disconnected; },
            "fixed key did not require explicit denial");
        const auto Rotated = OpenGuest(true, true);
        if (Rotated == Fixed)
            throw std::runtime_error("fixed key rotation reused its old value");
        Connect(Fixed);
        std::this_thread::sleep_for(250ms);
        Until(
            [&]
            {
                return Viewer->Snapshot().Status == "assistance key or request rejected" &&
                    Viewer->Snapshot().Session.Phase == Phase::Disconnected && !Host.Snapshot().Confirmation;
            },
            "the old fixed key still connected after rotation");
        Host.StopAssistance();
        Until([&] { return !Host.Snapshot().Assistance.Enabled; }, "fixed assistance listener did not stop");
        if (!GuestOnly)
        {
            const auto AccountPath = Root / "viewer" / "account.bin";
            const auto BeforeLogout = LoadUserSettings(AccountPath);
            auto ReplaceBlocked = LockAccountFile(AccountPath, FILE_SHARE_READ);
            Viewer->LogoutAccount();
            Until([&]
                {
                    const auto Account = Viewer->Snapshot().Account;
                    return !Account.Busy && Account.User.empty();
                }, "account logout did not complete");
            if (LoadUserSettings(AccountPath) != BeforeLogout ||
                String(LoadUserSettings(AccountPath.parent_path() / "account-signed-out.bin")) != "signed-out")
            {
                throw std::runtime_error("logout with locked credentials did not persist its sign-out marker");
            }
            ReplaceBlocked.reset();
            Viewer.reset();
            Viewer = std::make_unique<DesktopService>(Root / "viewer", "Viewer test", Options);
            std::this_thread::sleep_for(500ms);
            const auto Account = Viewer->Snapshot().Account;
            if (Account.Busy || !Account.User.empty() || !Account.Status.empty())
            {
                throw std::runtime_error("the old account was restored after local logout");
            }
            std::cout << "PASS transient account restore, independent rotated-token save, durable logout\n";
        }
        Options.Internet.Proxy.Password = "wrong-proxy-password";
        DesktopService Refused(Root / "proxy-denied", "Denied proxy client", Options);
        Refused.LoginAccount("fixture-household", "test-fixture-password-78");
        Until([&] { return Refused.Snapshot().Account.Status.starts_with("proxy authentication failed"); },
            "a rejected proxy was bypassed");
        std::cout
            << "PASS anonymous assistance approval, denial, one-use code, fixed key consent and rotation"
            << std::endl;
    }
} // namespace

int main(int Count, char** Args)
try
{
    const bool Split = Count == 3 && std::string_view(Args[2]) == "--split";
    if (Count != 2 && !Split)
        throw std::runtime_error("usage: lr_workspace_hub_probe fixture-directory [--split]");
    const auto Root = std::filesystem::path(Args[1]);
    std::ifstream Fixture(Root / "parameters");
    unsigned Hub{}, Http{}, Socks{}, Pcp{};
    bool GuestOnly{};
    std::string Pin, Invite;
    if (!(Fixture >> Hub >> Http >> Socks >> Pcp >> GuestOnly >> Pin >> Invite) || !Unhex(Pin) ||
        !Unhex(Invite))
        throw std::runtime_error("invalid integration fixture");
    media::Initialize({});
    Verify(Root, Hub, *Unhex(Pin), *Unhex(Invite), Http, Socks, Pcp, GuestOnly, Split);
    return 0;
}
catch (const std::exception& Error)
{
    std::cerr << Error.what() << '\n';
    return 1;
}
