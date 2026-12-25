/** @file
 * @brief 两个本机输入端点经回环夹具互通。只向内存记录输入，不注入系统事件。
 */
#include <media/detail/FastInputCodec.hpp>
#include <media/FastInputChannel.hpp>

#include <boost/asio/io_context.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace
{
    using Udp = boost::asio::ip::udp;
    namespace Codec = lr::media::detail;
    using namespace std::chrono_literals;

    auto Check(bool Ok, const char* Message) -> void
    {
        if (!Ok)
        {
            throw std::runtime_error(Message);
        }
    }

    /** @brief 回调内关闭时，不能再交付同一数据报的下一条输入。最后一个句柄可以在回调内释放。 */
    auto CloseDuringInput(unsigned Scenario) -> void
    {
        using Receiver = lr::media::FastInputReceiver;
        const auto Until = [](auto Done)
        {
            const auto Limit = lr::Clock::now() + 2s;
            while (!Done() && lr::Clock::now() < Limit)
                std::this_thread::sleep_for(1ms);
            return Done();
        };
        const lr::IPv4 Local{0x7f000001};
        boost::asio::io_context Io;
        const unsigned StopAt = (Scenario & 1) ? 1 : 2;
        std::atomic_uint Calls{0};
        std::atomic_bool Closed{false};
        std::atomic<std::shared_ptr<Receiver>> Owner;
        auto Marker = std::make_shared<int>(0);
        std::weak_ptr<int> Lifetime = Marker;
        Owner.store(std::make_shared<Receiver>(Io, Local,
            [&, Keep = std::move(Marker)](lr::Input, std::uint16_t)
            {
                if (++Calls != StopAt)
                    return;
                auto Handle = (Scenario & 2) ? Owner.exchange(nullptr) : Owner.load();
                Handle->Close();
                Handle.reset();
                Closed = true;
            }));
        const auto Offer = Owner.load()->OfferInfo();
        lr::media::FastInputSender Client(Io, Offer, {{Local, Offer.LocalPort}});
        Check(Until([&] { return Client.Ready(); }), "close fixture not connected");
        Check(Client.TrySendReliable({lr::InputKind::Button, 1, 1}, 0,
                  lr::Input{lr::InputKind::Move, 800, 600}),
            "close fixture did not send");
        Check(Until([&] { return Closed.load(); }), "close callback unavailable");
        if (const auto Host = Owner.exchange(nullptr))
        {
            Host->Close();
            if (Scenario & 4)
                Host->PunchToClient({});
        }
        Client.Close();
        Check(Until([&] { return Lifetime.expired(); }), "stopped receiver retained the input handler");
        Check(Calls == StopAt, "extra input after callback requested close");
        auto Registration = std::make_shared<int>(0);
        Lifetime = Registration;
        Client.SetCursorCallback([Keep = std::move(Registration)](auto) {});
        Check(Lifetime.expired(), "stopped sender retained a new cursor handler");
    }

    auto CheckMoveEpochOrdering() -> void
    {
        const auto Addr = boost::asio::ip::address_v4::loopback();
        const lr::IPv4 Local{Addr.to_uint()};
        boost::asio::io_context Io;
        std::mutex Mu;
        std::vector<lr::Input> Received;
        lr::media::FastInputReceiver Host(Io, Local,
            [&](lr::Input Evt, std::uint16_t)
            {
                std::scoped_lock Guard(Mu);
                Received.push_back(Evt);
            });
        const auto Offer = Host.OfferInfo();
        const Udp::endpoint Target{Addr, Offer.LocalPort};
        Udp::socket Raw(Io, {Addr, 0});
        Raw.non_blocking(true);

        const auto WaitCount = [&](std::size_t Expected)
        {
            const auto Limit = lr::Clock::now() + 2s;
            while (lr::Clock::now() < Limit)
            {
                {
                    std::scoped_lock Guard(Mu);
                    if (Received.size() >= Expected)
                    {
                        return true;
                    }
                }
                std::this_thread::sleep_for(1ms);
            }
            return false;
        };
        const auto CountNow = [&]
        {
            std::scoped_lock Guard(Mu);
            return Received.size();
        };
        const auto SendMove = [&](std::uint32_t Seq, std::uint16_t X, std::uint16_t Y,
            std::optional<std::uint32_t> Epoch)
        {
            const auto Enc = lr::EncodeInput({lr::InputKind::Move, X, Y});
            std::array<std::uint8_t, 10> Payload{};
            std::copy_n(Enc.begin(), Enc.size(), Payload.begin());
            if (Epoch)
            {
                Payload[5] = 0xEEu;
                lr::detail::WriteBe32(Payload.data() + 6, *Epoch);
            }
            const auto Pkt = Codec::BuildFastPacket(Codec::FastKindInput, Seq, 0, 0, Payload,
                Offer.Key0, Offer.Key1);
            Raw.send_to(boost::asio::buffer(Pkt), Target);
        };
        const auto SendReliable = [&](std::uint32_t Seq, lr::Input Evt)
        {
            const auto Enc = lr::EncodeInput(Evt);
            std::array<std::uint8_t, 10> Payload{};
            std::copy_n(Enc.begin(), Enc.size(), Payload.begin());
            const auto Pkt = Codec::BuildFastPacket(Codec::FastKindReliableInput, Seq, 0, 0, Payload,
                Offer.Key0, Offer.Key1);
            Raw.send_to(boost::asio::buffer(Pkt), Target);
        };

        // (a) Button Down (Seq=1) & Button Up (Seq=2) establish HighestReliableSeq_ = 2.
        SendReliable(1, {lr::InputKind::Button, 1, 1});
        SendReliable(2, {lr::InputKind::Button, 1, 0});
        Check(WaitCount(2), "epoch test missing initial button down/up");

        // (b) Delayed Move with older epoch (1 < 2) must be dropped.
        SendMove(1, 1111, 2222, 1u);
        std::this_thread::sleep_for(25ms);
        Check(CountNow() == 2, "stale move with older 0xEE epoch was not dropped");

        // (c) Early Move with newer epoch (3 > 2) must be held until Reliable Seq=3 arrives.
        SendMove(2, 3333, 4444, 3u);
        std::this_thread::sleep_for(25ms);
        Check(CountNow() == 2, "early move with newer 0xEE epoch was dispatched before button");
        SendReliable(3, {lr::InputKind::Button, 1, 1});
        Check(WaitCount(4), "epoch test did not release held move after reliable seq=3");
        {
            std::scoped_lock Guard(Mu);
            Check(Received[2].Kind == lr::InputKind::Button && Received[2].B == 1,
                "reliable seq=3 must dispatch before held move");
            Check(Received[3].Kind == lr::InputKind::Move && Received[3].A == 3333 &&
                    Received[3].B == 4444,
                "held move did not dispatch immediately after reliable seq=3");
        }

        // (d) Legacy Move without 0xEE marker must still be accepted immediately.
        SendMove(3, 5555, 6666, std::nullopt);
        Check(WaitCount(5), "legacy move without 0xEE marker was not accepted");
        {
            std::scoped_lock Guard(Mu);
            Check(Received[4].Kind == lr::InputKind::Move && Received[4].A == 5555 &&
                    Received[4].B == 6666,
                "legacy move payload mismatch");
        }
        Host.Close();
        std::cout << "Move 0xEE epoch drop/hold/legacy tests passed\n";
    }

    struct Loopback
    {
        const boost::asio::ip::address_v4 Local = boost::asio::ip::address_v4::loopback();
        boost::asio::io_context Io;
        Udp::socket Link{Io, {Local, 0}};
        Udp::endpoint Source;
        Udp::endpoint Target;
        unsigned DropInputs = 0;
        unsigned DropAcks = 0;
        unsigned Attempts = 0;
        bool Confirmed = false;
        std::uint32_t Sequence = 0;

        auto PumpUntil(auto&& Done) -> void
        {
            const auto Deadline = lr::Clock::now() + 3s;
            while (!Done())
            {
                Check(lr::Clock::now() < Deadline, "loopback input timeout");
                Udp::endpoint From;
                std::array<std::uint8_t, Codec::FastPacketSize> Packet{};
                boost::system::error_code Error;
                const auto Size = Link.receive_from(boost::asio::buffer(Packet), From, 0, Error);
                if (Error == boost::asio::error::would_block || Error == boost::asio::error::try_again)
                {
                    std::this_thread::sleep_for(1ms);
                    continue;
                }
                Check(!Error && Size == Packet.size() && (From == Source || From == Target),
                    "unexpected loopback datagram");
                const bool Current = lr::detail::ReadBe32(Packet.data() + 4) == Sequence;
                if (Current && Packet[2] == Codec::FastKindReliableInput)
                {
                    ++Attempts;
                    if (DropInputs)
                    {
                        --DropInputs;
                        continue;
                    }
                }
                if (Current && Packet[2] == Codec::FastKindReliableAck)
                {
                    if (DropAcks)
                    {
                        --DropAcks;
                        continue;
                    }
                    Confirmed = true;
                }
                Link.send_to(boost::asio::buffer(Packet), From == Source ? Target : Source);
            }
        }
    };
} // namespace

