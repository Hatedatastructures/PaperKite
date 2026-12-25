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
            const auto Hidden = [](DWORD Extra) {
                return CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", L"Synthetic",
                    WS_POPUP | Extra, 0, 0, 711, 420, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            };
            Normal_ = Hidden(0);
            Minimized_ = Hidden(WS_MINIMIZE);
            const auto Window = CreateWindowExW(WS_EX_NOACTIVATE, L"STATIC", L"Renderer", WS_CHILD,
                0, 0, 711, 420, Normal_, nullptr, GetModuleHandleW(nullptr), nullptr);
            Ready_.set_value(Window);
            while (Window && !Stop.stop_requested())
            {
                MSG Event{};
                while (PeekMessageW(&Event, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&Event);
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
            }
            if (Window) DestroyWindow(Window);
            if (Minimized_) DestroyWindow(Minimized_);
            if (Normal_) DestroyWindow(Normal_);
        }) {}
        auto Window() -> HWND { return Ready_.get_future().get(); }

        // 让渲染子窗在两个不可见的顶层窗口间切换，测试系统实际返回的最小化状态。
        auto Background(HWND Renderer, bool Enabled) -> bool
        {
            if (!Normal_ || !Minimized_ || !SetParent(Renderer, Enabled ? Minimized_ : Normal_)) return false;
            return (IsIconic(GetAncestor(Renderer, GA_ROOT)) != FALSE) == Enabled &&
                !IsWindowVisible(Normal_) && !IsWindowVisible(Minimized_) && !IsWindowVisible(Renderer);
        }

    private:
        std::promise<HWND> Ready_;
        HWND Normal_ = nullptr, Minimized_ = nullptr;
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

    auto VerifyTileFormat() -> void
    {
        using lr::media::detail::ScreenDelta;
        using lr::media::detail::ScreenTile;
        ScreenDelta Delta{22, 9, 1920, 1080};
        Delta.Move = {{0, 16, 1920, 1064}, 0, 0};
        Delta.Tile.Box = {127, 950, 128, 128};
        Delta.Tile.Colors.resize(ScreenTile::MaxPixels);
        for (unsigned I = 0; I < Delta.Tile.Colors.size(); ++I)
            Delta.Tile.Colors[I] = 0xff000000u | (I / 32 % 64) * 0x030201u;
        auto Bytes = Delta.Pack(ScreenDelta::Update);
        ScreenDelta Decoded;
        Check(!Bytes.empty() && Bytes[2] == 2 && Bytes.size() <= 4096 &&
            Decoded.Read(Bytes) == ScreenDelta::Update && Decoded.Tile.Colors == Delta.Tile.Colors &&
            Decoded.Move.From.H == 1064 && Decoded.Move.Y == 0, "v2 tile or move changed");
        for (std::size_t Size = 0; Size < Bytes.size(); ++Size)
            Check(!Decoded.Read(std::span(Bytes).first(Size)), "accepted a truncated tile");
        Bytes.push_back(128);
        Check(!Decoded.Read(Bytes), "accepted extra colors");
        Bytes[20] = 7;
        Check(!Decoded.Read(Bytes), "accepted incompatible tile flags");
        Delta.Tile.Reference = 5;
        Bytes = Delta.Pack(ScreenDelta::Update);
        Check(Decoded.Read(Bytes) && Decoded.Tile.Reference == 5 && Decoded.Tile.Colors.empty(), "bad cache reference");
        Bytes.back() = 9;
        Check(!Decoded.Read(Bytes), "accepted a forward reference");
        Delta.Tile = {};
        Check(Decoded.Read(Delta.Pack(ScreenDelta::Update)) == ScreenDelta::Update &&
            Decoded.Move.From.W == 1920 && !Decoded.Tile.Box.W, "move-only update lost");
        Delta.Move.Y = 17;
        Check(Delta.Pack(ScreenDelta::Update).empty(), "out-of-bounds move accepted");
        std::cout << "PASS dense tile pixel equality, move-only, cache reference and bounded decoding\n";
    }

    auto VerifyVideo(const Fs::path& Root, bool Direct, bool Hevc, bool TrueColor, bool BackgroundOnly) -> void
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
            if (Mode >= 5)
            {
                for (unsigned I = 0; I < std::min(Mode - 4, 3u); ++I)
                    for (unsigned Y = 0; Y < 32; ++Y)
                        for (unsigned X = 0; X < 96; ++X)
                            Pixels[(Y + 64) * W + 64 + I * 128 + X] =
                                (X / 12 + Y) % 2 ? 0xffa04030u : 0xff11a5deu;
            }
            if (Mode == 8)
            {
                for (unsigned Y = 0; Y < 48; ++Y)
                    for (unsigned X = 0; X < 64; ++X)
                        Pixels[(Y + 128) * W + 64 + X] = (X + Y) % 2 ? 0xff00bc99u : 0xfffc0213u;
            }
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
        unsigned WaitIndex = 0;
        const auto Wait = [&](auto Ready)
        {
            ++WaitIndex;
            const auto Until = lr::Clock::now() + std::chrono::seconds(10);
            while (lr::Clock::now() < Until)
            {
                if (Ready(Viewer.Snapshot().Session)) return;
                std::this_thread::sleep_for(std::chrono::milliseconds(25));
            }
            const auto State = Viewer.Snapshot();
            const auto HostState = Host.Snapshot().Session.Video;
            std::cerr << "condition " << WaitIndex << " timed out, recording=" << State.Session.Recording
                      << " phase=" << static_cast<unsigned>(State.Session.Phase) << " frames=" << State.Session.Video.Frames
                      << " sent=" << HostState.Frames << " regions=" << State.Session.Video.RegionFrames
                      << " sentRegions=" << HostState.RegionFrames << " repairs=" << HostState.RegionRepairs
                      << " skip=" << HostState.UnchangedFrames << " saver=" << State.Session.Video.DynamicSaver
                      << " hostSaver=" << HostState.DynamicSaver << " generation=" << State.Session.Generation
                      << " minimized=" << IsIconic(GetAncestor(Window, GA_ROOT)) << std::endl;
            throw std::runtime_error("data saver validation timed out " + State.Status + " | " +
                State.Session.QualityFallback + " | " + Host.Snapshot().Status);
        };
        Host.Listen(Loopback);
        Wait([&](const auto&) { return Host.Snapshot().LanListening; });
        lr::QualityPolicy Policy;
        auto Quality = Hevc ? lr::VideoConfig{1920, 1080, 60, 12000, 35, false, lr::VideoCodec::Hevc}
                            : lr::Compatible;
        if (TrueColor) Quality.Chroma = lr::VideoChroma::Yuv444;
        Viewer.Connect(Sender.Fingerprint, Target, Quality, Window, lr::Clock::now(), Policy);
        Wait([&](const auto& State) { return State.Phase == lr::Phase::Streaming && State.Video.Frames >= 10; });
        const auto Baseline = Viewer.Snapshot().Session;
        Check(Baseline.Requested.Chroma == Quality.Chroma, "requested chroma was silently downgraded");
        Check(!TrueColor || Baseline.Video.Caps.find("Y444") != std::string::npos,
            "decoder did not negotiate true-color output");
        std::cout << "chroma=" << (TrueColor ? "444" : "420") << " backend=" << Baseline.Video.Backend
                  << " caps=" << Baseline.Video.Caps.substr(0, 160) << std::endl;
        const auto Generation = Baseline.Generation;
        std::array<std::uint64_t, 4> Normal{};
        for (const auto Pass : {0, 1, 2})
        {
            if (BackgroundOnly) break;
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
                // 真彩大画面与局部包走不同通道。切换后第一包的修复可能早于两秒采样窗。
                const auto BeforeSwitch = Host.Snapshot().Session.Video.RegionRepairs;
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
                          << " regionBytes=" << After.Video.RegionBytes - Before.Video.RegionBytes
                          << " transitionRepairs=" << SenderBefore.RegionRepairs - BeforeSwitch << std::endl;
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
                    bool Hit = false;
                    for (unsigned Try = 0; Try < 3 && !Hit; ++Try)
                    {
                        Scene = 0;
                        std::this_thread::sleep_for(std::chrono::milliseconds(300));
                        const auto BeforeTiles = Viewer.Snapshot().Session.Video;
                        for (const auto TileScene : {5, 6, 7})
                        {
                            Scene = TileScene;
                            std::this_thread::sleep_for(std::chrono::milliseconds(210));
                        }
                        const auto Tiled = Viewer.Snapshot().Session.Video;
                        if (Tiled.ReusedTiles == BeforeTiles.ReusedTiles) continue;
                        const auto Canvas = Viewer.CaptureScreenshot();
                        if (!Canvas || Canvas->Width != Quality.MaxWidth) continue;
                        const auto Pos = (64 * Canvas->Width + 320) * 4;
                        Hit = Canvas->Pixels[Pos] == 0xde && Canvas->Pixels[Pos + 1] == 0xa5 &&
                            Canvas->Pixels[Pos + 2] == 0x11;
                        std::cout << "tiles=" << Tiled.TileFrames - BeforeTiles.TileFrames << " cacheHits="
                                  << Tiled.ReusedTiles - BeforeTiles.ReusedTiles << " exact=" << Hit << std::endl;
                    }
                    Check(Hit, "dense tile did not reuse exact pixels");
                    const auto Refined = Host.Snapshot().Session.Video.RefinedTiles;
                    Scene = 8;
                    Wait([&](const auto&) { return Host.Snapshot().Session.Video.RefinedTiles > Refined; });
                    const auto RefinedCanvas = Viewer.CaptureScreenshot();
                    const auto At = (128 * Quality.MaxWidth + 64) * 4;
                    Check(RefinedCanvas && RefinedCanvas->Pixels[At] == 0x13 && RefinedCanvas->Pixels[At + 1] == 2 &&
                        RefinedCanvas->Pixels[At + 2] == 0xfc, "refinement did not correct lossy colors");
                    std::cout << "PASS progressive lossless restoration after video" << std::endl;
                }
            }
        }
        if (!Direct && !Hevc)
        {
            Scene = 2;
            Check(Surface.Background(Window, true), "could not minimize hidden test window");
            std::this_thread::sleep_for(std::chrono::milliseconds(1400));
            const auto First = Viewer.Snapshot().Session.Video.Frames;
            std::this_thread::sleep_for(std::chrono::milliseconds(2300));
            const auto Count = Viewer.Snapshot().Session.Video.Frames - First;
            Check(Count >= 1 && Count <= 4, "background video did not slow down");
            Check(Viewer.StartRecording(Root / "recording.mp4", Generation), "recording failed");
            std::this_thread::sleep_for(std::chrono::milliseconds(1200));
            const auto At = Viewer.Snapshot().Session.Video.Frames;
            std::this_thread::sleep_for(std::chrono::milliseconds(1400));
            Check(Viewer.Snapshot().Session.Video.Frames > At + 20, "recording remained throttled");
            std::cout << "minimized=" << Count << " recordedFrom=" << At << " through="
                      << Viewer.Snapshot().Session.Video.Frames << std::endl;
            Viewer.StopRecording();
            Check(Surface.Background(Window, false), "could not restore hidden test window");
            Wait([&](const auto& State) { return !State.Recording && State.Video.Frames > At + 65; });
            Check(Fs::file_size(Root / "recording.mp4") > 1024, "recorded video was empty");
            Check(Viewer.Snapshot().Session.Generation == Generation && !IsWindowVisible(Window), "window state changed");
            std::cout << "PASS minimized frames in 2.3s=" << Count << ", recording and restore passed" << std::endl;
        }
        Viewer.Disconnect();
        Wait([](const auto& State) { return State.Phase == lr::Phase::Disconnected; });
        if (BackgroundOnly) return;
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
    VerifyTileFormat();
    lr::media::Initialize({});
    const bool TrueColor = Argc == 2 && std::string_view(Argv[1]) == "--444";
    const bool Hevc = TrueColor || (Argc == 2 && std::string_view(Argv[1]) == "--hevc");
    if (Hevc && (!lr::media::SupportsHevcVideo(true, 1920, 1080, TrueColor) ||
                    !lr::media::SupportsHevcVideo(false, 1920, 1080, TrueColor))) return 77;
    const bool BackgroundOnly = Argc == 2 && std::string_view(Argv[1]) == "--background";
    VerifyVideo(Root / "rtc", false, Hevc, TrueColor, BackgroundOnly);
    if (!BackgroundOnly) VerifyVideo(Root / "direct", true, Hevc, TrueColor, false);
    return 0;
}
catch (const std::exception& Error)
{
    std::cerr << Error.what() << '\n';
    return 1;
}
