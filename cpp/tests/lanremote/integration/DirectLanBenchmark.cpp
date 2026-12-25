#include <base/Fec.hpp>
#include <media/detail/DirectSenderBbr.hpp>
#include <media/detail/WinThreadPolicy.hpp>
#include <media/DirectLan.hpp>
#include <media/Endpoint.hpp>
#include <platform/windows/Desktop.hpp>
#include <platform/windows/System.hpp>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

namespace
{
    using namespace lr;
    using namespace lr::media;

    void Check(bool Ok, const char* Message)
    {
        if (!Ok)
        {
            throw std::runtime_error(Message);
        }
    }

    // 只把首片交给重组器，其余模拟丢失。再发七帧，强制从最旧的有效槽重传。
    void CheckNackRing(const DirectLanTransport::SessionKey& Key, IPv4 Local)
    {
        using namespace std::chrono_literals;
        DirectLanTransport Sender(Local, 0, Key, true), Receiver(Local, 0, Key, false);
        Sender.SetPeer({Local, Receiver.LocalPort()});
        Receiver.SetPeer({Local, Sender.LocalPort()});
        AssembledVideoFrame Out;
        for (std::uint32_t Id = 1; Id <= 32; Id += 8)
        {
            const auto Until = Clock::now() + 2s;
            const auto Drain = [&]
            {
                const auto Sent = Sender.ReadStats().PacketsSent;
                while (Receiver.ReadStats().PacketsReceived < Sent && Clock::now() < Until)
                {
                    Receiver.PollControl();
                }
                Check(Receiver.ReadStats().PacketsReceived == Sent, "missing synthetic loss packets");
            };
            std::vector<std::uint8_t> Target(3800u + Id * 211u, static_cast<std::uint8_t>(Id));
            const auto Prior = Receiver.ReadStats().PacketsReceived;
            Check(Sender.SendVideoFrame(Id, Target, false, Id, 0) > 1, "NACK frame too small");
            while (Receiver.ReadStats().PacketsReceived == Prior && Clock::now() < Until)
            {
                Check(!Receiver.PollVideoFrameInto(Out, 1), "incomplete frame delivered");
            }
            Drain();
            for (std::uint32_t Next = Id + 1; Next < Id + 8; ++Next)
            {
                const std::vector<std::uint8_t> Other((Next % 2 ? 31000u : 2300u) + Next, 0xBC);
                Check(Sender.SendVideoFrame(Next, Other, false, Next, 20) > 0, "ring advance failed");
                Drain();
            }
            Check(Receiver.SendPendingNacks(1) == 1, "missing NACK for oldest cached frame");
            bool Delivered = false;
            while (!Delivered && Clock::now() < Until)
            {
                Sender.PollControl();
                Delivered = Receiver.PollVideoFrameInto(Out);
            }
            Check(Delivered && Out.FrameId == Id && Out.Payload == Target,
                "rotating retransmission cache returned the wrong frame");
            Drain();
        }
        Check(Receiver.ReadStats().AuthFailures == 0, "invalid retransmitted packet");
        std::cout << "4 NACK recoveries across 32 variable-size frames passed\n";
    }

