/** @file
 * @brief 对照旧版大帧分块忙等与实际发送线程的等待实现。只使用本机回环 UDP。
 */
#include <media/detail/DirectPacer.hpp>
#include <media/detail/InputRetries.hpp>
#include <media/detail/WinThreadPolicy.hpp>

#include <algorithm>
#include <array>
#include <deque>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace
{
    using Transport = lr::media::DirectLanTransport;
    using Clock = lr::Clock;
    using Delay = std::chrono::microseconds;

    /** @brief 用独立 FIFO 逐项比对序号回绕、重复确认、漏号和容量覆盖，包含乱序确认。 */
    auto CheckInputRing()
        -> void
    {
        using Queue = lr::media::detail::InputRetries<32>;
        Queue Pending;
        Queue::Batch Due;
        std::mt19937 Random(0x415235u);
        std::deque<std::pair<std::uint32_t, Queue::Packet>> Model;
        auto Sequence = std::uint32_t{0xffffffc0u};
        for (unsigned Round = 0; Round < 256; ++Round)
        {
            for (unsigned Step = 0; Step < 256; ++Step)
            {
                ++Sequence;
                const bool Ordered = Round % 2 == 0;
                const bool Fail = !Ordered && Random() % 9 == 0;
                const auto Seq = !Ordered && Step % 19 == 0 ? Sequence - 1u : Sequence;
                Queue::Packet Bytes{};
                Bytes[0] = static_cast<std::uint8_t>(Step);
                Bytes[1] = static_cast<std::uint8_t>(Round);
                const auto Result = Pending.Send(Seq, Bytes, [Fail](const auto&) { return !Fail; });
                if (Result.Sent == Fail) throw std::runtime_error("input queue write mismatch");
                if (Fail) continue;
                if (Model.size() == Queue::Capacity) Model.pop_front();
                Model.emplace_back(Seq, Bytes);
                if (Step < 64 || Step % 4 == 0) continue;
                const auto Ack = Ordered ? Model.front().first : Sequence - Random() % 96;
                Pending.Acknowledge(Ack);
                Pending.Acknowledge(Ack);
                std::erase_if(Model, [Ack](const auto& Item) { return Item.first == Ack; });
            }
            Pending.Collect(Clock::now() + std::chrono::seconds(1), true, Due);
            if (Due.Count != Model.size()) throw std::runtime_error("input ring size mismatch");
            for (unsigned I = 0; I < Due.Count; ++I)
                if (Due.Packets[I] != Model[I].second) throw std::runtime_error("input ring order mismatch");
            Model.clear();
            Pending.Clear();
        }
        std::cout << "PASS 65536 input writes, wraparound, duplicate and out-of-order ACKs\n";
    }

    /** @brief 只测可靠输入的登记、加锁与确认。每次首发回调检查编号，不向网络写入。 */
    auto InputCost(unsigned Depth)
        -> void
    {
        using Queue = lr::media::detail::InputRetries<32>;
        Queue Pending;
        Queue::Packet Payload{};
        std::array<double, 101> Samples{};
        constexpr unsigned Count = 8192;
        std::uint32_t Sequence = 0;
        for (unsigned Round = 0; Round < Samples.size() + 5; ++Round)
        {
            const auto Start = Clock::now();
            for (unsigned I = 0; I < Count; ++I)
            {
                ++Sequence;
                Payload[0] = static_cast<std::uint8_t>(Sequence);
                const auto Sent = Pending.Send(Sequence, Payload,
                    [Sequence](const auto& Packet) { return Packet.front() == static_cast<std::uint8_t>(Sequence); });
                if (!Sent.Sent) throw std::runtime_error("failed to register input");
                if (Sequence >= Depth) Pending.Acknowledge(Sequence - Depth + 1);
            }
            const auto Elapsed = std::chrono::duration<double, std::nano>(Clock::now() - Start).count();
            if (Round >= 5) Samples[Round - 5] = Elapsed / Count;
        }
        Queue::Batch Remaining;
        Pending.Collect(Clock::now() + std::chrono::seconds(1), true, Remaining);
        if (Remaining.Count + 1 != Depth) throw std::runtime_error("wrong queue size");
        for (unsigned I = 0; I < Remaining.Count; ++I)
        {
            const auto Expected = static_cast<std::uint8_t>(Sequence - Depth + 2 + I);
            if (Remaining.Packets[I][0] != Expected) throw std::runtime_error("wrong retry order");
        }
        std::ranges::sort(Samples);
        std::cout << "ns,input-" << Depth << ',' << Count << ',' << Samples.size() << ',' << Samples[50]
                  << ',' << Samples[95] << ',' << Sequence << '\n';
    }

    [[nodiscard]] auto ThreadCycles() -> ULONG64
    {
        ULONG64 Value{};
        if (!QueryThreadCycleTime(GetCurrentThread(), &Value)) throw std::runtime_error("missing cycle count");
        return Value;
    }

    auto TimedWait(Transport& Host, Transport& Viewer, unsigned Count, bool Legacy)
        -> void
    {
        std::stop_source Stop;
        std::atomic_bool Stopping = false;
        std::vector<double> Times;
        Times.reserve(Count);
        lr::AssembledVideoFrame Received;
        static std::uint32_t Sequence = 0;
        lr::Bytes Payload(32008, 0x53);
        ULONG64 Cycles = 0;
        unsigned Polls = 0;
        const auto Receive = [&](unsigned Limit) { ++Polls; Host.PollControl(Limit); };
        for (unsigned Index = 0; Index < Count; ++Index)
        {
            Payload[0] = static_cast<std::uint8_t>(Index);
            ++Sequence;
            if (!Host.SendVideoFrame(Sequence, Payload, false, Sequence, 12))
                throw std::runtime_error("chunk not sent");
            const auto StartCycles = ThreadCycles();
            const auto Due = Clock::now() + Delay(400);
            if (Legacy)
            {
                Receive(8);
                while (Clock::now() < Due && !Stop.stop_requested() && !Stopping.load(std::memory_order_acquire))
                {
                    Receive(4);
                    SwitchToThread();
                }
            }
            else
            {
                lr::media::detail::PaceDirectChunk(Due, Stop.get_token(), Stopping, Receive);
            }
            const auto Elapsed = std::chrono::duration<double, std::micro>(Clock::now() - Due).count();
            Cycles += ThreadCycles() - StartCycles;
            if (Elapsed < 0) throw std::runtime_error("early chunk release");
            Times.push_back(400.0 + Elapsed);
            const auto Deadline = Clock::now() + std::chrono::seconds(1);
            while (!Viewer.PollVideoFrameInto(Received) && Clock::now() < Deadline)
                (void)Viewer.WaitReadableOrEvent(nullptr, 1);
            if (Received.FrameId != Sequence || Received.Payload != Payload)
                throw std::runtime_error("chunk delivery mismatch");
        }
        if (!Legacy && (Polls < Count || Polls > Count * 16)) throw std::runtime_error("wrong poll budget");
        std::ranges::sort(Times);
        std::cout << "pacing," << (Legacy ? "before" : "after") << ',' << Count << ',' << Cycles / Count
                  << ',' << Times[Count / 2] << ',' << Times[(Count * 95 - 1) / 100]
                  << ',' << static_cast<double>(Polls) / Count << '\n';
    }
}

