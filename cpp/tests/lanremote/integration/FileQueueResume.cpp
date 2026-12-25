#include <network/signaling/Control.hpp>
#include <network/signaling/Identity.hpp>
#include <platform/windows/System.hpp>
#include <platform/windows/detail/FileTransfer.hpp>

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/use_future.hpp>

#include <openssl/sha.h>

#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
    namespace asio = boost::asio;
    using namespace lr;
    using namespace lr::windows;

    auto Check(bool Ok, const char* Label) -> void
    {
        if (!Ok)
        {
            throw std::runtime_error(Label);
        }
    }

    auto FileSha256(const std::filesystem::path& Path) -> std::string
    {
        std::ifstream In(Path, std::ios::binary);
        Check(static_cast<bool>(In), "cannot open file for SHA-256");
        SHA256_CTX Ctx{};
        SHA256_Init(&Ctx);
        char Buf[65536];
        while (In)
        {
            In.read(Buf, sizeof(Buf));
            const auto Got = In.gcount();
            if (Got > 0)
            {
                SHA256_Update(&Ctx, Buf, static_cast<std::size_t>(Got));
            }
        }
        unsigned char Digest[SHA256_DIGEST_LENGTH]{};
        SHA256_Final(Digest, &Ctx);
        std::ostringstream Out;
        for (const auto B : Digest)
        {
            Out << std::hex << std::setw(2) << std::setfill('0') << static_cast<unsigned>(B);
        }
        return Out.str();
    }

    auto WritePatternFile(const std::filesystem::path& Path, std::size_t Bytes, unsigned char Seed)
        -> void
    {
        std::filesystem::create_directories(Path.parent_path());
        std::ofstream Out(Path, std::ios::binary | std::ios::trunc);
        std::vector<unsigned char> Buf(Bytes);
        for (std::size_t I = 0; I < Bytes; ++I)
        {
            Buf[I] = static_cast<unsigned char>((I * 37u + Seed) & 0xFFu);
        }
        Out.write(reinterpret_cast<const char*>(Buf.data()), static_cast<std::streamsize>(Buf.size()));
        Check(static_cast<bool>(Out), "cannot write pattern file");
    }

    auto MakeLoopbackPair(asio::io_context& Io, const Identity& HostId, const Identity& ClientId)
        -> std::pair<std::shared_ptr<ControlChannel>, std::shared_ptr<ControlChannel>>
    {
        auto ServerCtx = TlsContext(HostId, true);
        auto ClientCtx = TlsContext(ClientId, false);
        asio::ip::tcp::acceptor Acceptor(Io, {asio::ip::address_v4::loopback(), 0});
        const auto Port = Acceptor.local_endpoint().port();
        auto Server = std::make_shared<ControlChannel>(Io.get_executor(), ServerCtx, true);
        auto Client = std::make_shared<ControlChannel>(Io.get_executor(), ClientCtx, false);

        auto AcceptFut = asio::co_spawn(
            Io,
            [&]() -> asio::awaitable<void>
            {
                co_await Acceptor.async_accept(Server->Socket(), asio::use_awaitable);
                co_await Server->Handshake(
                    [&](const Digest& Fp) { return Fp == ClientId.Fingerprint; },
                    std::chrono::seconds(5));
            },
            asio::use_future);
        auto ConnectFut = asio::co_spawn(
            Io,
            [&]() -> asio::awaitable<void>
            {
                co_await Client->Connect(IPv4::Parse("127.0.0.1").value(),
                    Address{IPv4::Parse("127.0.0.1").value(), Port}, std::chrono::seconds(5));
                co_await Client->Handshake(
                    [&](const Digest& Fp) { return Fp == HostId.Fingerprint; },
                    std::chrono::seconds(5));
            },
            asio::use_future);
        Io.run();
        Io.restart();
        AcceptFut.get();
        ConnectFut.get();
        return {Server, Client};
    }
} // namespace

