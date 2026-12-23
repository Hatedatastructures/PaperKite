#pragma once

// 由 Runtime.cpp 的隔离测试调用。两个本机回环地址共享同一对动态端口。
namespace tailnet_fixture
{
    auto Verify(const std::filesystem::path& Path) -> void
    {
        media::Initialize({});
        const auto [Control, Pair] = []
        {
            asio::io_context Context;
            const Tcp::endpoint Address(asio::ip::address_v4::loopback(), 0);
            Tcp::acceptor ControlSocket(Context, Address, false), PairSocket(Context, Address, false);
            return std::pair{ControlSocket.local_endpoint().port(), PairSocket.local_endpoint().port()};
        }();
        const Interface Tunnel{{0x7f000002}, 32, 2, "Test tunnel", false, true, true};
        DesktopOptions Settings{Control, Pair, Loopback, true, {}, {}};
        HardwareFixture Hardware;
        Settings.TestHostInfo = [&] { return Hardware.Read(); };
        const auto Solid = PreviewSampler::SolidWallpaper(RGB(27, 187, 243));
        if (!Solid) throw std::runtime_error("solid desktop failed to encode");
        Settings.TestWallpaper = [&] { return EncodePreviewFrame(*Solid); };
        Settings.AutoApproveDirectSessions = true;
        Settings.AutoDirectNewPeers = true;
        Settings.DefaultClipboardShare = false;
        Settings.TestInput = [](Input) {};
        DesktopService Host(Path / "host", "Test receiver", Settings);
        Settings.Internet.TailnetEnabled = true;
        DesktopService Viewer(Path / "viewer", "Test viewer", Settings);
        Host.SetTrustedLanDirect(true);
        Host.SetTailnetInterface(Tunnel);
        Host.Listen(Loopback);
        WaitFor([](const auto& H, const auto&) { return H.LanListening && !H.TailnetNetwork; },
            Host, Viewer, "disabled flag did not suppress parallel reception");
        Host.ConfigureInternet(Settings.Internet);
        const auto Ready = [](const auto& H, const auto&)
        {
            return H.LanListening && H.TailnetNetwork && H.TailnetNetwork->Address.Value == 0x7f000002 &&
                H.Network && H.Network->Address == Loopback.Address;
        };
        WaitFor(Ready, Host, Viewer, "parallel receiver did not start");
        for (const bool Approve : {false, true})
        {
            Host.StartPairing(12s);
            WaitFor([](const auto& H, const auto&) { return H.Pairing.has_value(); }, Host, Viewer,
                "pairing did not start");
            auto Code = *Host.Snapshot().Pairing;
            Code.Address.Ip = Tunnel.Address;
            const std::int64_t RequestId = Approve ? 9000000002LL : 9000000001LL;
            Viewer.Pair(Code, RequestId);
            WaitFor([](const auto& H, const auto&) { return H.Confirmation && H.Confirmation->Pairing; },
                Host, Viewer, "Tailscale bypassed approval");
            const auto Pending = Viewer.Snapshot();
            if (Pending.PairRequestId != RequestId || !Pending.PairedId.empty())
            {
                throw std::runtime_error("unconfirmed pairing published an identity");
            }
            Host.Confirm(Host.Snapshot().Confirmation->Id, Approve);
            WaitFor([Approve](const auto& H, const auto& V)
            {
                return !H.Confirmation && !V.Adding && H.Peers.size() == static_cast<std::size_t>(Approve) &&
                    H.Peers.size() == V.Peers.size();
            }, Host, Viewer, "incorrect trust after approval decision");
            const auto Result = Viewer.Snapshot();
            if (Result.PairRequestId != RequestId || Result.PairedId != (Approve ? Hex(Host.Fingerprint()) : "") ||
                !Host.Snapshot().PairedId.empty() || Host.Snapshot().PairRequestId != 0)
            {
                throw std::runtime_error("pairing outcome not bound to the verified outgoing request");
            }
        }
        if (Host.Snapshot().Peers.front().Direct)
        {
            throw std::runtime_error("shared automatic LAN consent with Tailscale");
        }
        const auto Verified = HardwareResult(Viewer.QueryDeviceHardware(Host.Fingerprint(), Address{Tunnel.Address, Control}));
        if (Viewer.QueryDeviceWallpaper(Host.Fingerprint(), Address{Tunnel.Address, Control}).get() != Solid->JpegBytes)
            throw std::runtime_error("paired wallpaper on parallel interface failed");
        if (Verified.Json.empty() || !Verified.Error.empty())
        {
            throw std::runtime_error("paired hardware request on parallel socket failed: " + Verified.Error);
        }
        // 过期的局域网地址拨号失败，测试仍只使用合成画面、内存输入和回环。
        Viewer.Connect(Host.Fingerprint(), {{0x7f000003}, Control}, Compatible, nullptr,
            Clock::now(), {}, true, Tunnel.Address);
        WaitFor([](const auto& H, const auto&) { return H.Confirmation && !H.Confirmation->Pairing; },
            Host, Viewer, "missing remote-control consent after LAN fallback");
        Host.Confirm(Host.Snapshot().Confirmation->Id, true);
        WaitFor([&](const auto& H, const auto& V)
        {
            return V.Session.Phase == Phase::Streaming && V.Session.TailnetPeer == Tunnel.Address &&
                H.Session.Hosting && !V.Session.SignalingViaHub && V.Session.Video.FirstFrame.has_value();
        }, Host, Viewer, "synthetic session did not stream over secondary interface", 16);
        std::cout << "Stale LAN to verified Tailscale fallback, per-session consent and synthetic video passed\n";
        Host.SetTailnetInterface({});
        WaitFor([](const auto& H, const auto&)
            { return H.LanListening && !H.TailnetNetwork && H.Session.Phase == Phase::Disconnected; },
            Host, Viewer, "detaching tunnel interrupted LAN");
        Viewer.Disconnect();
        WaitFor([](const auto&, const auto& V) { return V.Session.Phase == Phase::Disconnected; },
            Host, Viewer, "client did not finish after detaching");
        RequireHardwareFailure(HardwareResult(Viewer.QueryDeviceHardware(Host.Fingerprint(), Address{Tunnel.Address, Control})));
        const auto Wired = HardwareResult(Viewer.QueryDeviceHardware(Host.Fingerprint(), Address{Loopback.Address, Control}));
        if (Wired.Json.empty() || !Wired.Error.empty())
        {
            throw std::runtime_error("lost primary listener");
        }
        Host.SetTailnetInterface(Tunnel);
        WaitFor(Ready, Host, Viewer, "Tailscale listener did not recover");
        Host.ConfigureInternet({});
        WaitFor([](const auto& H, const auto&) { return H.LanListening && !H.TailnetNetwork; },
            Host, Viewer, "disabling left Tailscale listener active");
        Host.Listen({});
        WaitFor([](const auto& H, const auto&) { return !H.Accepting && !H.TailnetNetwork; },
            Host, Viewer, "stopping did not close listeners");
        std::cout << "Isolated parallel receiver, explicit Tailscale consent, revocation and LAN continuity passed\n";
    }
} // namespace tailnet_fixture
