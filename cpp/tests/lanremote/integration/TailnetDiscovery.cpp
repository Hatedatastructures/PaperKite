#include <platform/windows/detail/TailnetDiscovery.hpp>
#include <platform/windows/detail/runtime/DeviceList.hpp>

#include <iostream>
#include <stdexcept>

namespace
{
    using namespace lr;
    using namespace lr::windows;
    using namespace std::chrono_literals;

    void Require(bool Ok, const char* Message)
    {
        if (!Ok)
        {
            throw std::runtime_error(Message);
        }
    }

    void CheckSettings()
    {
        InternetSettings Settings;
        Require(!DecodeInternet(EncodeInternet(Settings)).TailnetEnabled, "legacy opt-in default");
        Settings.TailnetEnabled = true;
        auto Wire = EncodeInternet(Settings);
        Require(String(Wire).starts_with("LRNET5 ") && DecodeInternet(Wire).TailnetEnabled &&
            !DecodeInternet(Wire).Enabled, "Tailscale requires a hub");
        Wire.back() = '2';
        try
        {
            static_cast<void>(DecodeInternet(Wire));
        }
        catch (const ProtocolError&)
        {
            return;
        }
        throw std::runtime_error("invalid network permission parsed as enabled");
    }

    void CheckDiscovery()
    {
        const IPv4 Ip{0x64400102};
        const Interface Tunnel{Ip, 32, 3, "Tailscale", false, true, true};
        const Interface Mesh{Ip, 32, 1, "Other", false, true, false};
        const std::array Candidates{Mesh, Tunnel};
        const auto Chosen = TailnetInterface(Candidates, Ip);
        Require(Chosen && Chosen->Index == 3 && !TailnetInterface(Candidates, {0x64400103}) &&
            !TailnetInterface(std::array{Tunnel, Tunnel}), "wrong local tunnel");
        const Digest Expected{42};
        const auto Probe = "PKTAIL1\n" + Hex(Digest{44});
        const auto Reply = detail::TailnetReply(Probe, "Computer", Expected);
        Require(detail::TailnetReply("LRPROBE2\n", "Computer", Expected).empty() &&
            !detail::ReadTailnetReply(Reply + "\nlan_open=1", Probe, Ip) &&
            !detail::ReadTailnetReply(Reply, "PKTAIL1\n" + Hex(Digest{45}), Ip), "bad discovery frame");
        const auto Beacon = detail::ReadTailnetReply(Reply, Probe, Ip);
        Require(Beacon && Beacon->Tailnet && !Beacon->AccountTag && !Beacon->LanShare &&
            !Beacon->TrustedLanDirect && Beacon->Fingerprint == Expected && Beacon->Address.Port == ControlPort,
            "discovery leaked authorization");
        DesktopState View;
        auto Rows = runtime::DeviceRows(View, Digest{1}, std::array{*Beacon}, {}, {});
        Require(Rows.size() == 1 && Rows[0].Id == Hex(Expected) && Rows[0].Tailnet &&
            !Rows[0].Account && !Rows[0].Trusted && Rows[0].Nearby, "discovery bypassed pairing");
        auto Wired = *Beacon;
        Wired.Address.Ip = {0xc0a80101};
        Wired.Tailnet = false;
        View.Peers.push_back({Expected, "Computer", {Ip, ControlPort}});
        Rows = runtime::DeviceRows(View, Digest{1}, std::array{Wired, *Beacon}, {}, {});
        Require(Rows.size() == 1 && Rows[0].Trusted && !Rows[0].Tailnet &&
            Rows[0].Address == Wired.Address, "wired LAN did not win");
        Rows = runtime::DeviceRows(View, Digest{1}, {}, {}, {});
        Require(Rows.size() == 1 && !Rows.front().Nearby && !Rows.front().Tailnet,
            "offline identity mislabeled as reachable");
        const Interface Loop{{0x7f000001}, 32, 0, "Loopback", false, true, true};
        TailnetSnapshot Sample{{"connected", Loop.Address, {{Loop.Address, "direct"}}}, Loop, {}};
        std::exception_ptr Failure;
        std::jthread Server([&](std::stop_token Stop)
        {
            try
            {
                detail::ServeTailnet(Loop, "Computer", Expected, Stop);
            }
            catch (...)
            {
                Failure = std::current_exception();
            }
        });
        std::this_thread::sleep_for(100ms);
        detail::DiscoverTailnet(Sample, {});
        Server.request_stop();
        Server.join();
        if (Failure)
        {
            std::rethrow_exception(Failure);
        }
        Require(Sample.Devices.size() == 1 && Sample.Devices.front().Fingerprint == Expected &&
            Sample.RouteText(Loop.Address) == "Tailscale 直连" && Sample.RouteText(Ip) == "Tailscale 组网",
            "unicast receiver missing");
        Sample.Status.Peers.clear();
        detail::DiscoverTailnet(Sample, {});
        Require(Sample.Devices.empty(), "stale responses after logout");
    }
} // namespace

int main()
try
{
    CheckSettings();
    CheckDiscovery();
    std::cout << "Tailnet opt-in, identity filtering, LAN precedence and isolated UDP response passed\n";
    return 0;
}
catch (const std::exception& Error)
{
    std::cerr << Error.what() << '\n';
    return 1;
}
