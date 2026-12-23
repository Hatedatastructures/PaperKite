#include <platform/windows/Tailnet.hpp>

#include <chrono>
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace
{
    using namespace lr::windows;
    using namespace std::chrono_literals;

    void Require(bool Ok, const char* Message)
    {
        if (!Ok)
        {
            throw std::runtime_error(Message);
        }
    }

    auto Status(std::string_view Nodes) -> std::string
    {
        return R"({"BackendState":"Running","Self":{"Online":true,"TailscaleIPs":["fd7a:115c:a1e0::1","100.64.1.1"]},"Peer":{)" +
            std::string(Nodes) + R"(},"User":{"123":{"LoginName":"unrelated@example.invalid"}}})";
    }

    void CheckParsing()
    {
        for (const auto* Invalid : {"{", "{} garbage", "null", "[]", "{}", R"({"BackendState":"Running"})",
                 R"({"Self":{"Online":false,"TailscaleIPs":["100.65.2.2"]},"BackendState":"Running"})",
                 R"({"Self":{"Online":true,"TailscaleIPs":["192.168.1.1"]},"BackendState":"Running"})"})
        {
            Require(ParseTailnetStatus(Invalid).State == "unavailable", "malformed status accepted");
        }
        Require(ParseTailnetStatus(R"({"BackendState":"NeedsLogin"})").State == "signedOut" &&
            ParseTailnetStatus(R"({"BackendState":"NeedsMachineAuth"})").State == "signedOut" &&
            ParseTailnetStatus(R"({"BackendState":"Stopped"})").State == "stopped" &&
            ParseTailnetStatus(R"({"BackendState":"Starting"})").State == "starting", "backend state lost");
        const auto Snapshot = ParseTailnetStatus(Status(R"(
            "local":{"Online":true,"TailscaleIPs":["100.64.1.1"]},
            "stale":{"Online":false,"TailscaleIPs":["100.64.1.2"]},
            "expired":{"Online":true,"Expired":true,"TailscaleIPs":["100.64.1.3"]},
            "share":{"Online":true,"ShareeNode":true,"TailscaleIPs":["100.64.1.4"]},
            "wrong":{"Online":true,"TailscaleIPs":["127.0.0.1","192.168.0.2","8.8.8.8","100.128.1.2","100.63.255.255","100.100.100.100","100.65.2.04"]},
            "direct":{"Online":true,"TailscaleIPs":["100.65.0.1"],"Active":true,"CurAddr":"203.0.113.1:40","Relay":"fra"},
            "relay":{"Online":true,"TailscaleIPs":["100.65.0.2"],"Active":true,"CurAddr":"","Relay":"sin"},
            "peer":{"Online":true,"TailscaleIPs":["100.65.0.3"],"Active":true,"PeerRelay":"example"},
            "idle":{"Online":true,"TailscaleIPs":["100.65.0.4"],"Active":false,"Relay":"fra"},
            "ambiguous":{"Online":true,"TailscaleIPs":["100.65.0.5"],"Active":true},
            "alias":{"Online":true,"TailscaleIPs":["100.65.0.5"]},
            "conflict":{"Online":true,"TailscaleIPs":["100.65.0.6","100.65.0.7"]})"));
        Require(Snapshot.State == "connected" && Snapshot.Local.Str() == "100.64.1.1" &&
            Snapshot.Peers.size() == 5 && Snapshot.Peers.front().Address.Str() == "100.65.0.1" &&
            Snapshot.Peers[0].Path == "direct" && Snapshot.Peers[1].Path == "relay" &&
            Snapshot.Peers[2].Path == "peerRelay" && Snapshot.Peers[3].Path == "unknown" &&
            Snapshot.Peers[4].Path == "unknown", "online peer filter or link type mismatch");
        std::string Many;
        for (int I = 1; I <= 129; ++I)
        {
            const auto Number = std::to_string(I);
            Many += std::string(I == 1 ? "" : ",") + "\"" + Number + "\":{\"Online\":true,\"TailscaleIPs\":[\"100.65.0." + Number + "\"]}";
            if (I == 128)
            {
                Require(ParseTailnetStatus(Status(Many)).Peers.size() == 128, "limit not inclusive");
            }
        }
        Require(ParseTailnetStatus(Status(Many)).State == "unavailable", "unbounded peer list");
        auto Large = Status("");
        Large.resize(3 * 1024 * 1024, ' ');
        Require(ParseTailnetStatus(Large).State == "connected" &&
            ParseTailnetStatus(Large + " ").State == "unavailable", "JSON input bound failed");
    }
} // namespace

int main(int Count, char** Arguments)
try
{
    if (Count > 1)
    {
        if (Count != 3 || std::string_view(Arguments[1]) != "status" || std::string_view(Arguments[2]) != "--json")
        {
            return 2;
        }
        std::cerr << "stderr must be discarded";
        std::cout << std::string(192 * 1024, ' ') << Status(R"("peer":{"Online":true,"TailscaleIPs":["100.65.0.1"]})");
        return 0;
    }
    CheckParsing();
    std::stop_source Stop;
    Stop.request_stop();
    Require(ReadTailnetStatus(Stop.get_token()).State == "unavailable", "ignored cancellation");
    const auto Sample = ReadTailnetStatus({});
    Require(Sample.State == "connected" && Sample.Peers.size() == 1, "isolated CLI pipe, command or argument failure");
    std::cout << "Tailscale fixtures: bounded JSON, path, cancellation and status --json subprocess passed\n";
    return 0;
}
catch (const std::exception& Error)
{
    std::cerr << Error.what() << '\n';
    return 1;
}
