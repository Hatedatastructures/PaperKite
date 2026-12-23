/** @file
 * @brief 只在隔离配置和本机回环内验证省流偏好、视频协商以及开关切换。
 */
#include <base/Quality.hpp>
#include <media/detail/ScreenDelta.hpp>
#include <network/signaling/Identity.hpp>
#include <network/signaling/Tls.hpp>
#include <platform/windows/DevicePreferences.hpp>
#include <platform/windows/Runtime.hpp>
#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace
{
    namespace Win = lr::windows;
    namespace Fs = std::filesystem;

    // 从不显示或激活的渲染目标，验证实际解码及合成路径，不能对本机桌面截图。
    class TestSurface
    {
    public:
        TestSurface() : Thread_([this](std::stop_token Stop)
        {
            const auto Window = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", L"Synthetic",
                WS_POPUP, 0, 0, 711, 420, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            Ready_.set_value(Window);
            if (!Window) return;
            while (!Stop.stop_requested())
            {
                MSG Event{};
                while (PeekMessageW(&Event, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&Event);
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
            }
            DestroyWindow(Window);
        }) {}
        auto Window() -> HWND { return Ready_.get_future().get(); }

    private:
        std::promise<HWND> Ready_;
        std::jthread Thread_;
    };

    auto Check(bool Value, const char* Issue) -> void
    {
        if (!Value) throw std::runtime_error(Issue);
    }

    auto VerifyPreference(const Fs::path& Root) -> void
    {
        const auto Path = Root / "video-settings.txt";
        lr::QualityPolicy Saved;
        std::ofstream(Path) << "LR1 1920 1080 60 12000 35 0 LRP3 2 1 0 1 1 1\n";
        const auto Original = Win::LoadQuality(Path, &Saved);
        Check(Saved == lr::AutomaticQuality, "legacy quality changed");
        Saved.DataSaver = true;
        Win::SaveQuality(Path, Original, &Saved);
        lr::QualityPolicy Read;
        const auto Configured = Win::LoadQuality(Path, &Read);
        Check(Read == Saved && Configured.Kbps == 12000 && Configured.Fps == 60, "base quality overwritten");
        Read.DataSaver = false;
        Win::SaveQuality(Path, Configured, &Read);
        const auto Restored = Win::LoadQuality(Path, &Read);
        Check(Read == lr::AutomaticQuality && Restored == Original,
            "disabled data saver did not restore preferences");
        std::cout << "Legacy settings, restart and unchanged profile passed\n";
    }

    auto VerifyPixels() -> void
    {
        using lr::media::detail::ChangedPixel;
        using lr::media::detail::ScreenDelta;
        std::mt19937 Random(6732);
        for (unsigned Case = 0; Case < 240; ++Case)
        {
            const unsigned W = 1023, H = 47;
            std::vector<std::uint32_t> Original(W * H, 0xffe0cea0u), Copy = Original;
            std::vector<ChangedPixel> Changed;
            const auto X = Random() % (W - 16), Y = Random() % (H - 16);
            for (unsigned I = 0; I < 16; ++I)
            {
                const unsigned Index = (Y + I) * W + X;
                for (unsigned J = 0; J < 16; ++J)
                {
                    Original[Index + J] = 0xff000000u | ((I % 2) ? Case : (Case << 8));
                    Changed.push_back({Index + J, Original[Index + J]});
                }
            }
            Original.back() = 0xff0077aau;
            Changed.push_back({W * H - 1, Original.back()});
            std::shuffle(Changed.begin(), Changed.end(), Random);
            ScreenDelta Update{0x1f0e11bb1d56a301ull, Case + 1, W, H};
            Check(Update.Build(Changed), "could not encode scattered regions");
            auto Wire = Update.Pack(ScreenDelta::Update);
            ScreenDelta Decoded;
            Check(Decoded.Read(Wire) == ScreenDelta::Update && Decoded.Sequence == Case + 1 &&
                Decoded.Base == Update.Base && Decoded.Width == W && Decoded.Height == H, "bad region header");
            for (const auto& R : Decoded.Rects)
                for (unsigned Dy = 0; Dy < R.Height; ++Dy)
                    std::fill_n(Copy.begin() + (R.Top + Dy) * W + R.Left, R.Width, R.Bgra);
            Check(Copy == Original, "pixel mismatch after lossless region update");
            Wire[20] = 0xff;
            Check(!ScreenDelta{}.Read(Wire), "accepted out of bounds region");
            Wire.pop_back();
            Check(!ScreenDelta{}.Read(Wire), "accepted incomplete region");
        }
        std::cout << "240 exact-pixel multi-region round trips and malformed updates passed\n";
    }

    auto VerifyVideo(const Fs::path& Root, bool Direct, bool Hevc) -> void
    {
        TestSurface Surface;
        const auto Window = Surface.Window();
        Check(Window && !IsWindowVisible(Window), "expected a hidden synthetic surface");
        const Win::Interface Loopback{{0x7f000001}, 32, 0, "Test loopback"};
        lr::asio::io_context Context;
        const lr::Tcp::endpoint Endpoint(lr::asio::ip::address_v4::loopback(), 0);
        lr::Tcp::acceptor Control(Context, Endpoint, false), Pair(Context, Endpoint, false);
        Win::DesktopOptions Options;
        Options.Control = Control.local_endpoint().port();
        Options.Pair = Pair.local_endpoint().port();
        Control.close();
        Pair.close();
        Options.TestPattern = true;
        std::atomic<unsigned> Scene = 0;
        Options.TestPixels = [&](std::uint64_t Frame, unsigned W, unsigned H, std::span<std::uint32_t> Pixels)
        {
            const unsigned Mode = Scene.load();
            std::fill(Pixels.begin(), Pixels.end(), 0xffedf2f7u);
            for (unsigned Y = 30; Y + 40 < H; Y += 20)
                for (unsigned X = 20; X + 40 < W; X += 32)
                    std::fill_n(Pixels.begin() + Y * W + X, 20, 0xff172843u);
            if (Mode == 1 || Mode == 3 || Mode == 4)
            {
                const bool Light = Mode == 4 || (Frame / (Mode == 1 ? 6 : 1)) % 2 == 0;
                for (unsigned Y = 180; Y < 208; ++Y)
                    std::fill_n(Pixels.begin() + Y * W + 150, 3, Light ? 0xff001122u : 0xffedf2f7u);
            }
            if (Mode == 2)
                for (unsigned Y = 0; Y < H; ++Y)
                    std::fill_n(Pixels.begin() + Y * W, W, 0xff000000u | ((static_cast<unsigned>(Frame * 5 + Y) & 255u) * 65793u));
        };
        Options.TestInterface = Loopback;
        Options.TestDirectVideo = Direct;
        Options.TestInput = [](lr::Input) {};
        const lr::Address Target{Loopback.Address, Options.Control};
        const auto Sender = lr::CreateIdentity("Isolated sender");
        const auto Receiver = lr::CreateIdentity("Isolated viewer");
        Options.MachineIdentity = Sender;
        Options.MachinePeers = {{Receiver.Fingerprint, "Viewer", Target, true}};
        Win::DesktopService Host(Root / "host", "Sender", Options);
        Options.MachineIdentity = Receiver;
        Options.MachinePeers = {{Sender.Fingerprint, "Sender", Target, true}};
        Options.TestDirectVideo = false;
        Win::DesktopService Viewer(Root / "viewer", "Viewer", Options);
        const auto Wait = [&](auto Ready)
        {
            const auto Until = lr::Clock::now() + std::chrono::seconds(10);
            while (lr::Clock::now() < Until)
            {
                if (Ready(Viewer.Snapshot().Session)) return;
                std::this_thread::sleep_for(std::chrono::milliseconds(25));
            }
            const auto State = Viewer.Snapshot();
            throw std::runtime_error("failed to negotiate data saver " + State.Status + " | " +
                State.Session.QualityFallback + " | " + Host.Snapshot().Status);
        };
        Host.Listen(Loopback);
        Wait([&](const auto&) { return Host.Snapshot().LanListening; });
        lr::QualityPolicy Policy;
        const auto Quality = Hevc ? lr::VideoConfig{1920, 1080, 60, 12000, 35, false, lr::VideoCodec::Hevc}
                                  : lr::Compatible;
        Viewer.Connect(Sender.Fingerprint, Target, Quality, Window, lr::Clock::now(), Policy);
        Wait([&](const auto& State) { return State.Phase == lr::Phase::Streaming && State.Video.Frames >= 10; });
        const auto Baseline = Viewer.Snapshot().Session;
        const auto Generation = Baseline.Generation;
        std::array<std::uint64_t, 4> Normal{};
        for (const auto Pass : {0, 1, 2})
        {
            Policy.DataSaver = Pass == 1;
            if (Pass) Viewer.ChangeQuality(Quality, Generation, Policy);
            Wait([&](const auto& State)
            {
                return State.Phase == lr::Phase::Streaming && State.Video.Frames >= 10 &&
                    State.VideoTransition.empty() && State.ConfiguredPolicy.DataSaver == Policy.DataSaver &&
                    Host.Snapshot().Session.Video.DynamicSaver == Policy.DataSaver;
            });
            for (const unsigned Mode : {0u, 1u, 3u, 2u})
            {
                if (Pass == 2 && Mode != 2) continue;
                Scene = Mode;
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                const auto Before = Viewer.Snapshot().Session;
                const auto SenderBefore = Host.Snapshot().Session.Video;
                std::this_thread::sleep_for(std::chrono::seconds(2));
                const auto After = Viewer.Snapshot().Session;
                const auto Sent = Host.Snapshot().Session.Video;
                const auto Patches = After.Video.RegionFrames - Before.Video.RegionFrames;
                const auto Total = After.Video.RtpBytes - Before.Video.RtpBytes;
                Check(After.Traffic.LanBytes >= Before.Traffic.LanBytes + Total &&
                    !After.Traffic.OtherBytes && After.Traffic.VideoMbps >= 0 &&
                    After.Traffic.BytesPerSecond >= After.Traffic.VideoMbps * 124999.,
                    "loopback media or control traffic was lost or assigned to the wrong route");
                const auto Frames = After.Video.Frames - Before.Video.Frames;
                if (!Pass) Normal[Mode] = Total;
                std::cout << (Direct ? "DirectLan" : "WebRTC") << " saver=" << Policy.DataSaver
                          << " codec=" << (Hevc ? "HEVC" : "H264")
                          << " scene=" << Mode << " fps=" << After.TargetFps << " kbps=" << After.Requested.Kbps
                          << " received=" << Total << " bytes in 2s, frames=" << Frames << " regions=" << Patches
                          << " sentRegions=" << Sent.RegionFrames - SenderBefore.RegionFrames
                          << " skip=" << Sent.UnchangedFrames - SenderBefore.UnchangedFrames
                          << " compared=" << Sent.ComparedFrames - SenderBefore.ComparedFrames
                          << " repairs=" << Sent.RegionRepairs - SenderBefore.RegionRepairs
                          << " regionBytes=" << After.Video.RegionBytes - Before.Video.RegionBytes << std::endl;
                Check(After.Phase == lr::Phase::Streaming && After.Generation == Generation &&
                    !Host.Snapshot().Confirmation && After.Encoder.starts_with("DirectLan") == Direct,
                    "media failed to stay on expected route");
                Check(After.DamageSupported && After.ConfiguredVideo == Baseline.ConfiguredVideo &&
                    After.Requested == Baseline.Requested && After.EncoderLimitKbps == Baseline.EncoderLimitKbps &&
                    After.TargetFps == Quality.Fps && After.Video.Width == Quality.MaxWidth &&
                    After.Video.Height == Quality.MaxHeight && After.Requested.Codec == Quality.Codec,
                    "quality, video dimensions, budget or frame rate changed");
                if (Pass == 1 && Mode < 2) Check(Total < Normal[Mode], "no savings on idle or typing");
                if (Pass == 1 && Mode == 1) Check(Patches >= 5, "no region refresh on typing");
                if (Mode >= 2) Check(Frames >= Quality.Fps * 8 / 5, "active updates lost frame rate");
                if (Pass == 1 && Mode == 1)
                {
                    // 先回到稳定桌面，再让单个字形在已知位置出现，读回的是合成会话纹理。
                    const auto Offset = (180 * Quality.MaxWidth + 150) * 4;
                    bool Confirmed = false;
                    // 如果第一次恰好遇到周期视频更新，等下一次局部刷新再核对。
                    for (unsigned Try = 0; Try < 3 && !Confirmed; ++Try)
                    {
                        Scene = 0;
                        std::this_thread::sleep_for(std::chrono::milliseconds(350));
                        const auto Previous = Viewer.Snapshot().Session.Video.RegionFrames;
                        Scene = 4;
                        std::this_thread::sleep_for(std::chrono::milliseconds(240));
                        if (Viewer.Snapshot().Session.Video.RegionFrames <= Previous) continue;
                        const auto Pixels = Viewer.CaptureScreenshot();
                        Confirmed = Pixels && Pixels->Width == Quality.MaxWidth && Pixels->Height == Quality.MaxHeight &&
                            Pixels->Pixels[Offset] == 0x22 && Pixels->Pixels[Offset + 1] == 0x11 &&
                            Pixels->Pixels[Offset + 2] == 0x00 && !IsWindowVisible(Window);
                    }
                    Check(Confirmed, "pixel mismatch in composited session texture");
                    std::cout << "Confirmed exact cursor at (150,180) on decoded, never shown session canvas\n";
                }
            }
        }
        Viewer.Disconnect();
        Wait([](const auto& State) { return State.Phase == lr::Phase::Disconnected; });
        Wait([&](const auto&) { return Host.Snapshot().Session.Phase == lr::Phase::Disconnected; });
        Scene = 1;
        Policy.DataSaver = true;
        Viewer.Connect(Sender.Fingerprint, Target, Quality, Window, lr::Clock::now(), Policy);
        Wait([](const auto& State)
        {
            return State.Phase == lr::Phase::Streaming && State.Video.DynamicSaver && State.Video.RegionFrames >= 3;
        });
        const auto Active = Viewer.Snapshot().Session;
        const auto Repairs = Host.Snapshot().Session.Video.RegionRepairs;
        // 模拟主控窗口暂时没有可绘制区域。拒绝补丁后应自动回到完整视频，再次建立可用的基帧。
        constexpr unsigned Flags = SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOMOVE;
        Check(SetWindowPos(Window, nullptr, 0, 0, 0, 0, Flags) != FALSE, "cannot suspend hidden test surface");
        Wait([&](const auto&) { return Host.Snapshot().Session.Video.RegionRepairs > Repairs; });
        Check(SetWindowPos(Window, nullptr, 0, 0, 900, 506, Flags) != FALSE, "cannot restore hidden test surface");
        const auto Repaired = Viewer.Snapshot().Session.Video;
        Wait([&](const auto& State)
        {
            return State.Video.RegionFrames >= Repaired.RegionFrames + 3 && State.Video.CodecFrames > Repaired.CodecFrames;
        });
        Check(Viewer.Snapshot().Session.Generation == Active.Generation && !IsWindowVisible(Window),
            "region repair restarted session or exposed hidden window");
        std::cout << "Initial saver negotiation, rejected patch, video repair and resumed regions passed\n";
        Viewer.Disconnect();
        Wait([](const auto& State) { return State.Phase == lr::Phase::Disconnected; });
    }
}

auto main(int Argc, char** Argv) -> int
try
{
    const auto Root = Fs::temp_directory_path() / ("paperkite-saver-" + std::to_string(std::random_device{}()));
    Check(Fs::create_directory(Root), "fixture exists");
    struct Cleanup
    {
        Fs::path Root;
        ~Cleanup()
        {
            std::error_code Error;
            Fs::remove_all(Root, Error);
        }
    } Scope{Root};
    VerifyPreference(Root);
    VerifyPixels();
    lr::media::Initialize({});
    const bool Hevc = Argc == 2 && std::string_view(Argv[1]) == "--hevc";
    if (Hevc && (!lr::media::SupportsHevcVideo(true, 1920, 1080, false) ||
                    !lr::media::SupportsHevcVideo(false, 1920, 1080, false))) return 77;
    VerifyVideo(Root / "rtc", false, Hevc);
    VerifyVideo(Root / "direct", true, Hevc);
    return 0;
}
catch (const std::exception& Error)
{
    std::cerr << Error.what() << '\n';
    return 1;
}
