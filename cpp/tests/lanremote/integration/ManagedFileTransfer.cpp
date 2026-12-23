/** @file
 * @brief 在隔离临时目录和本机回环内验证 ReceiverFiles 的代理转交与 DesktopService 文件会话。
 *
 * 覆盖 ReceiverFiles::Handle 的 offer/accept/read/done 顺序、32 KiB 块与 16 块队列上界、
 * 取消和禁用，以及 ReceiverFiles::Receive 通过受控 lambda 调用 Handle 时的多块落盘、
 * 拒绝与完整校验；另用合成 TLS 回环的 DesktopService 驱动 Viewer.ConnectFiles 与 OfferFile。
 * 受管回环还覆盖最后一块排空后超过旧 5 秒命令时限才回 DONE 的最终确认等待。
 */
#include <platform/windows/ReceiverFiles.hpp>
#include <platform/windows/Runtime.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <random>
#include <sstream>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace
{
    using namespace lr;
    using namespace lr::windows;
    using namespace std::chrono_literals;

    const Interface Loopback{{0x7f000001}, 32, 0, "Managed file loopback"};

    auto Check(bool Value, std::string_view Label) -> void
    {
        if (!Value) throw std::runtime_error(std::string(Label));
    }

    template <class Predicate>
    auto Until(Predicate Ready, std::string_view Label, std::chrono::seconds Limit = 15s) -> void
    {
        const auto Deadline = Clock::now() + Limit;
        while (Clock::now() < Deadline)
        {
            if (Ready()) return;
            std::this_thread::sleep_for(20ms);
        }
        throw std::runtime_error(std::string(Label));
    }

    auto Command(std::string_view Action, std::uint64_t Id, std::uint64_t At) -> std::string
    {
        return std::string(Action) + " " + std::to_string(Id) + " " + std::to_string(At);
    }

    auto ReadAll(const std::filesystem::path& Source) -> std::string
    {
        std::ifstream Input(Source, std::ios::binary);
        return {std::istreambuf_iterator<char>(Input), {}};
    }

    auto WriteAll(const std::filesystem::path& Target, std::string_view Content) -> void
    {
        std::ofstream Output(Target, std::ios::binary);
        Output.write(Content.data(), static_cast<std::streamsize>(Content.size()));
        if (!Output) throw std::runtime_error("could not write the isolated fixture");
    }

    auto Pattern(std::size_t Size) -> std::string
    {
        std::string Value(Size, '\0');
        for (std::size_t Index = 0; Index < Size; ++Index)
            Value[Index] = static_cast<char>((Index * 37u + 11u + Index / 251u) & 0xffu);
        return Value;
    }

    auto FreePorts() -> std::pair<std::uint16_t, std::uint16_t>
    {
        asio::io_context Context;
        const Tcp::endpoint Address(asio::ip::address_v4::loopback(), 0);
        Tcp::acceptor Control(Context, Address, false), Pairing(Context, Address, false);
        return {Control.local_endpoint().port(), Pairing.local_endpoint().port()};
    }

    auto PartialPath(const std::filesystem::path& Directory, std::uint64_t Id) -> std::filesystem::path
    {
        return Directory / (L".paperkite-" + std::to_wstring(Id) + L".partial");
    }

    // 只驱动 Handle 的纯状态机，不经过任何服务或文件系统。
    auto VerifyHandleState() -> void
    {
        ReceiverFiles Files;
        Check(!Files.Enabled(), "a fresh relay must be disabled");
        Check(Files.Offer(64) == 0, "disabled relay produced an offer");
        Check(Files.Poll(1) == ReceiverFiles::Result::Declined, "disabled relay reported a live offer");
        Check(Files.Handle("ACCEPT 1 64") == "ERR", "disabled relay accepted a command");

        Files.Enable(true);
        Check(Files.Enabled(), "enabled relay did not report its lease");
        const auto Id = Files.Offer(64);
        Check(Id != 0, "enabled relay did not allocate an offer");
        Check(Files.Offer(64) == 0, "relay allocated a second offer at the same time");
        Check(Files.Poll(Id) == ReceiverFiles::Result::Waiting, "new offer is not waiting");
        Check(Files.Handle(Command("ACCEPT", Id, 63)) == "ERR", "accept with the wrong total succeeded");
        Check(Files.Handle(Command("READ", Id, 0)) == "ERR", "read before accept succeeded");
        Check(Files.Handle(Command("ACCEPT", Id, 64)) == "OK", "accept was refused");
        Check(Files.Poll(Id) == ReceiverFiles::Result::Accepted, "accept did not publish its state");
        Check(Files.Handle(Command("ACCEPT", Id, 64)) == "ERR", "a repeat accept succeeded");
        Check(Files.Handle(Command("READ", Id, 1)) == "ERR", "read from a wrong offset succeeded");
        Check(Files.Handle(Command("READ", Id, 0)) == "WAIT", "empty queue did not wait");
        Check(Files.Handle(Command("DONE", Id, 64)) == "ERR", "done before any data succeeded");

        Bytes Oversize(32769, 0x7f);
        Check(Files.Push(Id, Oversize) == ReceiverFiles::Result::Declined, "oversized chunk was queued");
        Bytes Empty;
        Check(Files.Push(Id, Empty) == ReceiverFiles::Result::Declined, "empty chunk was queued");
        Bytes Over(65, 0x7f);
        Check(Files.Push(Id, Over) == ReceiverFiles::Result::Declined, "chunk past the total was queued");
        Bytes First(32, 'a'), Second(32, 'b');
        Check(Files.Push(Id, First) == ReceiverFiles::Result::Accepted, "first chunk was refused");
        Check(Files.Push(Id, Second) == ReceiverFiles::Result::Accepted, "second chunk was refused");
        Check(Files.Push(Id, Second) == ReceiverFiles::Result::Declined,
            "chunk after the total was accepted");
        Check(Files.Handle(Command("READ", Id, 0)) == "D" + std::string(32, 'a'), "first read mismatch");
        Check(Files.Handle(Command("READ", Id, 32)) == "D" + std::string(32, 'b'), "second read mismatch");
        Check(Files.Handle(Command("READ", Id, 64)) == "END", "end bookkeeping mismatch");
        Check(Files.Handle(Command("DONE", Id, 32)) == "ERR", "early done succeeded");
        Check(Files.Handle(Command("DONE", Id, 64)) == "OK", "done was refused after full readback");
        Check(Files.Poll(Id) == ReceiverFiles::Result::Committed, "done did not commit");
        Check(Files.Handle(Command("READ", Id, 64)) == "ERR", "committed offer accepted another read");

        Files.Enable(false);
        Check(!Files.Enabled(), "disabled relay still reported its lease");
        Check(Files.Poll(Id) == ReceiverFiles::Result::Committed, "disable erased a committed receipt");
        Check(Files.Offer(1) == 0, "disabled relay allocated another offer");
        Check(Files.Handle(Command("DONE", Id, 64)) == "ERR", "disabled relay accepted a command");
    }

    auto VerifyBoundedQueue() -> void
    {
        ReceiverFiles Files;
        Files.Enable(true);
        constexpr std::uint64_t Chunk = 32768;
        constexpr std::uint64_t Size = 20 * Chunk;
        const auto Id = Files.Offer(Size);
        Check(Id != 0 && Files.Handle(Command("ACCEPT", Id, Size)) == "OK", "bounded offer was not accepted");
        for (unsigned Index = 0; Index < 16; ++Index)
        {
            Bytes Part(Chunk, static_cast<std::uint8_t>(Index));
            Check(Files.Push(Id, Part) == ReceiverFiles::Result::Accepted,
                "bounded queue refused a chunk below its cap");
        }
        Bytes Extra(1, 0x55);
        Check(Files.Push(Id, Extra) == ReceiverFiles::Result::Full,
            "a seventeenth queued chunk was not full");
        const auto Reply = Files.Handle(Command("READ", Id, 0));
        Check(Reply.size() == Chunk + 1 && Reply[0] == 'D' && static_cast<std::uint8_t>(Reply[1]) == 0,
            "bounded read did not return the first chunk");
        Check(Files.Push(Id, Extra) == ReceiverFiles::Result::Accepted,
            "queue did not accept after a read freed space");
        Files.Close(Id);
        Check(Files.Poll(Id) == ReceiverFiles::Result::Declined, "close did not drop the offer");
        Check(Files.Offer(8) != 0, "close did not release the single offer slot");
    }

    auto VerifyCancelAndClose() -> void
    {
        ReceiverFiles Files;
        Files.Enable(true);
        const auto Id = Files.Offer(16);
        Check(Id != 0 && Files.Poll(Id) == ReceiverFiles::Result::Waiting, "cancel fixture did not wait");
        Check(Files.Handle(Command("CANCEL", Id, 0)) == "OK", "pending cancel was refused");
        Check(Files.Poll(Id) == ReceiverFiles::Result::Declined, "cancel did not decline the offer");
        Check(Files.Handle(Command("ACCEPT", Id, 16)) == "ERR", "cancelled offer could still be accepted");
        Check(Files.Offer(16) == 0, "cancelled offer released its slot without close");
        Files.Close(Id);
        const auto Next = Files.Offer(16);
        Check(Next != 0 && Next != Id, "close did not release the offer slot");
        Check(Files.Handle("not-a-command") == "ERR", "malformed command was accepted");
        Check(Files.Handle(Command("ACCEPT", Next, 16) + " trailing") == "ERR",
            "trailing command text was accepted");
        Check(Files.Handle(Command("ACCEPT", 0, 16)) == "ERR", "zero offer id was accepted");
        Files.Enable(false);
        Check(Files.Poll(Next) == ReceiverFiles::Result::Declined,
            "lease expiry did not invalidate the waiter");
        Check(Files.Handle(Command("ACCEPT", Next, 16)) == "ERR", "expired lease accepted a command");
        Check(Files.Offer(16) == 0, "expired lease allocated an offer");
    }

    // 以受控 lambda 回放 Handle 的应答，模拟系统代理到用户态的受控通道。
    struct ScriptedExchange
    {
        std::string Body;
        std::uint64_t ExpectedId = 0;
        std::size_t MaxChunk = 32768;
        std::vector<std::string> Commands;
        std::size_t Delivered = 0;
        std::size_t DataReplies = 0;

        auto operator()(std::string_view Text) -> std::optional<std::string>
        {
            Commands.emplace_back(Text);
            std::istringstream Input{std::string(Text)};
            std::string Action;
            std::uint64_t Id = 0, At = 0;
            Input >> Action >> Id >> At;
            if (Action == "ACCEPT")
                return std::string(Id == ExpectedId && At == Body.size() ? "OK" : "ERR");
            if (Action == "READ")
            {
                if (At < Body.size())
                {
                    const auto Count = std::min(MaxChunk, Body.size() - At);
                    Delivered += Count;
                    ++DataReplies;
                    return "D" + Body.substr(At, Count);
                }
                return std::string(At == Body.size() ? "END" : "ERR");
            }
            if (Action == "DONE") return std::string(Id == ExpectedId && At == Body.size() ? "OK" : "ERR");
            if (Action == "CANCEL") return std::string("OK");
            return std::string("ERR");
        }
    };

    auto VerifyReceiveScripted(const std::filesystem::path& Root) -> void
    {
        const auto Payload = Pattern(70001);
        ScriptedExchange Exchange;
        Exchange.Body = Payload;
        Exchange.ExpectedId = 41;
        const auto Offer = FileProgress{true, FilePhase::Incoming, 41, "scripted.bin", Payload.size(), 0};
        const auto Destination = Root / L"scripted-received.bin";
        auto Call = [&Exchange](std::string_view Text) -> std::optional<std::string>
        {
            return Exchange(Text);
        };
        Check(ReceiverFiles::Receive(Offer, Destination, Call), "scripted multi-block receive failed");
        Check(ReadAll(Destination) == Payload, "scripted multi-block content mismatch");
        Check(Exchange.Delivered == Payload.size() && Exchange.DataReplies == 3,
            "scripted receive did not deliver all blocks");
        Check(Exchange.Commands.front() == Command("ACCEPT", 41, Payload.size()),
            "scripted accept command mismatch");
        Check(Exchange.Commands.back() == Command("DONE", 41, Payload.size()),
            "scripted done command mismatch");
        Check(!std::filesystem::exists(PartialPath(Root, 41)), "scripted receive left a partial file");

        ScriptedExchange Zero;
        Zero.ExpectedId = 42;
        auto ZeroCall = [&Zero](std::string_view Text) -> std::optional<std::string> { return Zero(Text); };
        const auto ZeroOffer = FileProgress{true, FilePhase::Incoming, 42, "zero.bin", 0, 0};
        const auto ZeroDestination = Root / L"scripted-zero.bin";
        Check(ReceiverFiles::Receive(ZeroOffer, ZeroDestination, ZeroCall),
            "scripted zero-byte receive failed");
        Check(std::filesystem::exists(ZeroDestination) && ReadAll(ZeroDestination).empty(),
            "scripted zero-byte content mismatch");
    }

    auto VerifyReceiveRefusals(const std::filesystem::path& Root) -> void
    {
        const auto Offer = FileProgress{true, FilePhase::Incoming, 43, "refused.bin", 4, 0};
        int Calls = 0;
        const auto Any = [&Calls](std::string_view) -> std::optional<std::string>
        {
            ++Calls;
            return std::string("OK");
        };
        auto NotIncoming = Offer;
        NotIncoming.Phase = FilePhase::Queued;
        Check(!ReceiverFiles::Receive(NotIncoming, Root / L"never.bin", Any),
            "non-incoming offer was accepted");
        auto NoId = Offer;
        NoId.Id = 0;
        Check(!ReceiverFiles::Receive(NoId, Root / L"never.bin", Any), "offer without id was accepted");
        Check(!ReceiverFiles::Receive(Offer, std::filesystem::path("relative.bin"), Any),
            "relative destination was accepted");
        Check(!ReceiverFiles::Receive(Offer, Root / L"never.bin", ReceiverFiles::Exchange{}),
            "missing exchange was accepted");
        Check(Calls == 0, "invalid arguments reached the exchange");

        const auto Existing = Root / L"existing.bin";
        WriteAll(Existing, "keep me");
        int ExistingCalls = 0;
        std::string ExistingCommand;
        const auto ExistingCall = [&](std::string_view Text) -> std::optional<std::string>
        {
            ++ExistingCalls;
            ExistingCommand = std::string(Text);
            return std::string("OK");
        };
        Check(!ReceiverFiles::Receive(Offer, Existing, ExistingCall), "existing destination was replaced");
        Check(ReadAll(Existing) == "keep me", "existing destination content changed");
        Check(ExistingCalls == 1 && ExistingCommand == Command("CANCEL", 43, 0),
            "existing destination conflict was not cancelled");
        Check(!std::filesystem::exists(PartialPath(Root, 43)), "existing destination left a partial file");

        std::vector<std::string> RefusedCommands;
        const auto Refuse = [&](std::string_view Text) -> std::optional<std::string>
        {
            RefusedCommands.emplace_back(Text);
            return std::string("ERR");
        };
        Check(!ReceiverFiles::Receive(Offer, Root / L"refused.bin", Refuse),
            "refused accept reported success");
        Check(RefusedCommands.size() == 2 && RefusedCommands[0] == Command("ACCEPT", 43, 4) &&
            RefusedCommands[1] == Command("CANCEL", 43, 0), "refused accept did not cancel its partial file");
        Check(!std::filesystem::exists(Root / L"refused.bin") &&
            !std::filesystem::exists(PartialPath(Root, 43)), "refused accept left files behind");

        std::vector<std::string> OversizedCommands;
        const auto Oversized = [&](std::string_view Text) -> std::optional<std::string>
        {
            OversizedCommands.emplace_back(Text);
            if (std::string_view(Text).starts_with("ACCEPT ")) return std::string("OK");
            if (std::string_view(Text).starts_with("READ ")) return "D" + std::string(32769, 'x');
            return std::string("ERR");
        };
        Check(!ReceiverFiles::Receive(Offer, Root / L"oversized.bin", Oversized),
            "an oversized chunk was accepted");
        Check(!std::filesystem::exists(Root / L"oversized.bin") &&
            !std::filesystem::exists(PartialPath(Root, 43)), "oversized chunk left files behind");
        Check(!OversizedCommands.empty() && OversizedCommands.back() == Command("CANCEL", 43, 0),
            "oversized chunk did not send a cancel");

        const auto Corrupt = [](std::string_view Text) -> std::optional<std::string>
        {
            if (std::string_view(Text).starts_with("ACCEPT ")) return std::string("OK");
            if (std::string_view(Text).starts_with("READ ")) return std::string("Xabcd");
            return std::string("ERR");
        };
        Check(!ReceiverFiles::Receive(Offer, Root / L"corrupt.bin", Corrupt), "a corrupt block was accepted");
        Check(!std::filesystem::exists(Root / L"corrupt.bin"), "corrupt block created a destination");

        Calls = 0;
        std::stop_source Source;
        Source.request_stop();
        Check(!ReceiverFiles::Receive(Offer, Root / L"stopped.bin", Any, Source.get_token()),
            "a stopped receive succeeded");
        Check(Calls == 1, "a stopped receive did not write only its cancellation");
        Check(!std::filesystem::exists(Root / L"stopped.bin") &&
            !std::filesystem::exists(PartialPath(Root, 43)), "stopped receive left files behind");
    }

    class RelayLease
    {
    public:
        explicit RelayLease(std::shared_ptr<ReceiverFiles> Files)
            : Files_(std::move(Files)), Worker_([this](std::stop_token Stop)
              {
                  while (!Stop.stop_requested())
                  {
                      Files_->Enable(true);
                      std::this_thread::sleep_for(200ms);
                  }
              })
        {
        }

        ~RelayLease() { Worker_.request_stop(); }

    private:
        std::shared_ptr<ReceiverFiles> Files_;
        std::jthread Worker_;
    };

    auto VerifyLoopback(const std::filesystem::path& Root) -> void
    {
        std::filesystem::create_directories(Root);
        const auto [Control, Pair] = FreePorts();
        DesktopOptions HostOptions{Control, Pair, Loopback, true, {}, {}};
        HostOptions.FileTransfer = true;
        HostOptions.TestInput = [](lr::Input) {};
        HostOptions.ManagedReceiver = true;
        HostOptions.RequireLocalConsent = true;
        auto Relay = std::make_shared<ReceiverFiles>();
        HostOptions.FileRelay = Relay;
        DesktopService Host(Root / "host", "Managed file host", HostOptions);
        DesktopOptions ViewerOptions{HostOptions};
        ViewerOptions.FileRelay.reset();
        ViewerOptions.ManagedReceiver = false;
        ViewerOptions.RequireLocalConsent = false;
        DesktopService Viewer(Root / "viewer", "Managed file viewer", ViewerOptions);

        Host.Listen(Loopback);
        Until([&] { return Host.Snapshot().LanListening; }, "managed file host listener did not open");
        Host.StartPairing(20s);
        Until([&] { return Host.Snapshot().Pairing.has_value(); }, "managed file host pairing did not open");
        Viewer.Pair(*Host.Snapshot().Pairing);
        Until([&] { return Host.Snapshot().Confirmation && Host.Snapshot().Confirmation->Pairing; },
            "managed file host pairing confirmation did not appear");
        Host.Confirm(Host.Snapshot().Confirmation->Id, true);
        Until([&] { return Host.Snapshot().Peers.size() == 1 && Viewer.Snapshot().Peers.size() == 1; },
            "managed file host pairing did not persist");
        // 未启动获授权的工作区时，受管接收端没有落盘进程，必须拒绝会话。
        Viewer.ConnectFiles(Host.Fingerprint());
        Until([&] {
            const auto State = Viewer.Snapshot();
            return State.Session.Phase == Phase::Disconnected && State.Status.find("未开放文件传输") != std::string::npos;
        }, "managed session without user relay was not refused");
        Check(!Host.Snapshot().Confirmation, "unavailable host requested consent");
        Relay->Enable(true);
        Viewer.ConnectFiles(Host.Fingerprint());
        Until([&]
        {
            const auto Confirmation = Host.Snapshot().Confirmation;
            return Confirmation && Confirmation->Tool == SessionTool::Files;
        }, "managed file session did not request consent");
        Host.Confirm(Host.Snapshot().Confirmation->Id, true);
        Until([&]
        {
            const auto HostState = Host.Snapshot();
            const auto ViewerState = Viewer.Snapshot();
            return HostState.Session.Tool == SessionTool::Files &&
                HostState.Session.Phase == Phase::Streaming &&
                ViewerState.Session.Tool == SessionTool::Files &&
                ViewerState.Session.Phase == Phase::Streaming &&
                HostState.Session.File.Available && ViewerState.Session.File.Available;
        }, "managed file session did not become ready");

        const auto Generation = Viewer.Snapshot().Session.Generation;
        const auto Upload = Root / L"managed-upload.bin";
        const auto Payload = Pattern(200000);
        WriteAll(Upload, Payload);

        Relay->Enable(false);
        Check(!Relay->Enabled(), "managed relay did not release user lease");
        Viewer.OfferFile(Upload, Generation);
        Until([&]
        {
            return Host.Snapshot().Session.File.Phase == FilePhase::Declined &&
                Viewer.Snapshot().Session.File.Phase == FilePhase::Declined;
        }, "an offer to a disabled relay was not declined");

        Host.SetFileReceiving(false);
        std::this_thread::sleep_for(100ms);
        const auto PreviousId = Viewer.Snapshot().Session.File.Id;
        Viewer.OfferFile(Upload, Generation);
        Until([&]
        {
            const auto File = Viewer.Snapshot().Session.File;
            return File.Phase == FilePhase::Declined && File.Id != PreviousId;
        }, "disabled file receiving did not decline a new offer");
        Check(Host.Snapshot().Session.File.Phase == FilePhase::Declined,
            "disabled host entered a file session");
        Host.SetFileReceiving(true);
        std::this_thread::sleep_for(100ms);

        {
            RelayLease Lease(Relay);
            Until([&] { return Relay->Enabled(); }, "managed relay lease did not activate");

            Viewer.OfferFile(Upload, Generation);
            Until([&]
            {
                const auto File = Host.Snapshot().Session.File;
                return File.Phase == FilePhase::Incoming &&
                    Relay->Poll(File.Id) == ReceiverFiles::Result::Waiting;
            }, "managed file offer did not reach the relay");
            const auto Rejected = Host.Snapshot().Session.File;
            Check(Rejected.Total == Payload.size(), "relayed offer size mismatch");
            Check(Relay->Handle(Command("CANCEL", Rejected.Id, 0)) == "OK",
                "relay could not cancel the incoming offer");
            Until([&]
            {
                return Host.Snapshot().Session.File.Phase == FilePhase::Declined &&
                    Viewer.Snapshot().Session.File.Phase == FilePhase::Declined;
            }, "cancelled relay offer was not declined at both ends");

            std::vector<std::string> Commands;
            std::size_t Delivered = 0;
            std::size_t Replies = 0;
            const auto Exchange = [&](std::string_view Text) -> std::optional<std::string>
            {
                const auto Reply = Relay->Handle(Text);
                Commands.emplace_back(Text);
                if (Reply.size() > 1 && Reply[0] == 'D')
                {
                    Delivered += Reply.size() - 1;
                    ++Replies;
                }
                return Reply;
            };
            const auto Destination = Root / L"managed-received.bin";
            Viewer.OfferFile(Upload, Generation);
            Until([&]
            {
                const auto File = Host.Snapshot().Session.File;
                return File.Phase == FilePhase::Incoming &&
                    Relay->Poll(File.Id) == ReceiverFiles::Result::Waiting;
            }, "accepted managed file offer did not reach the relay");
            const auto Incoming = Host.Snapshot().Session.File;
            Check(Incoming.Total == Payload.size() && Incoming.Name == "managed-upload.bin",
                "relayed offer metadata mismatch");
            Check(ReceiverFiles::Receive(Incoming, Destination, Exchange),
                "managed multi-block receive failed");
            Until([&]
            {
                return Host.Snapshot().Session.File.Phase == FilePhase::Complete &&
                    Viewer.Snapshot().Session.File.Phase == FilePhase::Complete;
            }, "managed file completion did not reach both endpoints");
            Check(ReadAll(Destination) == Payload, "managed received content differs from the source");
            const auto Traffic = Viewer.Snapshot().Session.Traffic;
            Check(Traffic.LanBytes >= Payload.size() && Traffic.OtherBytes == 0,
                "standalone file bytes not counted on the LAN");
            Check(Delivered == Payload.size() && Replies > 1,
                "managed receive did not deliver multiple blocks");
            Check(Commands.front() == Command("ACCEPT", Incoming.Id, Incoming.Total),
                "relay accept command mismatch");
            Check(Commands.back() == Command("DONE", Incoming.Id, Incoming.Total),
                "relay done command mismatch");
            Check(Host.Snapshot().Session.File.Transferred == Payload.size(),
                "host progress did not reach the total");
            Check(!std::filesystem::exists(PartialPath(Root, Incoming.Id)),
                "managed receive left a partial file");

            // 最后一块排空后，用户程序落盘并回 DONE 可能超过旧的 5 秒命令时限；两端都要按最终确认时限等待。
            {
                const auto SlowDestination = Root / L"managed-slow-done.bin";
                auto LastDataAt = Clock::time_point{};
                auto DoneDelay = Clock::duration::zero();
                bool SawDone = false;
                const auto SlowExchange = [&](std::string_view Text) -> std::optional<std::string>
                {
                    if (std::string_view(Text).starts_with("DONE "))
                    {
                        SawDone = true;
                        std::this_thread::sleep_for(6s);
                        DoneDelay = Clock::now() - LastDataAt;
                    }
                    const auto Reply = Relay->Handle(Text);
                    if (Reply.size() > 1 && Reply[0] == 'D')
                        LastDataAt = Clock::now();
                    return Reply;
                };
                Viewer.OfferFile(Upload, Generation);
                Until([&]
                {
                    const auto File = Host.Snapshot().Session.File;
                    return File.Phase == FilePhase::Incoming &&
                        Relay->Poll(File.Id) == ReceiverFiles::Result::Waiting;
                }, "slow managed file offer did not reach the relay");
                const auto Slow = Host.Snapshot().Session.File;
                Check(ReceiverFiles::Receive(Slow, SlowDestination, SlowExchange),
                    "slow managed receive failed");
                Check(SawDone && DoneDelay > 5s, "slow DONE was not delayed past the old command wait");
                Until([&]
                {
                    return Host.Snapshot().Session.File.Phase == FilePhase::Complete &&
                        Viewer.Snapshot().Session.File.Phase == FilePhase::Complete;
                }, "slow managed file completion did not reach both endpoints");
                Check(ReadAll(SlowDestination) == Payload,
                    "slow managed received content differs from the source");
                Check(!std::filesystem::exists(PartialPath(Root, Slow.Id)),
                    "slow managed receive left a partial file");
            }

            const auto EmptySource = Root / L"managed-empty.bin";
            WriteAll(EmptySource, "");
            const auto EmptyDestination = Root / L"managed-empty-received.bin";
            Viewer.OfferFile(EmptySource, Generation);
            Until([&]
            {
                const auto File = Host.Snapshot().Session.File;
                return File.Phase == FilePhase::Incoming &&
                    Relay->Poll(File.Id) == ReceiverFiles::Result::Waiting;
            }, "empty managed file offer did not reach the relay");
            const auto Empty = Host.Snapshot().Session.File;
            Check(Empty.Total == 0, "empty managed offer size mismatch");
            Check(ReceiverFiles::Receive(Empty, EmptyDestination,
                [&](std::string_view Text) -> std::optional<std::string> { return Relay->Handle(Text); }),
                "empty managed receive failed");
            Until([&]
            {
                return Host.Snapshot().Session.File.Phase == FilePhase::Complete &&
                    Viewer.Snapshot().Session.File.Phase == FilePhase::Complete;
            }, "empty managed file completion did not reach both endpoints");
            Check(std::filesystem::exists(EmptyDestination) && ReadAll(EmptyDestination).empty(),
                "empty managed file content mismatch");

            Viewer.Disconnect();
            Until([&]
            {
                return Viewer.Snapshot().Session.Phase == Phase::Disconnected &&
                    Host.Snapshot().Session.Phase == Phase::Disconnected;
            }, "managed file session did not disconnect");
            const auto Records = Viewer.Connections(Host.Fingerprint());
            Check(Records.Rows.size() == 2 && !Records.Rows.back().Connected &&
                Records.Rows.front().Files && Records.Rows.front().Connected &&
                !Records.Rows.front().Live && Records.Rows.front().LanBytes >= Payload.size(),
                "file transfer history not assigned to the host fingerprint");

            // 同一受管身份再走远控中的附加文件通道。画面、输入和磁盘均为测试替身。
            Viewer.Connect(Host.Fingerprint(), {Loopback.Address, Control}, Compatible, nullptr, Clock::now(), {});
            Until([&] {
                const auto Request = Host.Snapshot().Confirmation;
                return Request && Request->Tool == SessionTool::Desktop;
            }, "managed desktop did not ask for approval");
            Host.Confirm(Host.Snapshot().Confirmation->Id, true);
            Until([&] {
                const auto Session = Viewer.Snapshot().Session;
                return Session.Phase == Phase::Streaming && Session.Video.Frames && Session.File.Available;
            }, "managed desktop file channel not available");
            const auto Streaming = Viewer.Snapshot().Session;
            Viewer.OfferFile(Upload, Streaming.Generation);
            Until([&] {
                const auto Session = Host.Snapshot().Session;
                return Session.InputPaused && Session.File.Phase == FilePhase::Incoming;
            }, "incoming prompt did not suspend remote input");
            const auto Attached = Host.Snapshot().Session.File;
            const auto Copy = Root / L"attached-file.bin";
            Check(ReceiverFiles::Receive(Attached, Copy,
                [&](std::string_view Text) -> std::optional<std::string> { return Relay->Handle(Text); }),
                "desktop attachment could not be saved");
            Until([&] {
                const auto Session = Viewer.Snapshot().Session;
                return Session.Generation == Streaming.Generation && Session.Video.Frames > Streaming.Video.Frames &&
                    Session.File.Phase == FilePhase::Complete && !Host.Snapshot().Session.InputPaused &&
                    Session.Traffic.LanBytes >= Streaming.Traffic.LanBytes + Payload.size();
            }, "desktop receipt, input resume, media continuity or byte count missing");
            Check(ReadAll(Copy) == Payload, "desktop attachment bytes changed");
            Viewer.Disconnect();
            Until([&] { return Host.Snapshot().Session.Phase == Phase::Disconnected; }, "desktop did not end");
            std::cout << "PASS managed desktop attached file, paused input, resumed video and byte accounting\n";
        }
        Relay->Enable(false);
    }
} // namespace

auto main() -> int
try
{
    const auto Root = std::filesystem::temp_directory_path() /
        ("paperkite-managed-file-" + std::to_string(std::random_device{}()));
    if (!std::filesystem::create_directory(Root))
        throw std::runtime_error("fixture directory already exists");
    struct Cleanup
    {
        std::filesystem::path Root;

        ~Cleanup()
        {
            std::error_code Error;
            std::filesystem::remove_all(Root, Error);
        }
    } Scope{Root};

    VerifyHandleState();
    VerifyBoundedQueue();
    VerifyCancelAndClose();
    VerifyReceiveScripted(Root);
    VerifyReceiveRefusals(Root);
    VerifyLoopback(Root / "loopback");
    std::cout << "PASS ReceiverFiles handle state, bounded queue, scripted receive and managed loopback\n";
    return 0;
}
catch (const std::exception& Error)
{
    std::cerr << Error.what() << '\n';
    return 1;
}
