#include <platform/windows/detail/TailnetDiscovery.hpp>

#include <boost/asio.hpp>
#include <openssl/rand.h>

#include <algorithm>
#include <array>
#include <condition_variable>
#include <map>
#include <set>

namespace lr::windows
{
    namespace
    {
        using namespace std::chrono_literals;
        using Udp = boost::asio::ip::udp;
        using Ip = boost::asio::ip::address_v4;
        constexpr std::string_view ProbeHeader = "PKTAIL1\n";

        auto RouteAllowed(const Interface& Link, IPv4 Address) -> bool
        {
#ifdef LR_TAILNET_DATAGRAM_FIXTURE
            return Link.Address.Value == 0x7f000001 && Address == Link.Address;
#else
            return Link.Tailscale && (Address.Value >> 22) == 0x191 && RouteMatches(Link, Address);
#endif
        }

        // 独占本机组网地址，限制出站接口，系统路由指向另一张网卡时停止发送。
        void Bind(Udp::socket& Socket, const Interface& Link, std::uint16_t Port)
        {
            Socket.open(Udp::v4());
            Socket.set_option(boost::asio::detail::socket_option::boolean<SOL_SOCKET, SO_EXCLUSIVEADDRUSE>(true));
#ifndef LR_TAILNET_DATAGRAM_FIXTURE
            const auto Index = htonl(Link.Index);
            if (setsockopt(Socket.native_handle(), IPPROTO_IP, IP_UNICAST_IF,
                    reinterpret_cast<const char*>(&Index), sizeof(Index)) != 0)
            {
                throw std::runtime_error("Tailscale interface unavailable");
            }
#endif
            Socket.bind({Ip(Link.Address.Value), Port});
            Socket.non_blocking(true);
        }

        auto Receive(Udp::socket& Socket, Udp::endpoint& Sender, std::array<char, 256>& Buffer)
            -> std::string_view
        {
            WSAPOLLFD Event{Socket.native_handle(), POLLRDNORM, 0};
            if (WSAPoll(&Event, 1, 50) <= 0)
            {
                return {};
            }
            boost::system::error_code Error;
            const auto Count = Socket.receive_from(boost::asio::buffer(Buffer), Sender, 0, Error);
            return Error || !Sender.address().is_v4() ? std::string_view{} : std::string_view(Buffer.data(), Count);
        }

        auto ProbeValid(std::string_view Probe) -> bool
        {
            return Probe.size() == ProbeHeader.size() + 64 && Probe.starts_with(ProbeHeader) &&
                Unhex(Probe.substr(ProbeHeader.size())).has_value();
        }
    } // namespace

    auto TailnetInterface(std::span<const Interface> Networks, IPv4 Local) -> std::optional<Interface>
    {
        std::optional<Interface> Selected;
        for (const auto& Network : Networks)
        {
            if (Network.Index && Network.Tailscale && Network.Mesh && (Network.Address.Value >> 22) == 0x191 &&
                (!Local.Value || Local == Network.Address))
            {
                if (Selected)
                {
                    return {};
                }
                Selected = Network;
            }
        }
        return Selected;
    }

    auto TailnetSnapshot::RouteText(IPv4 Peer) const -> std::string
    {
        const auto Found = std::ranges::find(Status.Peers, Peer, &TailnetPeer::Address);
        if (Found != Status.Peers.end())
        {
            if (Found->Path == "direct")
            {
                return "Tailscale 直连";
            }
            if (Found->Path == "peerRelay" || Found->Path == "relay")
            {
                return "Tailscale 中继";
            }
        }
        return "Tailscale 组网";
    }

    auto detail::TailnetReply(std::string_view Probe, std::string_view Name, const Digest& Identity)
        -> std::string
    {
        if (!ProbeValid(Probe))
        {
            return {};
        }
        // 不携带账号、主网卡、免确认权限或任何登录凭据。
        return std::string(Probe) + '\n' + Hex(Identity) + '\n' + CleanName(Name);
    }

    auto detail::ReadTailnetReply(std::string_view Packet, std::string_view Probe, IPv4 Sender)
        -> std::optional<DiscoveredDevice>
    {
        if (!ProbeValid(Probe) || !Packet.starts_with(Probe))
        {
            return {};
        }
        Packet.remove_prefix(Probe.size());
        if (Packet.size() < 67 || Packet.size() > 162 || Packet.front() != '\n' || Packet[65] != '\n')
        {
            return {};
        }
        const auto Identity = Unhex(Packet.substr(1, 64));
        const auto Name = Packet.substr(66);
        if (!Identity || *Identity == Digest{} || CleanName(Name) != Name)
        {
            return {};
        }
        DiscoveredDevice Device;
        Device.Address = {Sender, ControlPort};
        Device.Fingerprint = Identity;
        Device.Name = Name;
        Device.System = "Windows";
        Device.Tailnet = true;
        return Device;
    }

    void detail::ServeTailnet(const Interface& Network, std::string_view Name, const Digest& Identity,
        std::stop_token Stop)
    {
        boost::asio::io_context Context;
        Udp::socket Socket(Context);
        Bind(Socket, Network, TailnetDiscoveryPort);
        std::array<char, 256> Buffer{};
        std::map<IPv4, Clock::time_point> Last;
        while (!Stop.stop_requested())
        {
            Udp::endpoint Sender;
            const auto Request = Receive(Socket, Sender, Buffer);
            if (!ProbeValid(Request) || Stop.stop_requested())
            {
                continue;
            }
            const IPv4 Peer{Sender.address().to_v4().to_uint()};
            const auto Now = Clock::now();
            std::erase_if(Last, [Now](const auto& Entry) { return Entry.second + 1s <= Now; });
            if (Last.size() >= 128 || Last.contains(Peer) || !RouteAllowed(Network, Peer))
            {
                continue;
            }
            Last.emplace(Peer, Now);
            const auto Reply = TailnetReply(Request, Name, Identity);
            boost::system::error_code Error;
            Socket.send_to(boost::asio::buffer(Reply), Sender, 0, Error);
        }
    }

