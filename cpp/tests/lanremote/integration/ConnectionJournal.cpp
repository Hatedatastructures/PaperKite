#include <platform/windows/detail/runtime/ConnectionJournal.hpp>
#include <platform/windows/Runtime.hpp>
#include <platform/windows/Credentials.hpp>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
#include <thread>

namespace
{
    auto Require(bool Ok, const char* What) -> void
    {
        if (!Ok) throw std::runtime_error(What);
    }
}

auto main() -> int
try
{
    namespace Win = lr::windows;
    namespace Fs = std::filesystem;
    using namespace std::chrono_literals;
    const auto Test = Fs::temp_directory_path() / ("paperkite-journal-" + std::to_string(std::random_device{}()));
    Require(Fs::create_directory(Test), "temporary directory");
    struct Cleanup
    {
        Fs::path Path;
        ~Cleanup() { std::error_code Ec; Fs::remove_all(Path, Ec); }
    } Guard{Test};
    {
        const auto Folder = Test / L"log-test";
        Require(Fs::create_directory(Folder), "log test profile");
        const auto Log = Folder / L"diagnostics.log";
        const auto Older = Folder / L"diagnostics.log.previous";
        constexpr auto Limit = 256u * 1024;
        std::ofstream(Log, std::ios::binary) << std::string(Limit - 1, 'x');
        std::ofstream(Older, std::ios::binary) << "discarded";
        Win::DesktopOptions Options;
        Options.TestInterface = Win::Interface{{0x7f000001}, 32, 0, "Synthetic"};
        Options.TestPattern = true;
        Win::DesktopService Fixture(Folder, "private_name_must_not_appear", Options);
        const auto Deadline = lr::Clock::now() + 3s;
        std::string Entry;
        while (lr::Clock::now() < Deadline)
        {
            if (Fs::file_size(Older) == Limit - 1 && std::getline(std::ifstream(Log), Entry)) break;
            std::this_thread::sleep_for(10ms);
        }
        Require(Entry.size() < 512 && Entry.find("status=") != std::string::npos &&
            Entry.find("private_name_must_not_appear") == std::string::npos, "compact, private log rotation");
        Require(Fs::file_size(Log) <= Limit && Fs::file_size(Older) == Limit - 1, "log size limit");
        std::cout << "PASS runtime log rotation, current=" << Fs::file_size(Log)
                  << " previous=" << Fs::file_size(Older) << " bytes\n";
    }
    const auto File = Test / "connections.bin";
    const lr::Digest Device{42};
    const auto Start = lr::Clock::now();
    Win::SessionInfo Info;
    Info.Phase = lr::Phase::Streaming;
    Info.TargetFps = 60;
    Info.Generation = 1;
    Info.DisplayStreams.push_back({4});
    {
        Win::ConnectionJournal Journal(File);
        const auto Poll = [&](int Tick, unsigned Bytes = 0)
        {
            Journal.Observe(Info, {Device, Start, Bytes, "ok", Start + Tick * 1ms});
        };
        Poll(0);
        Info.Video.RtpBytes = 100000;
        Info.Video.InputBytes = 1000;
        Info.Video.AudioBytes = 2000;
        Info.Video.Frames = 60;
        Info.DisplayStreams.front().Video.RtpBytes = 500000;
        Poll(1000, 3000);
        Require(Info.Traffic.LanBytes == 606000 && Info.Traffic.BytesPerSecond == 606000 &&
            std::abs(Info.Traffic.VideoMbps - 4.8) < .01, "multi-stream sample");
        Poll(2500);
        Require(Info.Traffic.BytesPerSecond == 0 && Journal.Read(Device).Rows[0].Stalls == 0, "idle is not a stall");
        Info.SendingMedia = true;
        Info.Video.MediaRttMs = 305;
        Info.Video.JitterMs = 22;
        Info.Video.PacketsLost = 3;
        Poll(3400);
        Poll(4600);
        Info.MediaRecovering = true;
        Poll(4800);
        Info.MediaRecovering = false;
        Info.Generation++;
        Info.SendingMedia = false;
        Info.Video = {};
        Info.DisplayStreams.clear();
        Info.Route = lr::MediaRoute::TurnTls;
        Poll(5000);
        Info.Video.RtpBytes = 9000;
        Info.Video.Frames = 12;
        Poll(6000, 1000);
        Require(!Info.Traffic.Lan && Info.Traffic.LanBytes == 606000 && Info.Traffic.OtherBytes == 10000,
            "route change");
        Info.Route = lr::MediaRoute::Lan;
        Info.TailnetPeer.Value = 1;
        Poll(7000, 100);
        Require(!Info.Traffic.Lan && Info.Traffic.OtherBytes == 10100, "overlay traffic");
        Info.File.Phase = lr::FilePhase::Failed;
        Poll(7050);
        Info.Phase = lr::Phase::Disconnected;
        Poll(7240);
        const auto Read = Journal.Read(Device);
        Require(Read.Rows.size() == 1 && !Read.Rows.front().Live, "one logical connection");
        const auto& Row = Read.Rows.front();
        std::cout << "lan_ms=" << Row.LanMs << " other_ms=" << Row.OtherMs << " lost=" << Row.Lost
                  << " recoveries=" << Row.Recoveries << " stalls=" << Row.Stalls << '\n';
        Require(Row.LanMs == 5000 && Row.OtherMs == 2240 && Row.Lost == 3 && Row.PeakRtt == 305 &&
            Row.Issues.front().Kind == Win::ConnectionEvent::File &&
            Row.PeakJitter == 22 && Row.Recoveries == 1 && Row.Stalls == 1, "issue counts and durations");
        Require(Journal.Read(lr::Digest{5}).Rows.empty(), "peer isolation");
        Info.Phase = lr::Phase::Streaming;
        Info.Origin = Win::ConnectionOrigin::Assistance;
        Poll(8000);
    }
    {
        Win::ConnectionJournal Journal(File);
        Require(Journal.Read().Rows.size() == 1 && Journal.Read().Rows[0].OtherBytes == 10100, "restart and guest privacy");
        Info.Origin = Win::ConnectionOrigin::Paired;
        for (unsigned I = 0; I < 280; ++I)
        {
            const auto Now = Start + I * 1ms;
            Journal.Observe(Info, {Device, Now, 40, "ok", Now});
        }
    }
    {
        Win::ConnectionJournal Journal(File);
        Require(Journal.Read().Rows.size() == Win::ConnectionJournal::Capacity && Fs::file_size(File) < 65536,
            "bounded encrypted history");
    }
    lr::SaveUserSettings(File, lr::Bytes{3, 2, 1});
    {
        Win::ConnectionJournal Broken(File);
        Require(Broken.Read().StorageError, "unexpected storage format");
        Broken.Observe(Info, {Device, Start, 0, "ok"});
    }
    Require(lr::LoadUserSettings(File) == lr::Bytes({3, 2, 1}), "do not overwrite unreadable history");
    std::cout << "PASS multi-display, LAN/TURN/overlay, activity, stalls, restart, private guest and 192-record limit\n";
    return 0;
}
catch (const std::exception& Error)
{
    std::cerr << Error.what() << '\n';
    return 1;
}