int main()
try
{
    const auto Root = std::filesystem::temp_directory_path() / "paperkite-file-queue-resume";
    std::error_code Ec;
    std::filesystem::remove_all(Root, Ec);
    const auto SrcDir = Root / "src";
    const auto DstDir = Root / "dst";
    std::filesystem::create_directories(SrcDir / "nested");
    std::filesystem::create_directories(DstDir);

    const auto FileA = SrcDir / "alpha.bin";
    const auto FileB = SrcDir / "nested" / "beta.bin";
    const auto FileBig = SrcDir / "resume4mb.bin";
    WritePatternFile(FileA, 128 * 1024, 11);
    WritePatternFile(FileB, 96 * 1024, 53);
    WritePatternFile(FileBig, 4 * 1024 * 1024, 97);

    // Pre-stage a truncated .partial file for resume verification on FileBig
    {
        std::ifstream Src(FileBig, std::ios::binary);
        std::vector<char> Prefix(1024 * 1024);
        Src.read(Prefix.data(), static_cast<std::streamsize>(Prefix.size()));
        const auto Partial = DstDir / L".lanremote-resume-resume4mb.bin.partial";
        std::ofstream Out(Partial, std::ios::binary | std::ios::trunc);
        Out.write(Prefix.data(), static_cast<std::streamsize>(Prefix.size()));
        Check(static_cast<bool>(Out), "cannot write partial resume seed");
    }

    const auto HostId = CreateIdentity("queue-host");
    const auto ClientId = CreateIdentity("queue-client");
    asio::io_context Io;
    auto [ServerWire, ClientWire] = MakeLoopbackPair(Io, HostId, ClientId);

    asio::steady_timer StartTimer(Io);
    asio::steady_timer Watchdog(Io, std::chrono::seconds(20));
    std::set<std::uint64_t> CompletedIds;
    std::vector<std::string> ReceivedNames;
    std::unique_ptr<FileLink> HostLink;
    std::unique_ptr<FileLink> ClientLink;
    HostLink = std::make_unique<FileLink>(
        [&]
        {
            const auto P = HostLink->Progress();
            if (P.Phase == FilePhase::Incoming)
            {
                HostLink->Decide(P.Id, DstDir / Wide(P.Name));
            }
            else if (P.Phase == FilePhase::Complete && CompletedIds.insert(P.Id).second)
            {
                ReceivedNames.push_back(P.Name);
                if (CompletedIds.size() >= 3)
                {
                    StartTimer.cancel();
                    Watchdog.cancel();
                    HostLink->Close();
                    ClientLink->Close();
                }
            }
        },
        [] { return true; },
        [] { return true; });
    ClientLink = std::make_unique<FileLink>(
        [] {},
        [] { return true; },
        [] { return true; });

    auto HostRun = asio::co_spawn(Io, HostLink->Run(ServerWire, true, true), asio::use_future);
    auto ClientRun = asio::co_spawn(
        Io,
        [&]() -> asio::awaitable<void>
        {
            const auto Greeting = co_await ClientWire->Read(std::chrono::seconds(5));
            Check(Greeting.Kind == Kind::FileLink && Greeting.Body.empty(),
                "missing FileLink greeting");
            co_await ClientLink->Run(ClientWire, false, true);
        },
        asio::use_future);
    std::function<void(int)> TryStart = [&](int Attempts)
    {
        if (ClientLink->Available() && HostLink->Available())
        {
            ClientLink->OfferBatch({SrcDir});
            return;
        }
        if (Attempts <= 0)
        {
            Watchdog.cancel();
            HostLink->Close();
            ClientLink->Close();
            return;
        }
        StartTimer.expires_after(std::chrono::milliseconds(10));
        StartTimer.async_wait([&, Attempts](const boost::system::error_code& Err)
        {
            if (!Err)
            {
                TryStart(Attempts - 1);
            }
        });
    };
    TryStart(200);
    Watchdog.async_wait([&](const boost::system::error_code& Err)
    {
        if (!Err)
        {
            StartTimer.cancel();
            HostLink->Close();
            ClientLink->Close();
        }
    });
    Io.run();
    StartTimer.cancel();
    Watchdog.cancel();
    HostRun.get();
    ClientRun.get();

    if (CompletedIds.size() != 3)
    {
        throw std::runtime_error("batch folder queue completed " +
            std::to_string(CompletedIds.size()) +
            "/3 files (hostPhase=" + std::to_string(static_cast<int>(HostLink->Progress().Phase)) + ")");
    }
    Check(FileSha256(FileA) == FileSha256(DstDir / "alpha.bin"), "alpha.bin SHA-256 mismatch");
    Check(FileSha256(FileB) == FileSha256(DstDir / "beta.bin"), "beta.bin SHA-256 mismatch");
    Check(FileSha256(FileBig) == FileSha256(DstDir / "resume4mb.bin"),
        "resumed 4MiB file SHA-256 mismatch");

    std::filesystem::remove_all(Root, Ec);
    std::cout << "FileQueueResume passed (folder batch queue + 4MiB partial resume SHA-256 verified)\n";
    return 0;
}
catch (const std::exception& Failure)
{
    std::cerr << Failure.what() << '\n';
    return 1;
}