    void detail::DiscoverTailnet(TailnetSnapshot& Snapshot, std::stop_token Stop)
    {
        Snapshot.Devices.clear();
        if (!Snapshot.Network || Snapshot.Network->Address != Snapshot.Status.Local ||
            Snapshot.Status.State != "connected" || Snapshot.Status.Peers.empty() || Stop.stop_requested())
        {
            return;
        }
        const auto& Network = *Snapshot.Network;
        boost::asio::io_context Context;
        Udp::socket Socket(Context);
        Bind(Socket, Network, 0);
        Digest Challenge{};
        if (RAND_bytes(Challenge.data(), static_cast<int>(Challenge.size())) != 1)
        {
            throw std::runtime_error("discovery challenge unavailable");
        }
        const auto Probe = std::string(ProbeHeader) + Hex(Challenge);
        std::set<IPv4> Pending;
        for (const auto& Peer : Snapshot.Status.Peers)
        {
            if (!Stop.stop_requested() && RouteAllowed(Network, Peer.Address))
            {
                boost::system::error_code Error;
                Socket.send_to(boost::asio::buffer(Probe), {Ip(Peer.Address.Value), TailnetDiscoveryPort}, 0, Error);
                if (!Error)
                {
                    Pending.insert(Peer.Address);
                }
            }
        }
        if (Pending.empty())
        {
            Snapshot.Status.State = "routeConflict";
            return;
        }
        std::array<char, 256> Buffer{};
        const auto Until = Clock::now() + 2200ms;
        while (!Pending.empty() && !Stop.stop_requested() && Clock::now() < Until)
        {
            Udp::endpoint Sender;
            const auto Reply = Receive(Socket, Sender, Buffer);
            if (Reply.empty() || Sender.port() != TailnetDiscoveryPort)
            {
                continue;
            }
            const IPv4 Address{Sender.address().to_v4().to_uint()};
            if (Pending.contains(Address) && RouteAllowed(Network, Address))
            {
                if (auto Device = ReadTailnetReply(Reply, Probe, Address))
                {
                    Snapshot.Devices.push_back(std::move(*Device));
                    Pending.erase(Address);
                }
            }
        }
        std::ranges::sort(Snapshot.Devices, {}, &DiscoveredDevice::Address);
    }

    void TailnetResponder::Advertise(const std::optional<Interface>& Network, std::string_view Name,
        const Digest& Identity)
    {
        if ((!Network && !Current_) || (Network && Current_ && Network->Index == Current_->Index &&
            Network->Address == Current_->Address))
        {
            return;
        }
        Worker_ = {};
        Current_ = Network;
        if (Network)
        {
            Worker_ = std::jthread([Link = *Network, Host = std::string(Name), Identity](std::stop_token Stop)
            {
                while (!Stop.stop_requested())
                {
                    try
                    {
                        detail::ServeTailnet(Link, Host, Identity, Stop);
                    }
                    catch (const std::exception&)
                    {
                        // 网卡刚上线或端口被占用时低频重试，不影响主网接收。
                        std::mutex Mutex;
                        std::unique_lock Lock(Mutex);
                        std::condition_variable_any{}.wait_for(Lock, Stop, 5s, [] { return false; });
                    }
                }
            });
        }
    }

    void TailnetBrowser::Enable(bool Enabled, std::function<void()> Changed)
    {
        if (Enabled == Worker_.joinable())
        {
            return;
        }
        Worker_ = {};
        {
            std::scoped_lock Lock(Mutex_);
            Latest_ = {};
            if (!Enabled)
            {
                return;
            }
            Latest_.Status.State = "checking";
        }
        Worker_ = std::jthread([this, Signal = std::move(Changed)](std::stop_token Stop)
        {
            std::mutex WaitMutex;
            std::condition_variable_any Wait;
            std::unique_lock Guard(WaitMutex);
            while (!Stop.stop_requested())
            {
                TailnetSnapshot Next;
                try
                {
                    Next.Status = ReadTailnetStatus(Stop);
                    if (Next.Status.State == "connected")
                    {
                        Next.Network = TailnetInterface(LanInterfaces(), Next.Status.Local);
                        if (!Next.Network)
                        {
                            Next.Status.State = "routeConflict";
                        }
                        detail::DiscoverTailnet(Next, Stop);
                    }
                }
                catch (const std::exception&)
                {
                    Next = {};
                    Next.Status.State = "unavailable";
                }
                if (!Stop.stop_requested())
                {
                    {
                        std::scoped_lock Lock(Mutex_);
                        Latest_ = std::move(Next);
                    }
                    if (Signal)
                    {
                        Signal();
                    }
                }
                Wait.wait_for(Guard, Stop, 10s, [] { return false; });
            }
        });
    }

    auto TailnetBrowser::Snapshot() const -> TailnetSnapshot
    {
        std::scoped_lock Lock(Mutex_);
        return Latest_;
    }
} // namespace lr::windows