auto main() -> int
try
{
    Loopback Loop;
    Loop.Link.non_blocking(true);
    const lr::IPv4 Local{Loop.Local.to_uint()};
    std::mutex Mutex;
    std::vector<std::pair<lr::InputPacket, std::uint16_t>> Delivered;
    lr::media::FastInputReceiver Host(Loop.Io, Local,
        [&](lr::Input Value, std::uint16_t Display)
        {
            std::scoped_lock Lock(Mutex);
            Delivered.emplace_back(lr::EncodeInput(Value), Display);
        });
    const auto Offer = Host.OfferInfo();
    lr::media::FastInputSender Client(Loop.Io, Offer, {{Local, Loop.Link.local_endpoint().port()}});
    Loop.Source = {Loop.Local, Client.LocalPort()};
    Loop.Target = {Loop.Local, Offer.LocalPort};
    Loop.PumpUntil([&] { return Client.Ready(); });

    // 每轮使用不同坐标和屏号，轮换丢失 0..3 个输入和 0..2 个确认。
    for (std::uint16_t I = 0; I < 24; ++I)
    {
        const std::uint16_t Display = I % 4;
        const lr::Input Move{lr::InputKind::Move, static_cast<std::uint16_t>(I * 1237), I};
        const lr::Input Edge{lr::InputKind::Button, 1, static_cast<std::uint16_t>(1 - I % 2)};
        Loop.DropInputs = I % 4;
        Loop.DropAcks = I / 4 % 3;
        const auto Required = 1 + Loop.DropInputs + Loop.DropAcks;
        Loop.Attempts = 0;
        ++Loop.Sequence;
        Loop.Confirmed = false;
        Check(Client.TrySendReliable(Edge, Display, Move), "reliable input failed");
        const auto Offset = std::size_t{I} * 2;
        Loop.PumpUntil(
            [&]
            {
                std::scoped_lock Lock(Mutex);
                return Loop.Confirmed && Delivered.size() >= Offset + 2;
            });
        std::scoped_lock Lock(Mutex);
        Check(Loop.Attempts >= Required && Delivered.size() == Offset + 2 &&
                Delivered[Offset] == std::pair{lr::EncodeInput(Move), Display} &&
                Delivered[Offset + 1] == std::pair{lr::EncodeInput(Edge), Display},
            "lost, duplicated, or reordered input");
    }
    Check(Host.PacketsAccepted() == 24 && Client.PacketsSent() == 24, "retries changed delivery count");
    // 暂停转发，常规通道必须能接手。恢复回环后，探针可再次启用快通道。
    const auto WaitFor = [](const auto& Sender, bool Ready)
    {
        const auto Deadline = lr::Clock::now() + 2s;
        while (Sender.Ready() != Ready && lr::Clock::now() < Deadline)
        {
            std::this_thread::sleep_for(1ms);
        }
        Check(Sender.Ready() == Ready, Ready ? "probe did not connect" : "silent peer remained ready");
    };
    WaitFor(Client, false);
    Check(!Client.TrySend({lr::InputKind::Move}, 0) && !Client.TrySendReliable({lr::InputKind::Release}, 0),
        "silent peer still took input");
    Loop.PumpUntil([&] { return Client.Ready(); });
    Client.Close();
    // 直连时首个响应可以落在第 0 毫秒。对端随即离开时也必须超时。
    lr::media::FastInputSender Direct(Loop.Io, Offer, {{Local, Offer.LocalPort}}, Local);
    WaitFor(Direct, true);
    Host.Close();
    WaitFor(Direct, false);
    Direct.Close();
    Check(!Client.TrySendReliable({lr::InputKind::Release}, 0), "input sent after close");

    // 覆盖两次探针之间的过期时刻，以及读取发送时间后刚好收到有效回复的竞态。
    constexpr lr::Clock::time_point Start{};
    static_assert(lr::media::detail::ReplyFresh(Start, Start + 750ms));
    static_assert(!lr::media::detail::ReplyFresh(Start, Start + 750ms + 1us));
    static_assert(lr::media::detail::ReplyFresh(Start + 1us, Start));
    static_assert(lr::media::detail::ReplyFresh(Start + 600ms, Start + 1200ms));

    for (unsigned Scenario = 0; Scenario < 6; ++Scenario)
        CloseDuringInput(Scenario);

    // L1.3: 验证断开释放时无残留按键状态
    {
        boost::asio::io_context RelIo;
        std::vector<lr::Input> Events;
        std::mutex RelMutex;
        lr::media::FastInputReceiver RelHost(RelIo, Local,
            [&](lr::Input Evt, std::uint16_t)
            {
                std::scoped_lock Guard(RelMutex);
                Events.push_back(Evt);
            });
        const auto RelOffer = RelHost.OfferInfo();
        lr::media::FastInputSender RelClient(RelIo, RelOffer, {{Local, RelOffer.LocalPort}}, Local);
        const auto WaitReady = [&]
        {
            const auto Limit = lr::Clock::now() + 2s;
            while (!RelClient.Ready() && lr::Clock::now() < Limit)
            {
                std::this_thread::sleep_for(1ms);
            }
            return RelClient.Ready();
        };
        Check(WaitReady(), "L1.3 release fixture not ready");
        Check(RelClient.TrySendReliable({lr::InputKind::Button, 1, 1}, 0), "L1.3 button down send failed");
        Check(RelClient.TrySendReliable({lr::InputKind::Key, 0x1E, 1}, 0), "L1.3 key down send failed");
        Check(RelClient.TrySendReliable({lr::InputKind::Release, 0, 0}, 0), "L1.3 release send failed");
        const auto WaitEvents = [&]
        {
            const auto Limit = lr::Clock::now() + 2s;
            while (lr::Clock::now() < Limit)
            {
                {
                    std::scoped_lock Guard(RelMutex);
                    if (Events.size() >= 3)
                    {
                        return true;
                    }
                }
                std::this_thread::sleep_for(1ms);
            }
            return false;
        };
        Check(WaitEvents(), "L1.3 missing button/key/release sequence");
        {
            std::scoped_lock Guard(RelMutex);
            Check(Events[0].Kind == lr::InputKind::Button && Events[0].B == 1 &&
                    Events[1].Kind == lr::InputKind::Key && Events[1].B == 1 &&
                    Events[2].Kind == lr::InputKind::Release,
                "L1.3 ordered discrete input violated");
        }
        RelClient.Close();
        RelHost.Close();
    }
    CheckMoveEpochOrdering();
    std::cout << "6 callback close sequences passed\n";
    std::cout << "24 loopback edges under 12 loss patterns, fallback, recovery and peer departure passed\n";
    std::cout << "750 ms fast input expiration and recovery passed\n";
    return 0;
}
catch (const std::exception& Error)
{
    std::cerr << Error.what() << '\n';
    return 1;
}