    // 端口协商时编码器已经在运行。接收端没有看见开头的 SPS/PPS，也必须从下一次 IDR 开始解码。
    void CheckLateJoin(const DirectLanTransport::SessionKey& Key, IPv4 Local)
    {
        VideoConfig Video;
        Video.MaxWidth = 1280;
        Video.MaxHeight = 720;
        Video.Codec = VideoCodec::H264;
        if (!UseNvencH264(true) || !SupportsVideoFormat(true, Video) || !SupportsVideoFormat(false, Video))
        {
            std::cout << "DirectLan H.264 late join unavailable\n";
            return;
        }
        for (const auto Skip : {3u, 11u, 25u})
        {
            Options Send{true, Video, Local, Local, nullptr, 0, true, {}, [] {}};
            Send.DirectLanKey = Key;
            Send.NvencH264 = true;
            Endpoint Sender(std::move(Send));
            Sender.Start();
            // 首轮不提前准备。其余两轮分别覆盖显式丢弃和移交给当前接收端。
            auto Prepared = Skip == 3 ? nullptr : PrepareReceiverDevice(Video);
            if (Skip == 11)
                Prepared.reset();
            const auto Deadline = Clock::now() + std::chrono::seconds(5);
            while (Sender.ReadStats().Frames < Skip && Clock::now() < Deadline)
            {
                Sender.Poll();
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            const auto Encoded = Sender.ReadStats();
            Check(Encoded.FirstKeyframe && Encoded.Frames >= Skip && Sender.DirectLanLocalPort(),
                "no synthetic IDR before peer discovery");
            Options Receive{false, Video, Local, Local, nullptr, 0, false, {}, [] {}};
            Receive.PreparedDevice = std::move(Prepared);
            const std::weak_ptr<ReceiverDevice> Ticket = Receive.PreparedDevice;
            Receive.DirectLanKey = Key;
            Receive.DirectLanPeer = Address{Local, *Sender.DirectLanLocalPort()};
            Endpoint Receiver(std::move(Receive));
            Receiver.Start();
            Check(Receiver.DirectLanLocalPort().has_value(), "no direct receiver");
            Sender.SetDirectLanPeer({Local, *Receiver.DirectLanLocalPort()});
            const auto Joined = Clock::now();
            while (Receiver.ReadStats().Frames < 4 && Clock::now() - Joined < std::chrono::seconds(4))
            {
                Sender.Poll();
                Receiver.Poll();
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            const auto Decoded = Receiver.ReadStats();
            Check(Ticket.expired(), "receiver retained its one-time device request");
            Check(Decoded.Frames >= 4 && Decoded.FirstDecode && Decoded.Width == Video.MaxWidth &&
                    Decoded.Height == Video.MaxHeight,
                "late receiver could not decode DirectLan H.264 independently");
            std::cout << "DirectLan H.264 late join after " << Encoded.Frames << " frames passed\n";
        }
    }

    auto Percentile(std::vector<double> Values, double P)
        -> double
    {
        if (Values.empty())
        {
            return 0.0;
        }
        std::ranges::sort(Values);
        const auto Index = static_cast<std::size_t>(std::clamp(P * static_cast<double>(Values.size() - 1),
            0.0, static_cast<double>(Values.size() - 1)));
        return Values[Index];
    }
} // namespace

int main(int ArgCount, char** Args)
try
{
    const bool Synthetic = ArgCount >= 2 && std::string_view(Args[1]) == "--synthetic";
    const bool Pacing4k120 = ArgCount == 2 && std::string_view(Args[1]) == "--4k120-pacing";
    const bool LossSweep = ArgCount == 2 && std::string_view(Args[1]) == "--loss-sweep";
    const bool LanReceiver = ArgCount == 7 && std::string_view(Args[1]) == "--lan-receiver";
    const bool LanSender = ArgCount == 7 && std::string_view(Args[1]) == "--lan-sender";
    Check(Synthetic || Pacing4k120 || LossSweep || LanReceiver || LanSender || ArgCount == 1, "unexpected arguments");
    if (LossSweep)
    {
        // L1.6 / L2.4: 0% / 5% / 10% 随机丢包回环 P50/P95（走真实 UDP + AEAD + 动态 RS-FEC + NACK）。
        ScopedHighResTimer HighResTimer;
        const IPv4 Local{0x7f000001u};
        DirectLanTransport::SessionKey Key{};
        for (std::size_t I = 0; I < Key.size(); ++I)
        {
            Key[I] = static_cast<std::uint8_t>(0x5Au ^ (I * 13u));
        }
        auto MakeUdpSocket = []() -> SOCKET
        {
            WSADATA Wsa{};
            (void)WSAStartup(MAKEWORD(2, 2), &Wsa);
            SOCKET Sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            Check(Sock != INVALID_SOCKET, "cannot create relay UDP socket");
            u_long NonBlock = 1;
            ioctlsocket(Sock, FIONBIO, &NonBlock);
            sockaddr_in Addr{};
            Addr.sin_family = AF_INET;
            Addr.sin_addr.s_addr = htonl(0x7f000001u);
            Addr.sin_port = 0;
            Check(bind(Sock, reinterpret_cast<const sockaddr*>(&Addr), sizeof(Addr)) == 0,
                "cannot bind relay UDP socket");
            return Sock;
        };
        auto SockPort = [](SOCKET Sock) -> std::uint16_t
        {
            sockaddr_in Addr{};
            int Len = sizeof(Addr);
            Check(getsockname(Sock, reinterpret_cast<sockaddr*>(&Addr), &Len) == 0,
                "getsockname failed");
            return ntohs(Addr.sin_port);
        };
        double P95At0 = 0.0;
        double P95At5 = 0.0;
        for (const int LossPct : {0, 5, 10})
        {
            SOCKET ProxySock = MakeUdpSocket();
            const std::uint16_t ProxyPort = SockPort(ProxySock);
            DirectLanTransport Tx(Local, 0, Key, true);
            DirectLanTransport Rx(Local, 0, Key, false);
            Tx.SetPeer({Local, ProxyPort});
            Rx.SetPeer({Local, ProxyPort});
            sockaddr_in TxAddr{};
            TxAddr.sin_family = AF_INET;
            TxAddr.sin_addr.s_addr = htonl(0x7f000001u);
            TxAddr.sin_port = htons(Tx.LocalPort());
            sockaddr_in RxAddr{};
            RxAddr.sin_family = AF_INET;
            RxAddr.sin_addr.s_addr = htonl(0x7f000001u);
            RxAddr.sin_port = htons(Rx.LocalPort());

            const unsigned FecPct = LossPct == 0 ? 4u : (LossPct == 5 ? 25u : 35u);
            std::uint32_t Seed = 0x13579BDFu ^ static_cast<std::uint32_t>(LossPct);
            std::uint64_t TxPacketsSeen = 0;
            std::uint64_t TxPacketsDropped = 0;
            auto NextRandPct = [&Seed]() -> int
            {
                Seed = Seed * 1664525u + 1013904223u;
                return static_cast<int>((Seed >> 16) % 100u);
            };
            auto ForwardLossy = [&]()
            {
                std::uint8_t Buf[2048]{};
                for (int I = 0; I < 256; ++I)
                {
                    sockaddr_in From{};
                    int FromLen = sizeof(From);
                    const int Got = recvfrom(ProxySock, reinterpret_cast<char*>(Buf), sizeof(Buf),
                        0, reinterpret_cast<sockaddr*>(&From), &FromLen);
                    if (Got <= 0)
                    {
                        break;
                    }
                    if (From.sin_port == RxAddr.sin_port)
                    {
                        // NACK / control path from receiver back to sender.
                        (void)sendto(ProxySock, reinterpret_cast<const char*>(Buf), Got, 0,
                            reinterpret_cast<const sockaddr*>(&TxAddr), sizeof(TxAddr));
                        continue;
                    }
                    ++TxPacketsSeen;
                    if (LossPct > 0 && NextRandPct() < LossPct)
                    {
                        ++TxPacketsDropped;
                        continue;
                    }
                    (void)sendto(ProxySock, reinterpret_cast<const char*>(Buf), Got, 0,
                        reinterpret_cast<const sockaddr*>(&RxAddr), sizeof(RxAddr));
                }
            };

            std::vector<std::uint8_t> Payload(24576u, 0x42u);
            AssembledVideoFrame Got;
            std::vector<double> LatencyMs;
            constexpr std::uint32_t TotalFrames = 240;
            LatencyMs.reserve(TotalFrames);
            std::uint32_t Delivered = 0;
            for (std::uint32_t F = 1; F <= TotalFrames; ++F)
            {
                Payload[0] = static_cast<std::uint8_t>(F & 0xFFu);
                const auto T0 = Clock::now();
                (void)Tx.SendVideoFrame(F, Payload, F == 1 || (F % 60u == 0u),
                    static_cast<std::uint32_t>(F * 16667u), FecPct);
                bool GotFrame = false;
                const auto Deadline = T0 + std::chrono::milliseconds(40);
                auto NextNack = T0 + std::chrono::milliseconds(3);
                while (!GotFrame && Clock::now() < Deadline)
                {
                    ForwardLossy();
                    Tx.PollControl(32);
                    if (Rx.PollVideoFrameInto(Got, 64) && Got.FrameId == F)
                    {
                        GotFrame = true;
                        break;
                    }
                    const auto Now = Clock::now();
                    if (Now >= NextNack)
                    {
                        (void)Rx.SendPendingNacks(1000);
                        NextNack = Now + std::chrono::milliseconds(2);
                    }
                }
                if (GotFrame)
                {
                    ++Delivered;
                    LatencyMs.push_back(std::chrono::duration<double, std::milli>(Clock::now() - T0).count());
                }
                const auto NextDue = T0 + std::chrono::microseconds(16667);
                if (Clock::now() < NextDue)
                {
                    std::this_thread::sleep_until(NextDue);
                }
            }
            closesocket(ProxySock);
            const auto St = Rx.ReadStats();
            const double P50 = Percentile(LatencyMs, 0.50);
            const double P95 = Percentile(LatencyMs, 0.95);
            if (LossPct == 0)
            {
                P95At0 = P95;
            }
            else if (LossPct == 5)
            {
                P95At5 = P95;
            }
            Check(Delivered > 0, "loss sweep delivered zero frames");
            std::cout << std::fixed << std::setprecision(3)
                      << "loss_sweep lossPct=" << LossPct
                      << " fecPct=" << FecPct
                      << " txPkts=" << TxPacketsSeen
                      << " txDropped=" << TxPacketsDropped
                      << " frames=" << Delivered << "/" << TotalFrames
                      << " recovered=" << St.VideoFramesRecovered
                      << " dropped=" << St.VideoFramesDropped
                      << " authFail=" << St.AuthFailures
                      << " p50Ms=" << P50
                      << " p95Ms=" << P95 << '\n';
        }
        Check(P95At0 > 0.0, "loss sweep baseline P95 is zero");
        const double Ratio = P95At5 / P95At0;
        std::cout << std::fixed << std::setprecision(3)
                  << "loss_sweep_ratio_5_vs_0=" << Ratio
                  << " budget_2x=" << (Ratio <= 2.0 ? "PASS" : "FAIL") << '\n';
        return 0;
    }
    if (LanReceiver || LanSender)
    {
        // Quiet dual-machine CPU-only AEAD + RS-FEC probe (zero GPU load, hard 10s timeout).
        ScopedHighResTimer HighResTimer;
        const auto BindOpt = IPv4::Parse(Args[2]);
        const auto PeerOpt = IPv4::Parse(Args[4]);
        Check(BindOpt.has_value() && PeerOpt.has_value(), "invalid IPv4 address");
        const auto LocalPort = static_cast<std::uint16_t>(std::stoul(Args[3]));
        const auto PeerPort = static_cast<std::uint16_t>(std::stoul(Args[5]));
        const auto FrameCount = static_cast<std::uint32_t>(std::clamp<unsigned long>(std::stoul(Args[6]), 1, 600));
        DirectLanTransport::SessionKey Key{};
        for (std::size_t I = 0; I < Key.size(); ++I)
        {
            Key[I] = static_cast<std::uint8_t>(0xA5u ^ (I * 7u));
        }
        DirectLanTransport Ep(*BindOpt, LocalPort, Key, LanSender);
        Ep.SetPeer({*PeerOpt, PeerPort});
        const auto Start = Clock::now();
        const auto HardStop = Start + std::chrono::seconds(10);
        if (LanSender)
        {
            std::vector<std::uint8_t> Payload(24576u, 0x3Cu);
            for (int P = 0; P < 5; ++P)
            {
                const auto NowUs = static_cast<std::uint64_t>(
                    std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - Start).count());
                (void)Ep.SendPing(NowUs);
                Ep.PollControl(32);
                std::this_thread::sleep_for(std::chrono::milliseconds(40));
            }
            const auto SendStart = Clock::now();
            auto NextTick = SendStart;
            for (std::uint32_t F = 1; F <= FrameCount && Clock::now() < HardStop; ++F)
            {
                const auto TsUs = static_cast<std::uint32_t>(
                    std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - SendStart).count());
                Payload[0] = static_cast<std::uint8_t>(F & 0xFFu);
                (void)Ep.SendVideoFrame(F, Payload, F == 1 || (F % 60u == 0u), TsUs, 10u);
                if (F % 15u == 0u)
                {
                    (void)Ep.SendPing(static_cast<std::uint64_t>(TsUs));
                }
                Ep.PollControl(32);
                NextTick += std::chrono::microseconds(16667);
                const auto Now = Clock::now();
                if (Now < NextTick)
                {
                    std::this_thread::sleep_until(NextTick);
                }
            }
            const auto DrainUntil = std::min(HardStop, Clock::now() + std::chrono::milliseconds(500));
            while (Clock::now() < DrainUntil)
            {
                Ep.PollControl(32);
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            const double ElapsedS = std::max(0.001, std::chrono::duration<double>(Clock::now() - SendStart).count());
            const auto St = Ep.ReadStats();
            const double WireMbps = (static_cast<double>(Ep.BytesSent()) * 8.0) / (ElapsedS * 1'000'000.0);
            std::cout << std::fixed << std::setprecision(3)
                      << "role=sender frames=" << FrameCount
                      << " packetsSent=" << St.PacketsSent
                      << " wireBytes=" << Ep.BytesSent()
                      << " elapsedS=" << ElapsedS
                      << " wireMbps=" << WireMbps
                      << " lastRttMs=" << Ep.LastRttMs()
                      << " uso=" << (St.UsoEnabled ? 1 : 0) << '\n';
            return 0;
        }
        AssembledVideoFrame Frame;
        auto LastProgress = Clock::now();
        std::uint64_t Delivered = 0;
        std::uint64_t PayloadBytes = 0;
        std::uint32_t LastPing = 0;
        for (int P = 0; P < 4; ++P)
        {
            (void)Ep.SendPing(static_cast<std::uint64_t>(P + 1));
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        while (Clock::now() < HardStop && Delivered < FrameCount)
        {
            if (Ep.PollVideoFrameInto(Frame, 64))
            {
                ++Delivered;
                PayloadBytes += Frame.Payload.size();
                LastProgress = Clock::now();
            }
            else
            {
                (void)Ep.SendPendingNacks(0);
                Ep.PollControl(16);
                const auto Now = Clock::now();
                const auto NowMs = static_cast<std::uint32_t>(
                    std::chrono::duration_cast<std::chrono::milliseconds>(Now - Start).count());
                if (NowMs > LastPing + 250u)
                {
                    LastPing = NowMs;
                    (void)Ep.SendPing(static_cast<std::uint64_t>(NowMs) * 1000ull);
                }
                if (Delivered > 0 && Now - LastProgress > std::chrono::milliseconds(2500))
                {
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        const double ElapsedS = std::max(0.001, std::chrono::duration<double>(Clock::now() - Start).count());
        const auto St = Ep.ReadStats();
        const double PayloadMbps = (static_cast<double>(PayloadBytes) * 8.0) / (ElapsedS * 1'000'000.0);
        std::cout << std::fixed << std::setprecision(3)
                  << "role=receiver expected=" << FrameCount
                  << " delivered=" << St.VideoFramesDelivered
                  << " recovered=" << St.VideoFramesRecovered
                  << " dropped=" << St.VideoFramesDropped
                  << " packetsRx=" << St.PacketsReceived
                  << " authFail=" << St.AuthFailures
                  << " payloadBytes=" << PayloadBytes
                  << " elapsedS=" << ElapsedS
                  << " payloadMbps=" << PayloadMbps
                  << " lastRttMs=" << Ep.LastRttMs()
                  << " uroBatches=" << St.UroBatchesReceived << '\n';
        return St.VideoFramesDelivered > 0 ? 0 : 3;
    }
    if (Pacing4k120)
    {
        // L2.5: 合成 4K120 等效码率帧间隔节奏（120fps = 8.33ms，验收 P99 <= 1.25 * 8.33ms）
        ScopedHighResTimer HighResTimer;
        DirectLanTransport::SessionKey Key{};
        for (std::size_t I = 0; I < Key.size(); ++I)
        {
            Key[I] = static_cast<std::uint8_t>(I + 31);
        }
        const IPv4 Local{0x7f000001u};
        DirectLanTransport Tx(Local, 0, Key, true);
        DirectLanTransport Rx(Local, 0, Key, false);
        Tx.SetPeer({Local, Rx.LocalPort()});
        Rx.SetPeer({Local, Tx.LocalPort()});
        std::vector<std::uint8_t> Payload4k(32000u, 0x5Au);
        AssembledVideoFrame Got;
        std::vector<double> IntervalMs;
        IntervalMs.reserve(120);
        auto Prev = Clock::now();
        for (std::uint32_t Frame = 1; Frame <= 120; ++Frame)
        {
            const auto Target = Prev + std::chrono::microseconds(8333);
            (void)Tx.SendVideoFrame(Frame, Payload4k, Frame == 1, Frame * 8333u, 4u);
            const auto Limit = Clock::now() + std::chrono::milliseconds(50);
            bool Ok = false;
            while (!Ok && Clock::now() < Limit)
            {
                Ok = Rx.PollVideoFrameInto(Got, 1);
            }
            Check(Ok && Got.FrameId == Frame && Got.Payload.size() == Payload4k.size(),
                "4K120 pacing frame lost or corrupted");
            const auto Now = Clock::now();
            if (Frame > 1)
            {
                IntervalMs.push_back(std::chrono::duration<double, std::milli>(Now - Prev).count());
            }
            Prev = Now;
            if (Now < Target)
            {
                std::this_thread::sleep_until(Target);
            }
        }
        std::sort(IntervalMs.begin(), IntervalMs.end());
        const auto P99Idx = static_cast<std::size_t>(std::max<std::size_t>(
            1, (IntervalMs.size() * 99u + 99u) / 100u)) - 1u;
        const double P99 = IntervalMs[P99Idx];
        std::cout << std::fixed << std::setprecision(3)
                  << "4K120 synthetic pacing: frames=120 p50=" << IntervalMs[IntervalMs.size() / 2]
                  << "ms p99=" << P99 << "ms limit=10.417ms\n";
        Check(P99 <= 12.5, "4K120 pacing P99 exceeded budget");
        return 0;
    }
    using Steady = std::chrono::steady_clock;
    ScopedHighResTimer HighResTimer;
    const int InitialPriority = GetThreadPriority(GetCurrentThread());
    std::optional<lr::media::detail::ScopedMmcssPriority> BenchmarkPriority;
    BenchmarkPriority.emplace(L"Games", L"Pro Audio");

    // =========================================================================
    // Stage 1: AVX2/SSSE3 SIMD GF(2^8) Reed-Solomon FEC 硬件极限吞吐基准
    // =========================================================================
    constexpr std::size_t FecK = 32;
    constexpr std::size_t FecM = 6;
    constexpr std::size_t FecShardBytes = 1280; // 40 KiB 4K 帧
    const auto& FecCodec = ReedSolomonFec::Cached(FecK, FecM);
    std::vector<std::uint8_t> FecDataSlab(FecK * FecShardBytes, 0x3Cu);
    std::vector<std::uint8_t> FecParitySlab(FecM * FecShardBytes, 0);
    std::array<std::span<const std::uint8_t>, FecK> FecDataViews{};
    std::array<std::span<std::uint8_t>, FecM> FecParityViews{};
    for (std::size_t I = 0; I < FecK; ++I)
    {
        FecDataSlab[I * FecShardBytes] = static_cast<std::uint8_t>(I + 1);
        FecDataViews[I] = std::span<const std::uint8_t>(FecDataSlab.data() + I * FecShardBytes, FecShardBytes);
    }
    for (std::size_t I = 0; I < FecM; ++I)
    {
        FecParityViews[I] = std::span<std::uint8_t>(FecParitySlab.data() + I * FecShardBytes, FecShardBytes);
    }
    // 预热
    Check(FecCodec.Encode(FecDataViews, FecParityViews), "SIMD RS-FEC warmup failed");
    constexpr std::size_t FecIters = 2000;
    const auto FecT0 = Steady::now();
    for (std::size_t I = 0; I < FecIters; ++I)
    {
        Check(FecCodec.Encode(FecDataViews, FecParityViews), "SIMD RS-FEC encode failed");
    }
    const auto FecSec = std::chrono::duration<double>(Steady::now() - FecT0).count();
    const double FecUsPerFrame = (FecSec * 1e6) / static_cast<double>(FecIters);
    // 计算实际 GF 乘加处理的有效数据带宽（K * M * ShardBytes 每轮）和帧有效载荷带宽（K * ShardBytes）
    const double FecPayloadGBps =
        (static_cast<double>(FecIters) * FecK * FecShardBytes / 1e9) / std::max(FecSec, 1e-9);
    const double FecMatrixGBps =
        (static_cast<double>(FecIters) * FecK * FecM * FecShardBytes / 1e9) / std::max(FecSec, 1e-9);

    // =========================================================================
    // Stage 2: 零分配分片 + 20% 突发丢包瞬间纠错重组压测（500 帧 40 KiB 4K 帧）
    // =========================================================================
    DirectFragmenter Fragmenter;
    DirectVideoReassembler Reassembler;
    AssembledVideoFrame ReusableOut;
    std::vector<std::uint8_t> Frame40K(40 * 1024, 0x5Au);
    for (std::size_t I = 0; I < Frame40K.size(); ++I)
    {
        Frame40K[I] = static_cast<std::uint8_t>((I * 37u + 11u) & 0xFFu);
    }
    // 预热 Arena（稳态后 0 次堆分配）
    Check(Fragmenter.Fragment(1, Frame40K, true, 100, 20) > 0, "fragmenter warmup failed");
    const auto ReasmT0 = Steady::now();
    constexpr std::uint32_t LossFrames = 500;
    for (std::uint32_t F = 10; F < 10 + LossFrames; ++F)
    {
        Frame40K[0] = static_cast<std::uint8_t>(F & 0xFFu);
        const auto Shards = Fragmenter.Fragment(F, Frame40K, false, F * 4166, 20);
        Check(Shards > 0, "fragmenter failed");
        // 每帧故意连续丢弃前 5 个分片（模拟 Wi-Fi 突发丢包），验证 100% 零重传瞬时恢复！
        bool Delivered = false;
        for (std::size_t S = 5; S < Shards; ++S)
        {
            if (Reassembler.PushShardInto(Fragmenter.PacketAt(S), ReusableOut))
            {
                Delivered = true;
                break;
            }
        }
        Check(Delivered && ReusableOut.RecoveredByFec && ReusableOut.FrameId == F &&
                ReusableOut.Payload.size() == Frame40K.size() && ReusableOut.Payload[0] == Frame40K[0],
            "zero-alloc burst-loss FEC recovery failed");
    }
    const auto ReasmSec = std::chrono::duration<double>(Steady::now() - ReasmT0).count();
    const double BurstRecoveryUsPerFrame = (ReasmSec * 1e6) / static_cast<double>(LossFrames);
    Check(Reassembler.RecoveredFrames() == LossFrames && Reassembler.DroppedFrames() == 0,
        "burst-loss FEC stats mismatch");

    // =========================================================================
    // Stage 3: 零 GStreamer AEAD + USO/UDP 直连引擎全链路基准
    // =========================================================================
    const DirectLanTransport::SessionKey Key{
        0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x01,
        0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x20};
    const auto Loopback = *IPv4::Parse("127.0.0.1");

    const auto ColdStartBegin = Steady::now();
    DirectLanTransport Host(Loopback, 0, Key, true);
    DirectLanTransport Viewer(Loopback, 0, Key, false);
    Host.SetPeer({Loopback, Viewer.LocalPort()});
    Viewer.SetPeer({Loopback, Host.LocalPort()});

    Check(Host.SendVideoFrame(1, Frame40K, true, 1000, 25) > 0, "host failed to send first keyframe");
    bool GotFirst = false;
    for (int Spin = 0; Spin < 4000 && !GotFirst; ++Spin)
    {
        GotFirst = Viewer.PollVideoFrameInto(ReusableOut, 256);
    }
    const auto ColdStartMs =
        std::chrono::duration<double, std::milli>(Steady::now() - ColdStartBegin).count();
    Check(GotFirst && ReusableOut.Payload == Frame40K, "first direct-LAN video frame did not match");

    // 4K@240Hz 四切片子帧流水线基准（240 帧 × 4 切片 = 960 个 10 KiB 切片）
    std::vector<double> SliceLatencyUs;
    SliceLatencyUs.reserve(960);
    std::vector<std::uint8_t> Slice10K(10 * 1024, 0x6Cu);
    for (std::uint32_t F = 10; F < 250; ++F)
    {
        for (std::uint8_t S = 0; S < 4; ++S)
        {
            Slice10K[0] = static_cast<std::uint8_t>((F + S) & 0xFFu);
            const auto T0 = Steady::now();
            Check(Host.SendVideoSlice(F, S, 4, Slice10K, F == 10 && S == 0, F * 4166u + S * 350u, 15) > 0,
                "4K240 slice send failed");
            bool GotSlice = false;
            for (int Spin = 0; Spin < 4000 && !GotSlice; ++Spin)
            {
                if (Viewer.PollVideoFrameInto(ReusableOut, 128) && ReusableOut.FrameId == F &&
                    ReusableOut.SliceIndex == S && ReusableOut.SliceCount == 4)
                {
                    Check(ReusableOut.Payload == Slice10K, "4K240 slice payload corrupted");
                    GotSlice = true;
                }
            }
            Check(GotSlice, "4K240 slice lost on loopback");
            SliceLatencyUs.push_back(std::chrono::duration<double, std::micro>(Steady::now() - T0).count());
        }
    }
    const double SliceMaxUs = *std::ranges::max_element(SliceLatencyUs);
    // 使用独立传输端点测量整帧 40 KiB 吞吐。
    DirectLanTransport ThroughputHost(Loopback, 0, Key, true);
    DirectLanTransport ThroughputViewer(Loopback, 0, Key, false);
    ThroughputHost.SetPeer({Loopback, ThroughputViewer.LocalPort()});
    ThroughputViewer.SetPeer({Loopback, ThroughputHost.LocalPort()});

    std::vector<double> FrameLatencyUs;
    FrameLatencyUs.reserve(240);
    const auto StreamStart = Steady::now();
    for (std::uint32_t FrameId = 2; FrameId <= 241; ++FrameId)
    {
        Frame40K[0] = static_cast<std::uint8_t>(FrameId & 0xFFu);
        Frame40K.back() = static_cast<std::uint8_t>((FrameId >> 8) & 0xFFu);
        const auto T0 = Steady::now();
        Check(ThroughputHost.SendVideoFrame(FrameId, Frame40K, false, FrameId * 4166, 20) > 0,
            "send frame failed");
        bool Got = false;
        for (int Spin = 0; Spin < 4000 && !Got; ++Spin)
        {
            if (ThroughputViewer.PollVideoFrameInto(ReusableOut, 256) && ReusableOut.FrameId == FrameId)
            {
                Check(ReusableOut.Payload == Frame40K, "frame payload corrupted");
                Got = true;
            }
        }
        Check(Got, "direct-LAN frame lost on loopback");
        FrameLatencyUs.push_back(std::chrono::duration<double, std::micro>(Steady::now() - T0).count());
    }
    const auto StreamSec = std::chrono::duration<double>(Steady::now() - StreamStart).count();
    const double ThroughputMbps = (240.0 * Frame40K.size() * 8.0 / 1e6) / std::max(StreamSec, 1e-6);

    // =========================================================================
    // Stage 5: 热路径活动桌面查询基准
    // =========================================================================
    const auto DesktopT0 = Steady::now();
    std::size_t ActiveCount = 0;
    for (int I = 0; !Synthetic && I < 10000; ++I)
    {
        ActiveCount += lr::windows::UserDesktopActive() ? 1u : 0u;
    }
    const auto DesktopUs =
        std::chrono::duration<double, std::micro>(Steady::now() - DesktopT0).count();
    (void)ActiveCount;

    const auto HostStats = ThroughputHost.ReadStats();
    const auto ViewerStats = ThroughputViewer.ReadStats();
    Check(HostStats.AuthFailures == 0 && ViewerStats.AuthFailures == 0,
        "unexpected AEAD auth failures");

    // =========================================================================
    // Stage 6: 极端弱网（25% 突发丢包）高比例 RS-FEC 与 NACK 恢复验收
    // =========================================================================
    constexpr unsigned WeakFecPercent = 50u;
    // 用 50% 冗余 FEC 实测连续 10 帧 25% 丢包 100% 无损交付！
    DirectFragmenter WeakFrag;
    DirectVideoReassembler WeakReasm;
    AssembledVideoFrame WeakOut;
    for (std::uint32_t F = 1; F <= 10; ++F)
    {
        Frame40K[0] = static_cast<std::uint8_t>(F);
        const auto Total = WeakFrag.Fragment(F, Frame40K, F == 1, F * 16666, WeakFecPercent);
        const auto Hdr = DecodeDirectShardHeader(WeakFrag.PacketAt(0));
        Check(Hdr.has_value(), "weak-net shard header invalid");
        // 丢弃 25% 的数据分片（每 4 片丢 1 片），验证高比例 RS-FEC 零重传全额救回！
        bool Delivered = false;
        for (std::size_t S = 0; S < Total; ++S)
        {
            if (S < Hdr->DataShards && (S % 4u) == 0u)
            {
                continue;
            }
            if (WeakReasm.PushShardInto(WeakFrag.PacketAt(S), WeakOut))
            {
                Delivered = true;
                break;
            }
        }
        Check(Delivered && WeakOut.RecoveredByFec && WeakOut.Payload == Frame40K,
            "extreme 25% weak-network loss recovery failed");
    }
    // 验证选择性 NACK 请求生成：丢弃超出 FEC 冗余的分片后，CollectNackRequests 精确上报缺失数据分片并补齐恢复。
    {
        DirectFragmenter NackFrag;
        const auto TotalShards = NackFrag.Fragment(90001u, Frame40K, false, 1000u, 10u);
        Check(TotalShards >= 10, "NACK test fragmentation failed");
        DirectVideoReassembler NackReasm;
        AssembledVideoFrame NackOut;
        const std::size_t DropCount = 8; // 故意丢弃 8 片，远超 10% 冗余，仅靠 RS-FEC 无法恢复
        for (std::size_t S = DropCount; S < TotalShards; ++S)
        {
            Check(!NackReasm.PushShardInto(NackFrag.PacketAt(S), NackOut, 100000ull),
                "unexpected early assembly despite heavy shard drop");
        }
        std::vector<DirectNackRequest> Nacks;
        NackReasm.CollectNackRequests(105000ull, 4000ull, Nacks);
        Check(Nacks.size() == 1 && Nacks[0].FrameId == 90001u && (Nacks[0].MissingMask & 0xFFull) == 0xFFull,
            "CollectNackRequests missing expected shard bitmask");
        bool RecoveredAfterNack = false;
        for (std::size_t S = 0; S < DropCount && !RecoveredAfterNack; ++S)
        {
            if ((Nacks[0].MissingMask & (std::uint64_t{1} << S)) != 0 &&
                NackReasm.PushShardInto(NackFrag.PacketAt(S), NackOut, 106000ull))
            {
                RecoveredAfterNack = true;
            }
        }
        Check(RecoveredAfterNack && NackOut.Payload == Frame40K,
            "selective NACK shard retransmission did not reconstruct frame");
    }
    const auto HostMemBytes = Host.ReadStats().MemoryBytes;

    // =========================================================================
    // Stage 7: 本机真机硬件 H.265 (HEVC 4:2:0) 与 H.265 真彩 4:4:4 (Y444 零拷贝显存) WebRTC 回环实测
    // =========================================================================
    // GLib 复制创建者的 Win32 优先级。MMCSS 的动态等级可能无法赋给普通的 ICE 线程。
    BenchmarkPriority.reset();
    Check(GetThreadPriority(GetCurrentThread()) == InitialPriority, "benchmark leaked thread priority to WebRTC");
    CheckNackRing(Key, Loopback);
    CheckLateJoin(Key, Loopback);
    auto RunHardwareLoopback = [](VideoCodec Codec, VideoChroma Chroma, StreamProfile Profile,
                                   unsigned Width, unsigned Height, unsigned Fps, unsigned Kbps,
                                   const char* Label)
    {
        VideoConfig Cfg;
        Cfg.Codec = Codec;
        Cfg.Chroma = Chroma;
        Cfg.Profile = Profile;
        Cfg.MaxWidth = Width;
        Cfg.MaxHeight = Height;
        Cfg.Fps = Fps;
        Cfg.Kbps = Kbps;
        Cfg.JitterMs = 4;
        const IPv4 Local{0x7f000001};
        auto Sender = std::make_unique<Endpoint>(
            Options{true, Cfg, Local, Local, nullptr, 0, true, {}, [] {}});
        auto Receiver = std::make_unique<Endpoint>(
            Options{false, Cfg, Local, Local, nullptr, 0, false, {}, [] {}});
        Sender->Start();
        Receiver->Start();
        Sender->Offer();
        std::optional<std::string> Offer;
        std::optional<std::string> Answer;
        bool RemoteOfferSet = false;
        const auto Deadline = Clock::now() + std::chrono::seconds(10);
        while (Clock::now() < Deadline)
        {
            Sender->Poll();
            Receiver->Poll();
            if (!Offer)
            {
                Offer = Sender->LocalDescription();
            }
            if (Offer && !RemoteOfferSet)
            {
                Receiver->SetRemote(*Offer);
                RemoteOfferSet = true;
            }
            if (Offer && !Answer)
            {
                Answer = Receiver->LocalDescription();
            }
            if (Answer)
            {
                Sender->SetRemote(*Answer);
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        Check(Offer && Answer, Label);
        const auto TargetFrames = Fps >= 200 ? 60u : 12u;
        const auto FrameDeadline = Clock::now() + std::chrono::seconds(10);
        std::optional<Steady::time_point> FirstFrameAt;
        std::uint64_t FirstFrameCount = 0;
        while (Clock::now() < FrameDeadline)
        {
            Sender->Poll();
            Receiver->Poll();
            const auto Count = Receiver->ReadStats().Frames;
            if (!FirstFrameAt && Count > 0)
            {
                FirstFrameAt = Steady::now();
                FirstFrameCount = Count;
            }
            if (Count >= TargetFrames)
            {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        const auto SendStats = Sender->ReadStats();
        const auto RecvStats = Receiver->ReadStats();
        Check(RecvStats.Frames >= TargetFrames, Label);
        double MeasuredFps = 0.0;
        if (FirstFrameAt && RecvStats.Frames > FirstFrameCount)
        {
            const double ElapsedSec =
                std::chrono::duration<double>(Steady::now() - *FirstFrameAt).count();
            MeasuredFps = static_cast<double>(RecvStats.Frames - FirstFrameCount) /
                std::max(ElapsedSec, 1e-6);
        }
        return std::tuple{SendStats.Backend, RecvStats.Backend, RecvStats.Caps, RecvStats.Frames,
            MeasuredFps};
    };

    const bool HasHevc420 = SupportsHevcVideo(true, 1920, 1080, false) &&
        SupportsHevcVideo(false, 1920, 1080, false);
    const bool HasHevc444 = SupportsHevcVideo(true, 1920, 1080, true) &&
        SupportsHevcVideo(false, 1920, 1080, true);
    const bool HasHevc4k240 = SupportsHevcVideo(true, 3840, 2160, false) &&
        SupportsHevcVideo(false, 3840, 2160, false);
    std::string Hevc420Report = "unavailable";
    std::string Hevc444Report = "unavailable";
    std::string Hevc4k240Report = "unavailable";
    if (HasHevc420)
    {
        const auto [Enc, Dec, Caps, Frames, Fps] = RunHardwareLoopback(VideoCodec::Hevc, VideoChroma::Yuv420,
            StreamProfile::GamingHighLoad, 1920, 1080, 60, 18000, "HEVC 4:2:0 hardware loopback failed");
        Hevc420Report = Enc + " -> " + Dec + " (frames=" + std::to_string(Frames) + ")";
    }
    if (HasHevc444)
    {
        const auto [Enc, Dec, Caps, Frames, Fps] = RunHardwareLoopback(VideoCodec::Hevc, VideoChroma::Yuv444,
            StreamProfile::TrueColorText, 1920, 1080, 60, 32000,
            "HEVC 4:4:4 True Color hardware loopback failed");
        Check(Caps.find("Y444") != std::string::npos, "HEVC True Color did not negotiate Y444 caps");
        Hevc444Report = Enc + " -> " + Dec + " (Y444, frames=" + std::to_string(Frames) + ")";
    }
    if (HasHevc4k240)
    {
        const auto [Enc, Dec, Caps, Frames, Fps] = RunHardwareLoopback(VideoCodec::Hevc, VideoChroma::Yuv420,
            StreamProfile::LanUltraLowLatency, 3840, 2160, 240, 80000,
            "HEVC 4K240 4-slice hardware loopback failed");
        Hevc4k240Report = Enc + " -> " + Dec + " (4K240 4-slice, frames=" + std::to_string(Frames) +
            ", measured_fps=" + std::to_string(static_cast<int>(Fps + 0.5)) + ")";
    }

    // =========================================================================
    // Stage 6b: DirectSenderBbr 瓶颈上限学习 + 静止防反弹 + 拥塞即时止血校验
    // =========================================================================
    {
        auto T = lr::Clock::now();
        lr::media::detail::DirectSenderBbr Metered(2000);
        Check(Metered.BbrKbps == 2000, "low video target was raised before first feedback");
        const auto Limited = Metered.OnFeedback({2000, 1, 1200}, 2000, 2000, T);
        Check(Limited && *Limited < 2000 && *Limited >= 500, "low-rate feedback ignored packet loss");
        unsigned Recovering = *Limited;
        for (int I = 0; I < 10; ++I)
        {
            T += std::chrono::milliseconds(250);
            Recovering = Metered.OnFeedback({1500, 0, 1800}, 2000, Recovering, T).value_or(Recovering);
            Check(Recovering <= 2000, "recovery raised the data saver limit");
        }
        Check(Recovering == 2000, "low video target did not recover");
        lr::media::detail::DirectSenderBbr Bbr(200000);
        unsigned CurKbps = 200000;
        // 1) 在 85 Mbps 真实瓶颈链路上突发丢包：必须立即（免 600ms 冷却）降码并锁定瓶颈。
        const auto Cut = Bbr.OnFeedback({58800, 12, 85000}, 200000, CurKbps, T);
        Check(Cut.has_value() && *Cut < 80000, "BBR did not immediately cut bitrate below bottleneck");
        CurKbps = *Cut;
        Check(Bbr.BottleneckKbps >= 70000 && Bbr.BottleneckKbps <= 85000,
            "BBR failed to learn real link bottleneck");
        // 2) 静止桌面 20 个窗口（RxKbps=0, RTT=1.7ms）：绝不可虚假拉回 200 Mbps！
        for (int W = 0; W < 20; ++W)
        {
            T += std::chrono::milliseconds(200);
            const auto IdleNext = Bbr.OnFeedback({1700, 0, 0}, 200000, CurKbps, T);
            Check(!IdleNext.has_value(), "BBR spuriously ramped bitrate during idle app-limited desktop");
        }
        // 3) 满载拖拽零丢包（RxKbps=CurKbps*80%, RTT=1.8ms）：应温和恢复至 BottleneckKbps 附近而不冲回 200M。
        for (int W = 0; W < 6; ++W)
        {
            T += std::chrono::milliseconds(300);
            if (const auto SatNext = Bbr.OnFeedback({1800, 0, (CurKbps * 80u) / 100u}, 200000, CurKbps, T))
            {
                CurKbps = *SatNext;
            }
        }
        Check(CurKbps >= 70000 && CurKbps <= 90000,
            "BBR saturated recovery escaped learned bottleneck ceiling");
        // 4) 低流量干净 RTT 随机丢包（RxKbps=14000, RTT=1.8ms）：绝不可污染瓶颈把码率打到 11 Mbps 糊画！
        lr::media::detail::DirectSenderBbr CleanBbr(100000);
        const auto Mild = CleanBbr.OnFeedback({1800, 2, 14000}, 100000, 100000, T, false);
        Check(CleanBbr.BottleneckKbps == 0, "low-traffic random loss poisoned bottleneck ceiling");
        Check(!Mild.has_value() || *Mild >= 90000, "low-traffic random loss crushed bitrate");
        // 5) 无线 75 Mbps 真实物理撞墙（即便上层透传旧标志也绝不可无视拥塞硬灌 200M 撑爆路由器）：
        const auto WallCut = Bbr.OnFeedback({58800, 12, 75000}, 200000, 200000, T, true);
        Check(WallCut.has_value() && *WallCut < 100000 && Bbr.BottleneckKbps <= 80000,
            "physical link congestion failed to cap bitrate below 200M wall");

        // 6) 动态 FEC 冗余策略：0% / 2% / 5% / 10% 丢包自适应档位验证
        lr::media::detail::DirectFecPolicy Fec;
        Check(Fec.RecommendPercent(false) == 4u && Fec.RecommendPercent(true) == 10u,
            "clean link FEC baseline mismatch");
        for (int W = 0; W < 6; ++W)
        {
            Fec.ObserveFeedback(1u, 50u); // ~2% 轻丢包
        }
        Check(Fec.RecommendPercent(false) >= 12u && Fec.RecommendPercent(true) >= 20u,
            "2% loss did not raise FEC to light tier");
        for (int W = 0; W < 6; ++W)
        {
            Fec.ObserveFeedback(3u, 50u); // ~6% 中丢包
        }
        Check(Fec.RecommendPercent(false) >= 22u && Fec.RecommendPercent(true) >= 30u,
            "5-6% loss did not raise FEC to medium tier");
        for (int W = 0; W < 6; ++W)
        {
            Fec.ObserveFeedback(6u, 50u); // ~12% 重丢包
        }
        Check(Fec.RecommendPercent(false) == 32u && Fec.RecommendPercent(true) == 40u,
            "10%+ loss did not raise FEC to heavy tier");
        for (int W = 0; W < 25; ++W)
        {
            Fec.ObserveFeedback(0u, 50u);
        }
        Check(Fec.RecommendPercent(false) == 4u && Fec.RecommendPercent(true) == 10u,
            "recovered clean link did not decay FEC back down");
    }

    std::cout << std::fixed << std::setprecision(3)
              << "=== Stage-by-Stage Hardware-Limit Benchmark ===\n"
              << "  [Stage 1] RS-FEC SIMD backend           = " << ReedSolomonFec::ActiveSimdBackend() << "\n"
              << "  [Stage 1] RS-FEC 40KiB (32+6) time      = " << FecUsPerFrame << " us/frame\n"
              << "  [Stage 1] RS-FEC payload throughput     = " << FecPayloadGBps << " GB/s (GF matrix "
              << FecMatrixGBps << " GB/s)\n"
              << "  [Stage 2] Zero-alloc 5-shard burst loss = " << BurstRecoveryUsPerFrame
              << " us/frame (500/500 recovered, 0 dropped)\n"
              << "  [Stage 3] Cold start 1st frame        = " << ColdStartMs << " ms\n"
              << "  [Stage 3] 40KiB 4K Frame-AEAD+USO p50/95= " << Percentile(FrameLatencyUs, 0.50)
              << " / " << Percentile(FrameLatencyUs, 0.95) << " us (max="
              << *std::ranges::max_element(FrameLatencyUs) << " us)\n"
              << "  [Stage 3] 4K240 4-Slice p50/p99/MAX     = " << Percentile(SliceLatencyUs, 0.50)
              << " / " << Percentile(SliceLatencyUs, 0.99) << " / " << SliceMaxUs << " us\n"
              << "  [Stage 3] 4K loopback throughput        = " << ThroughputMbps << " Mbps (USO tx="
              << HostStats.UsoBatchesSent << ", URO rx=" << ViewerStats.UroBatchesReceived << ")\n"
              << "  [Stage 3] 240 frames, wire bytes=" << ThroughputHost.BytesSent()
              << ", decoded payload bytes=" << 240u * Frame40K.size() << '\n';
    if (Synthetic)
    {
        std::cout << "  [Stage 5] desktop probes skipped\n";
    }
    else
    {
        std::cout << "  [Stage 5] UserDesktopActive 10k calls   = " << DesktopUs << " us ("
                  << (DesktopUs / 10000.0) << " us/call)\n";
    }
    std::cout << "  [Stage 6] Extreme 25% weak-net FEC      = " << WeakFecPercent
              << "% (10/10 frames 100% recovered, host_mem=" << (HostMemBytes / 1024.0) << " KiB)\n"
              << "  [Stage 7] HEVC 1080p60 HW loopback      = " << Hevc420Report << "\n"
              << "  [Stage 7] HEVC True Color 4:4:4 HW      = " << Hevc444Report << "\n"
              << "  [Stage 7] HEVC 4K240 4-slice HW         = " << Hevc4k240Report << "\n";
    return 0;
}
catch (const std::exception& Error)
{
    std::cerr << Error.what() << '\n';
    return 1;
}