auto main(int Count, char** Arguments) -> int
try
{
    const bool Check = Count == 2 && std::string_view(Arguments[1]) == "--check";
    if (Count == 2 && std::string_view(Arguments[1]) == "--input")
    {
        std::cout << "unit,case,batch,samples,p50,p95,checksum\n";
        for (const unsigned Depth : {1u, 8u, 32u, 64u}) InputCost(Depth);
        return 0;
    }
    if (!Check && Count != 1) throw std::runtime_error("unexpected arguments");
    const lr::media::ScopedHighResTimer Timer;
    const lr::media::detail::ScopedMmcssPriority Priority(L"Games", L"Pro Audio");
    const auto Loopback = *lr::IPv4::Parse("127.0.0.1");
    const Transport::SessionKey Key{};
    Transport Host(Loopback, 0, Key, true), Viewer(Loopback, 0, Key, false);
    Host.SetPeer({Loopback, Viewer.LocalPort()});
    Viewer.SetPeer({Loopback, Host.LocalPort()});
    if (!Viewer.SendKeyframeRequest()) throw std::runtime_error("control request failed");
    std::cout << "type,version,count,cycles_per_wait,p50_us,p95_us,polls_per_wait\n";
    TimedWait(Host, Viewer, 10, false);
    if (!Host.ConsumeKeyframeRequest()) throw std::runtime_error("pending request not serviced");
    std::stop_source Cancel;
    std::atomic_bool Stopping = false;
    unsigned Calls = 0;
    lr::media::detail::PaceDirectChunk(Clock::now() + std::chrono::seconds(1), Cancel.get_token(), Stopping,
        [&](unsigned) { if (++Calls == 2) Cancel.request_stop(); });
    if (Calls != 2) throw std::runtime_error("pacing ignored stop request");
    if (Check)
    {
        CheckInputRing();
        return 0;
    }
    for (unsigned Pair = 0; Pair < 8; ++Pair)
    {
        TimedWait(Host, Viewer, 320, Pair % 2 == 0);
        TimedWait(Host, Viewer, 320, Pair % 2 != 0);
    }
    return 0;
}
catch (const std::exception& Error)
{
    std::cerr << Error.what() << '\n';
    return 1;
}
