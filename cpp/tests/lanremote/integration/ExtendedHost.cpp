#include "DevPreviewHost.hpp"
#include "GameLibrary.hpp"
#include "GamepadHost.hpp"
#include <platform/windows/HostAudioControl.hpp>
#include "PreviewSnapshot.hpp"
#include "Runtime/AdaptiveBudget.hpp"
#include "Runtime/DeviceList.hpp"
#include "Runtime/Helpers.hpp"
#include <platform/phonecontrol/PhoneControl.hpp>
#include <platform/windows/detail/AdapterPolicy.hpp>
#include <platform/windows/detail/DiscoveryCache.hpp>
#include <runtime/terminal/TerminalHost.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>

namespace
{
    using namespace lr;
    using namespace lr::windows;

    auto Check(bool Condition, const char* Label) -> void
    {
        if (!Condition)
            throw std::runtime_error(Label);
    }

    auto CheckProxyRouting() -> void
    {
        using lr::windows::detail::AdapterKind;
        using lr::windows::detail::ClassifyAdapter;
        Check(ClassifyAdapter(true, nullptr, L"Wi-Fi") == AdapterKind::Physical, "hardware lost");
        Check(ClassifyAdapter(false, L"Wintun Userspace Tunnel", nullptr) == AdapterKind::Excluded,
            "unidentified tunnel became a LAN interface");
        for (const auto* Name : {L"Clash Verge", L"MiHoMo", L"FlClash", L"sing-box"})
        {
            Check(ClassifyAdapter(false, L"WireGuard Tunnel", Name) == AdapterKind::Excluded &&
                    ClassifyAdapter(true, Name, L"Ethernet") == AdapterKind::Excluded,
                "proxy adapter selected for discovery");
        }
        for (const auto* Name : {L"TAILSCALE", L"NetBird", L"ZeroTier", L"WireGuard", L"EasyTier"})
        {
            Check(ClassifyAdapter(false, L"Wintun Userspace Tunnel", Name) == AdapterKind::Mesh,
                "named mesh interface was lost");
        }
        Interface Tunnel{*IPv4::Parse("100.70.1.1"), 32, 13, "fixture"};
        const auto Remote = *IPv4::Parse("100.115.10.1");
        Check(!Tunnel.Allows(Remote), "non-mesh /32 accepted a remote host");
        Tunnel.Mesh = true;
        Check(Tunnel.Allows(Remote) && !Tunnel.Allows(Tunnel.Address) &&
                !Tunnel.Allows(*IPv4::Parse("100.128.0.1")), "invalid point-to-point scope");
        for (const auto* Text : {"198.18.0.1", "198.19.255.254"})
        {
            const auto Fake = *IPv4::Parse(Text);
            Check(!Fake.IsLocalRange() && !Fake.IsPublicUnicast() && !ValidHubAddress(Fake),
                "benchmark/fake-IP range treated as a real endpoint");
        }
        InternetSettings Saved;
        Saved.RouteMode = RouteMode::SplitProxy;
        Saved.Enabled = Saved.UseHub = true;
        Saved.HubAddress = *IPv4::Parse("127.0.0.1");
        Saved.HubCertificate = Digest{};
        Saved.Proxy = {ProxyType::HttpConnect, "127.0.0.1", 7890, {}, {}};
        const auto Loaded = DecodeInternet(EncodeInternet(Saved));
        Check(Loaded.RouteMode == RouteMode::SplitProxy && Loaded.Proxy == Saved.Proxy &&
                ProxyForHub(Loaded.RouteMode) && !runtime::HubOnlyReceiving(Loaded) &&
                ProxyForHub(RouteMode::Proxy) && !ProxyForHub(RouteMode::Automatic),
            "split proxy setting lost its route or local listener");
        std::cout << "PASS physical, mesh, proxy TUN, fake-IP and split proxy settings\n";
    }

    auto DecodePreviewFrame(std::span<const std::uint8_t> Body) -> std::optional<PreviewFrame>
    {
        if (Body.size() <= 12)
            return std::nullopt;
        PreviewFrame Out;
        std::uint64_t Ts = 0;
        for (std::size_t I = 0; I < 8; ++I)
            Ts = (Ts << 8) | Body[I];
        Out.CapturedAtEpochMs = Ts;
        Out.Width = static_cast<std::uint16_t>((static_cast<std::uint16_t>(Body[8]) << 8) | Body[9]);
        Out.Height = static_cast<std::uint16_t>((static_cast<std::uint16_t>(Body[10]) << 8) | Body[11]);
        Out.JpegBytes.assign(Body.begin() + 12, Body.end());
        return Out;
    }

    /** @brief f3f87b9。手机广播、账户、地址、别名及共享开关在工作区的组合。 */
    auto CheckDeviceRows() -> void
    {
        const Digest Self{1}, Other{2};
        const auto Local = IPv4{0x0a000001};
        const std::array Interfaces{Interface{Local, 24, 1, "local"}};
        const DevicePreferences Saved{{Other, {"alias", true, 31}}};
        DesktopState State;
        State.Account.LanTag.emplace();
        for (unsigned Mask = 0; Mask < 1024; ++Mask)
        {
            const bool Phone = Mask & 1;
            const bool HasId = Mask & 2;
            const bool Matching = Mask & 4;
            const bool IsSelf = Mask & 8;
            const bool IsLocal = Mask & 16;
            const bool Share = Mask & 32;
            const bool Direct = Mask & 64;
            const bool Ready = Mask & 128;
            const bool HasPrefs = Mask & 256;
            const bool Android = Mask & 512;
            DiscoveredDevice Device;
            Device.Name = "model";
            Device.MarketName = "phone";
            Device.System = Android ? "Android" : "Windows";
            Device.Address = {IsLocal ? Local : IPv4{0x0a000002}, Phone ? phone::PhoneControlPort : ControlPort};
            if (HasId)
                Device.Fingerprint = IsSelf ? Self : Other;
            if (Matching)
                Device.AccountTag = State.Account.LanTag;
            Device.TrustedLanDirect = Direct;
            Device.LanShare = Share;
            Device.PhoneReady = Ready;
            const bool Identified = HasId && (Matching || Direct || (Phone && Share));
            const bool Visible = !IsLocal && !(HasId && IsSelf) && (!Phone || Identified);
            const auto Rows = runtime::DeviceRows(State, Self, {&Device, 1}, Interfaces,
                HasPrefs ? Saved : DevicePreferences{});
            Check(Rows.size() == (Visible ? 1u : 0u), "unexpected device visibility");
            if (!Visible)
                continue;
            const auto& Row = Rows[0];
            const bool Alias = Identified && HasPrefs;
            Check(Row.PhoneHost == Phone && Row.PhoneReady == (Phone && Ready) &&
                Row.LanShare == (Phone && Share) && Row.TrustedLanDirect == (Identified && Direct) &&
                Row.Account == (HasId && Matching) && Row.AccountOnline == Row.Account && !Row.Trusted &&
                Row.HasAlias == Alias && Row.Pinned == Alias && Row.LastConnected == (Alias ? 31 : 0) &&
                Row.Id == (Identified ? Hex(Other) : Device.Address.Ip.Str()) &&
                Row.Name == (Alias ? "alias" : Phone && Android ? "phone" : "model"),
                "merged device lost its identity or capability");
        }
        const Digest Next{3};
        const Address A{IPv4{0x0a000004}}, B{IPv4{0x0a000005}};
        State.Peers = {{Other, "first", A}, {Next, "second", B}};
        const std::array More{Peer{Next, "ignored", A, true}, Peer{Next, "still ignored", A, false}};
        runtime::MergeReceiverPeers(State.Peers, More);
        Check(State.Peers.size() == 2 && State.Peers[1].Address == B && !State.Peers[1].Direct,
            "receiver overwrote a paired device address");
        const std::array Devices{DiscoveredDevice{"old", "Linux", A, {}, {}},
            DiscoveredDevice{"second", "Windows", A, Next, {}, true},
            DiscoveredDevice{"second", "Windows", B, Next, {}}};
        const auto Rows = runtime::DeviceRows(State, Self, Devices, {}, {});
        Check(Rows.size() == 2 && Rows[0].Id == Hex(Other) && !Rows[0].TrustedLanDirect &&
            Rows[1].Id == Hex(Next) && Rows[1].Address == A && Rows[1].TrustedLanDirect,
            "matching address absorbed another device's discovery flags");
        const auto Reused = runtime::DeviceRows(State, Self, {&Devices[1], 1}, {}, {});
        const auto Old = std::ranges::find(Reused, Hex(Other), &runtime::DeviceRow::Id);
        Check(Old != Reused.end() && !Old->Nearby && !Old->TrustedLanDirect,
            "old peer became visible when a new one reused the address");
    }

    auto CheckDiscoveryCache() -> void
    {
        using namespace std::chrono_literals;
        for (const std::string Port : {"0", "65535", "65536", "4294967297", "-1", ""})
        {
            const bool Valid = Port == "65535";
            std::string Offer = std::string(runtime::DirectVideoOfferPrefix) + Port + ":" +
                std::string(64, 'a') + "\r\n";
            std::string Answer = std::string(runtime::DirectVideoAnswerPrefix) + Port + "\r\n";
            std::uint16_t Value = 0;
            Digest Key{};
            Check(runtime::StripDirectVideoOffer(Offer, Value, Key) == Valid &&
                runtime::StripDirectVideoAnswer(Answer).has_value() == Valid,
                "invalid video port accepted or valid port rejected");
        }
        lr::windows::detail::DiscoveryCache Cache;
        const auto Start = Clock::time_point{};
        const Address A{IPv4{0x0a000002}}, B{IPv4{0x0a000003}};
        DiscoveredDevice First{"first", "Windows", A, Digest{1}, AccountTagDigest{7}, true};
        DiscoveredDevice Second{"second", "Windows", B, Digest{2}, {}};
        Check(Cache.Observe(First, Start, 15s) && Cache.Observe(Second, Start, 15s), "missing discovery");
        Second.Address = A;
        Check(Cache.Observe(Second, Start + 1s, 15s), "DHCP reassignment not propagated");
        Check(Cache.Snapshot(Start + 1s) == std::vector{Second}, "stale account tag or address survived");
        Check(!Cache.Observe({"legacy", "Windows", A}, Start + 2s, 30s), "legacy data replaced identity");
        Second.AccountTag = AccountTagDigest{9};
        Check(Cache.Observe(Second, Start + 2s, 15s), "login was not visible");
        Second.AccountTag.reset();
        Check(Cache.Observe(Second, Start + 2s, 15s) && !Cache.Snapshot(Start + 2s)[0].AccountTag,
            "signed out device retained the account tag");
        Second.PhoneReady = true;
        Check(Cache.Observe(Second, Start + 3s, 15s), "phone readiness did not notify UI");
        Check(!Cache.Expire(Start + 17s) && Cache.Expire(Start + 18s), "wrong beacon deadline");
        for (unsigned Index = 0; Index < 65; ++Index)
        {
            First.Address.Ip.Value = 0x0a000010u + Index;
            First.Fingerprint = Digest{static_cast<std::uint8_t>(Index)};
            Check(Cache.Observe(First, Start + 20s, 15s) == (Index < 64), "discovery cap was ignored");
        }
        Check(Cache.Observe(Second, Start + 36s, 15s), "expired slots held discovery capacity");
        First.Address = {A.Ip, phone::PhoneControlPort};
        Check(Cache.Observe(First, Start + 36s, 15s) && Cache.Snapshot(Start + 36s).size() == 2,
            "different control ports at the same address were merged");
        const std::array Original{Interface{IPv4{0x0a000001}, 24, 2, "original"}};
        const std::array Moved{Interface{IPv4{0x0a000101}, 24, 3, "moved"}};
        Check(!Cache.KeepNetworks(Original) && Cache.KeepNetworks(Moved) && Cache.Snapshot(Start + 36s).empty(),
            "network transition kept stale candidates or erased live candidates");
        Check(Cache.Observe(Second, Start + 36s, 15s), "network could not be repopulated");
        Check(Cache.KeepNetworks({}) && Cache.Snapshot(Start + 37s).empty(), "disabled discovery kept peers");
    }

    auto CheckFormatConfirmation()
        -> void
    {
        using namespace std::chrono_literals;
        const VideoFormat Prior{1920, 1080, 60, 12000};
        for (unsigned I = 0; I < 256; ++I)
        {
            const VideoFormat Reply{Prior.Width + (I & 1), Prior.Height + (I & 2),
                Prior.Fps + (I & 4), Prior.Kbps + (I & 8)};
            const auto Ack = (I & 16) ? std::optional<VideoFormat>{} : std::optional{Reply};
            media::FrameSample Stats{};
            Stats.Frames = 99 + ((I >> 5) & 1);
            Stats.Width = Prior.Width - (I & 64);
            Stats.Height = Prior.Height - (I & 128);
            Check((Ack == Prior) == ((I & 31) == 0), "wrong format reply accepted");
            Check(runtime::FreshVideoFrame(Stats, Prior, 99) == ((I & 224) == 32),
                "old or mismatched frame accepted");
        }
        for (int Arrival = 0; Arrival <= 2400; ++Arrival)
        {
            auto Elapsed = 0ms;
            while (Elapsed.count() < Arrival)
            {
                Elapsed += runtime::FormatCheckDelay(Elapsed);
            }
            const int Interval = Arrival <= 105 ? 5 : 35;
            Check(Elapsed.count() == ((Arrival + Interval - 1) / Interval) * Interval,
                "missed format confirmation interval");
        }
    }

    auto CheckSourceLimits()
        -> void
    {
        for (const int Width : {3840, 7679, 7680, 7681})
        {
            for (const int Height : {2160, 4319, 4320, 4321})
            {
                for (const unsigned Hz : {15u, 29u, 30u, 60u, 120u, 240u})
                {
                    for (unsigned Flags = 0; Flags < 4; ++Flags)
                    {
                        const DisplayInfo Screen{0, {0, 0, Width, Height}, Hz, (Flags & 1) != 0};
                        const bool Native = Width == 7680 && Height == 4320 && Hz >= 30;
                        std::optional<Rejection> Expected;
                        if (!Native)
                        {
                            Expected = Rejection::Display;
                        }
                        else if (Flags == 2)
                        {
                            Expected = Rejection::Hdr;
                        }
                        for (auto Request : EightK)
                        {
                            Request.Color = Flags & 2 ? VideoColor::Hdr10 : VideoColor::Sdr;
                            Check(runtime::CheckVideoSource(Request, Screen) == Expected,
                                "incorrect 8K display preflight");
                            const auto Fitted = runtime::FitVideoConfigToSource(Request, Width, Height, Hz);
                            Check(Fitted.Fps == std::min(Hz, Request.Fps), "source FPS cap changed");
                        }
                    }
                }
            }
        }
    }

    auto CheckAutomaticBudget()
        -> void
    {
        using namespace std::chrono_literals;
        Check(runtime::AutoBudgetEligible(AutomaticQuality) &&
                runtime::AutoBudgetEligible(CompatibilityQuality),
            "automatic presets did not use the automatic budget");
        Check(AutomaticQuality.AdaptFps && !AutomaticQuality.AdaptSize &&
                AutomaticQuality.AdaptBitrate && AutomaticQuality.Mode == QualityMode::Performance,
            "default automatic preset must create the adaptation layer");
        auto Manual = AutomaticQuality;
        Manual.AdaptBitrate = false;
        Check(!runtime::AutoBudgetEligible(Manual) && !runtime::AutoBudgetEligible(QualityPolicy{}),
            "manual bitrate or the default custom policy entered the automatic budget");
        Check(runtime::CapAutomaticStartKbps(115200, AutomaticQuality, false) == 40000 &&
                runtime::CapAutomaticStartKbps(115200, AutomaticQuality, true) == 115200 &&
                runtime::CapAutomaticStartKbps(20000, AutomaticQuality, false) == 20000 &&
                runtime::CapAutomaticStartKbps(115200, Manual, false) == 115200 &&
                runtime::CapAutomaticStartKbps(115200, QualityPolicy{}, false) == 115200,
            "automatic public start budget boundary");

        {
            auto Wide = AutomaticVideo;
            Wide.Fps = 144;
            const SourceCapabilities Source{3840, 2160, 144, false, true};
            const bool Hevc = media::SupportsHevcVideo(false, 3840, 2160, false);
            const auto Wan = runtime::ResolveSourceQuality(Wide, AutomaticQuality, Source, false, 144, 0);
            const auto Lan =
                runtime::ResolveSourceQuality(Wide, AutomaticQuality, Source, true, 144, 1000000);
            Check(Wan.Kbps <= runtime::PublicAutoTargetKbps && Wan.Kbps < 115200,
                "public automatic start exceeded its budget");
            if (Hevc)
            {
                Check(Wan.Kbps == runtime::PublicAutoTargetKbps && Wan.Fps == 144 &&
                        Lan.Kbps == 192000 && Lan.Fps == 144,
                    "HEVC automatic public budget or local high refresh profile");
            }
            else
            {
                Check(Wan.Fps == 60 && Lan.Fps == 60 && Lan.Kbps <= 80000,
                    "software H.264 fallback lost its automatic stream");
            }
            auto Limited = Wide;
            Limited.NetworkKbps = 20000;
            const auto LimitedResult =
                runtime::ResolveSourceQuality(Limited, AutomaticQuality, Source, false, 144, 0);
            Check(LimitedResult.Kbps <= 16000, "public budget exceeded the user network limit");
            auto Fixed = AutomaticQuality;
            Fixed.AdaptBitrate = false;
            Check(runtime::ResolveSourceQuality(Wide, Fixed, Source, false, 144, 0).Kbps == 12000,
                "manual bitrate was changed by the public auto budget");
            // 核对非 NVIDIA 主机 HEVC 失败时关闭 AllowHevc 能平滑降级至硬件 H.264 而非死循环。
            const auto NoHevc = runtime::ResolveSourceQuality(
                Wide, AutomaticQuality, Source, true, 144, 1000000, false);
            Check(NoHevc.Codec == VideoCodec::H264, "HEVC fallback must descend to H.264");
            std::cout << "automatic budget: public target cap=" << runtime::PublicAutoTargetKbps
                      << " kbps WAN actual=" << Wan.Kbps << " LAN actual=" << Lan.Kbps
                      << " WAN fps=" << Wan.Fps << " LAN fps=" << Lan.Fps
                      << " user20M actual=" << LimitedResult.Kbps << " kbps\n";
        }

        const auto Start = Clock::time_point{} + std::chrono::seconds(1000);
        auto Quiet = runtime::BudgetSample{};
        Quiet.TargetFps = 60;
        Quiet.SenderActive = true;
        Quiet.AvailableKbps = 100000;
        runtime::AdaptiveBudget Budget(40000, Start);
        Check(Budget.LevelCount() == 3 && Budget.TargetKbps() == 40000 && Budget.FullKbps() == 40000 &&
                Budget.Level() == 0,
            "automatic budget levels");
        for (int Tick = 0; Tick < 10; ++Tick)
        {
            Check(!Budget.Sample(Quiet, Start + std::chrono::seconds(Tick)), "warmup changed budget");
        }
        Clock::time_point Cursor = Start + std::chrono::seconds(9);
        const auto Until = [&](const runtime::BudgetSample& Sample, int Limit)
            -> std::optional<runtime::BudgetChange>
        {
            for (int Tick = 0; Tick < Limit; ++Tick)
            {
                Cursor += std::chrono::seconds(1);
                if (auto Change = Budget.Sample(Sample, Cursor))
                {
                    return Change;
                }
            }
            return std::nullopt;
        };
        const auto First = Until(Quiet, 20);
        Check(First && First->Kbps == 32000 && !First->Restored, "first low-activity step");
        const auto Second = Until(Quiet, 20);
        Check(Second && Second->Kbps == 26000 && !Second->Restored, "second low-activity step");
        Check(!Until(Quiet, 30), "budget stepped below its 65 percent clarity floor");

        auto Busy = Quiet;
        Busy.ActiveFps = 15.0; // 25% activity >= 18% BusyRatio
        Busy.AvailableKbps = 20000;
        Check(!Until(Busy, 10), "restore ignored the available-bandwidth boundary");
        Busy.AvailableKbps = 0;
        const auto Restored = Until(Busy, 5);
        Check(Restored && Restored->Kbps == 40000 && Restored->Restored && Budget.Level() == 0,
            "busy activity did not restore full ceiling promptly");
        Check(!Until(Busy, 6), "budget rose above its ceiling");

        // 从后台恢复后，之前的低活动样本不应跨过采样空窗触发降档。
        Check(!Until(Quiet, 9), "short low activity lowered bitrate");
        Cursor += std::chrono::seconds(30);
        Check(!Until(Quiet, 9), "pause counted as uninterrupted activity");
        Check(Until(Quiet, 5).has_value(), "quiet activity did not resume after the pause");
        Busy.AvailableKbps = 49999;
        Check(!Until(Busy, 4), "restore exceeded the 80 percent ceiling");
        Busy.AvailableKbps = 50000;
        const auto Capped = Until(Busy, 4);
        Check(Capped && Capped->Kbps == 40000, "a capped connection could not restore its initial target");

        Budget.Rebase(20000, Cursor);
        Check(Budget.TargetKbps() == 20000 && Budget.FullKbps() == 20000 && Budget.Level() == 0 &&
                Budget.LevelCount() == 3,
            "adaptive downgrade did not rebase the budget");
        const auto Rebased = Until(Quiet, 20);
        Check(Rebased && Rebased->Kbps == 16000, "rebased budget kept the old ceiling");

        runtime::AdaptiveBudget Band(40000, Start);
        auto Middle = Quiet;
        Middle.ActiveFps = 7.2; // 12% inside narrow [8%, 18%) hysteresis band
        for (int Tick = 0; Tick < 60; ++Tick)
        {
            Check(!Band.Sample(Middle, Start + std::chrono::seconds(Tick)), "hysteresis band moved");
        }
        runtime::AdaptiveBudget Silent(40000, Start);
        auto Inactive = Quiet;
        Inactive.SenderActive = false;
        for (int Tick = 0; Tick < 60; ++Tick)
        {
            Check(!Silent.Sample(Inactive, Start + std::chrono::seconds(Tick)), "static dedup moved budget");
        }
        runtime::AdaptiveBudget Pressured(40000, Start);
        for (int Tick = 0; Tick < 18; ++Tick)
        {
            Check(!Pressured.Sample(Quiet, Start + std::chrono::seconds(Tick)), "quiet pressure prefix");
        }
        auto Pressed = Quiet;
        Pressed.Pressure = true;
        Check(!Pressured.Sample(Pressed, Start + std::chrono::seconds(18)),
            "pressure did not clear quiet timer");
        for (int Tick = 19; Tick < 29; ++Tick)
        {
            Check(!Pressured.Sample(Quiet, Start + std::chrono::seconds(Tick)),
                "pressure did not reset quiet timer");
        }
        const auto PressuredStep = Pressured.Sample(Quiet, Start + std::chrono::seconds(29));
        Check(PressuredStep && PressuredStep->Kbps == 32000, "quiet decay after pressure");
        Check(runtime::AdaptiveBudget(500, Start).LevelCount() == 1, "floor-only budget must be inert");
        // L1.6: 排队超过 50ms 立即触发降档（无需等待 QuietDelay 10 秒）
        runtime::AdaptiveBudget QueueBudget(40000, Start);
        const auto QueueSpike = QueueBudget.Sample({40000, 60.0, 60, true, false, 65.0}, Start + 12s);
        Check(QueueSpike.has_value() && !QueueSpike->Restored && QueueSpike->Kbps < 40000,
            "queue delay >50ms must immediately step down bitrate");
    }

    auto CheckMediaProgress()
        -> void
    {
        using namespace std::chrono_literals;
        SessionInfo Info;
        for (const auto Stage : {Phase::Disconnected, Phase::Authenticating, Phase::Confirmation,
                 Phase::Negotiating, Phase::Streaming, Phase::Reconnecting})
        {
            Info.Phase = Stage;
            for (const auto Codec : {VideoCodec::H264, VideoCodec::Av1, VideoCodec::Hevc})
            {
                for (unsigned Flags = 0; Flags < 4; ++Flags)
                {
                    Info.Requested.Codec = Codec;
                    Info.Requested.Software = Flags & 1;
                    Info.Requested.Chroma = (Flags & 2) ? VideoChroma::Yuv444 : VideoChroma::Yuv420;
                    const bool Busy = Stage == Phase::Authenticating || Stage == Phase::Confirmation ||
                        Stage == Phase::Negotiating || Stage == Phase::Reconnecting;
                    Check(runtime::DeferHardwarePreload(Info) == (Busy && Codec == VideoCodec::H264 &&
                        Flags == 1), "wrong background preparation policy");
                }
            }
        }
        runtime::HostCapturePlan Plan;
        for (const bool Audio : {false, true})
        {
            Plan.ShareAudio = Audio;
            for (const auto Rate : {0u, 1u, 500u, 12000u, MaxNetworkKbps})
            {
                Plan.Capture.NetworkKbps = Rate;
                Check(Plan.GatherEarly() == (!Audio && Rate == 0), "offer preceded media parameters");
            }
        }

        // 两个远端计数都在增长，两个本地计数都停滞，且未进入输入恢复，才开始累计。
        const auto Origin = Clock::time_point{} + 10s;
        for (unsigned Mask = 0; Mask < 64; ++Mask)
        {
            runtime::ViewerAttemptContext Attempt;
            if (Mask & 1)
            {
                Attempt.PreviousRemote.emplace();
            }
            const std::array<std::uint64_t, 6> Remote{Mask & 2u, Mask & 4u};
            media::Stats Local{};
            Local.Frames = Mask & 8;
            Local.RtpBytes = Mask & 16;
            Attempt.Stamp = Origin;
            Attempt.MissingRtpSince = Origin - 4s;
            const bool Active = !(Mask & 32) && Attempt.SenderActive(Remote);
            Check(Attempt.MediaStalled(Active, Local, Origin + 1s) == (Mask == 7), "spurious restart");
            Check(Attempt.MissingRtpSince.has_value() == (Mask == 7), "recovery timer did not reset");
        }

        for (int Millis = 250; Millis <= 5000; ++Millis)
        {
            runtime::ViewerAttemptContext Attempt;
            Attempt.Stamp = Origin;
            const auto First = Origin + std::chrono::milliseconds(Millis);
            Check(!Attempt.MediaStalled(true, {}, First), "one delayed sample forced a restart");
            Attempt.Stamp = First;
            Check(Attempt.MediaStalled(true, {}, First + 250ms) == (Millis >= 3750),
                "four-second recovery threshold shifted");
            Check(!Attempt.MediaStalled(false, {}, First + 500ms) && !Attempt.MissingRtpSince,
                "static desktop kept an old timer");
        }
    }
}

auto main() -> int
try
{
    CheckSourceLimits();
    CheckProxyRouting();
    CheckDeviceRows();
    CheckDiscoveryCache();
    std::cout << "DHCP reuse, discovery expiration, capacity and network switch passed\n";
    std::cout << "1024 native workspace visibility combinations and address collisions passed\n";
    CheckFormatConfirmation();
    CheckMediaProgress();
    CheckAutomaticBudget();
    // 0.6.28/29 画质分类允许中继和主控共用地址，普通对端路由仍排除自身。
    for (unsigned I = 1; I < 255; ++I)
    {
        const Interface Nic{IPv4{0xc0a80100u + I}, 24, 7, "fixture"};
        Check(!Nic.Allows(Nic.Address), "self must not become a peer route");
        for (const auto Path : {MediaRoute::Lan, MediaRoute::Internet, MediaRoute::TurnUdp, MediaRoute::TurnTls})
        {
            for (unsigned Flags = 0; Flags < 4; ++Flags)
            {
                const bool ViaHub = (Flags & 1) != 0;
                const bool Proxied = (Flags & 2) != 0;
                for (const auto Address : {Nic.Address.Value, 0xc0a80101u, 0xc0a801feu,
                         0xc0a80100u, 0xc0a801ffu, 0xc0a80201u, 0xc0000201u})
                {
                    const bool SameLink = Address > 0xc0a80100u && Address < 0xc0a801ffu;
                    const bool Local = Path == MediaRoute::Lan ||
                        (Path == MediaRoute::TurnUdp && Flags == 1 && SameLink);
                    Check(runtime::LocalQualityPath(Path, ViaHub, Proxied, IPv4{Address}, Nic) == Local,
                        "wrong local quality path");
                }
            }
        }
        QualityPolicy Fixed;
        Fixed.AdaptBitrate = false;
        const SourceCapabilities Source{640 + 4 * I, 360 + 2 * I, I};
        const auto A = runtime::ResolveSourceQuality(Balanced, Fixed, Source, true, 144, 1000000);
        const auto B = runtime::ResolveWindowQuality(Balanced, Fixed, Source, true, nullptr, {});
        Check(A.MaxWidth == B.MaxWidth && A.MaxHeight == B.MaxHeight && A.Codec == B.Codec &&
                A.Fps == B.Fps && A.Kbps == B.Kbps && B.Kbps == Balanced.Kbps, "ignored local limits");
    }

    for (const bool Local : {false, true})
    {
        auto Policy = AutomaticQuality;
        Policy.DataSaver = true;
        const auto Dynamic = runtime::ResolveSourceQuality(AutomaticVideo, Policy,
            {3840, 2160, 144}, Local, 165, 1000000);
        Check(Dynamic == runtime::ResolveSourceQuality(AutomaticVideo, AutomaticQuality,
            {3840, 2160, 144}, Local, 165, 1000000), "dynamic saver changed automatic source quality");
    }

    {
        auto Video = AutomaticVideo;
        Video.Fps = 144;
        const SourceCapabilities Display{3840, 2160, 144};
        const auto Auto = InitialSourceQuality(Video, Display, VideoCodec::Hevc, true);
        const auto Internet = InitialSourceQuality(Video, Display, VideoCodec::Hevc, false);
        Check(Auto.Kbps == 192000 && Internet.Kbps == 115200, "4K144 automatic bitrate");
        auto Manual = Auto;
        Manual.Kbps = 100000;
        Check(VideoForWire(Manual).Kbps == 100000, "manual HEVC target");
        Manual.NetworkKbps = 100000;
        Check(VideoForWire(Manual).Kbps == 80000, "explicit 100 Mbps network budget");
        Manual.Codec = VideoCodec::H264;
        Check(VideoForWire(Manual).Kbps == 50000, "H.264 encoder limit");
        auto Fixed = AutomaticQuality;
        Fixed.AdaptBitrate = false;
        Check(runtime::ResolveSourceQuality(Video, Fixed, Display, true, 144, 1000000).Kbps == 12000,
            "explicit 12 Mbps target confused with auto");
        std::cout << "4K144 HEVC strategy base estimate (Before public cap): LAN=192000 WAN=115200"
                     " manual=100000 budget=80000 H264=50000 kbps\n";
    }

    // G03: GamepadHost 4-slot state & disconnect release-all
    GamepadHost Pads;
    Pads.Apply({InputKind::Gamepad, static_cast<std::uint16_t>((1u << 8) | 0u), 0x1001u});
    Pads.Apply({InputKind::Gamepad, static_cast<std::uint16_t>((1u << 8) | 1u),
        static_cast<std::uint16_t>(static_cast<std::int16_t>(-12000))});
    const auto ActiveState = Pads.Slot(1);
    Check(ActiveState.Connected && ActiveState.Buttons == 0x1001u && ActiveState.LeftStickX == -12000,
        "gamepad state stored");
    Pads.ReleaseAll();
    const auto ClearedState = Pads.Slot(1);
    Check(!ClearedState.Connected && ClearedState.Buttons == 0 && ClearedState.LeftStickX == 0,
        "gamepad release-all clears stuck inputs");

    // V2.2: deadzone zeroing & rumble callback teardown safety
    Pads.SetDeadzone(2400u);
    Pads.Apply({InputKind::Gamepad, static_cast<std::uint16_t>((0u << 8) | 1u), 1000u});
    Check(Pads.Slot(0).LeftStickX == 0, "deadzone must zero small stick drift");
    Pads.Apply({InputKind::Gamepad, static_cast<std::uint16_t>((0u << 8) | 1u), 32767u});
    Check(Pads.Slot(0).LeftStickX == 32767, "deadzone must keep full deflection");
    Pads.SetDeadzone(0u);
    Pads.SetRumbleCallback([](const GamepadRumble&) {});
    Pads.SetRumbleCallback({});
    Pads.ReleaseAll();

    // V1.5: Host audio mute isolation status naming & AudioDeviceWatcher RAII safety
    Check(EvaluateHostMuteIsolation(false) == HostMuteIsolationStatus::Disabled,
        "disabled mute isolation must report Disabled");
    Check(std::string_view(HostMuteIsolationName(HostMuteIsolationStatus::Disabled)) == "disabled" &&
            std::string_view(HostMuteIsolationName(HostMuteIsolationStatus::ActiveVirtualEndpoint)) ==
                "active_virtual_endpoint" &&
            std::string_view(HostMuteIsolationName(HostMuteIsolationStatus::RequiresVirtualAudioEndpoint)) ==
                "requires_virtual_audio_endpoint",
        "HostMuteIsolationName mismatch");
    {
        AudioDeviceWatcher Watcher([] {});
    }

    // T08: DevPreviewHost loopback restriction, TTL expiry & instant revoke
    DevPreviewHost PreviewHost;
    Check(DevPreviewHost::ValidLoopbackTarget("127.0.0.1", 3000) &&
            DevPreviewHost::ValidLoopbackTarget("localhost", 5173) &&
            !DevPreviewHost::ValidLoopbackTarget("192.168.1.5", 3000) &&
            !DevPreviewHost::ValidLoopbackTarget("127.0.0.1", 80),
        "dev preview allows loopback high ports only");
    const auto Start = std::chrono::steady_clock::now();
    const auto Lease = PreviewHost.OpenLease("peer-1", "web-app", 5173, std::chrono::seconds(60), Start);
    Check(Lease.has_value(), "lease opened");
    Check(PreviewHost.IsActive(Lease->LeaseId, "peer-1", Start + std::chrono::seconds(30)), "lease active before TTL");
    Check(!PreviewHost.IsActive(Lease->LeaseId, "peer-2", Start + std::chrono::seconds(30)),
        "lease scoped to owner peer");
    Check(!PreviewHost.IsActive(Lease->LeaseId, "peer-1", Start + std::chrono::seconds(61)),
        "lease expires after TTL");
    Check(PreviewHost.RevokeLease(Lease->LeaseId), "lease revoked cleanly");

    // G05: GameLibrary curated entries & uninstalled detection
    const auto TempDir = std::filesystem::temp_directory_path() / "lanremote-game-test";
    std::filesystem::create_directories(TempDir);
    const auto DummyExe = TempDir / "demo-game.exe";
    {
        std::ofstream Out(DummyExe, std::ios::binary);
        Out << "stub";
    }
    GameLibrary Library;
    Library.Upsert({"game-1", "Demo Racer", DummyExe, "racer-preset", false});
    Library.Upsert({"game-2", "Missing RPG", TempDir / "missing.exe", "rpg-preset", false});
    Check(Library.Find("game-1")->Installed && !Library.Find("game-2")->Installed,
        "game library detects installed vs uninstalled targets");
    std::string LaunchError;
    Check(!Library.Launch("game-2", LaunchError) && !LaunchError.empty(),
        "launching uninstalled game returns actionable error");
    Check(!Library.Launch("unknown-id", LaunchError), "launching unregistered game refused");
    const auto EncodedGames = Library.EncodeReply();
    const std::string GamesText(EncodedGames.begin(), EncodedGames.end());
    Check(GamesText.find("game-1\tDemo Racer\tracer-preset\t1\n") != std::string::npos &&
            GamesText.find("game-2\tMissing RPG\trpg-preset\t0\n") != std::string::npos,
        "game library TSV encoding");
    std::error_code CleanupError;
    std::filesystem::remove_all(TempDir, CleanupError);

    // W02: PreviewFrame wire codec
    PreviewFrame Frame{1700000555000ull, 480, 270, {0xff, 0xd8, 0xff, 0xd9}};
    const auto Decoded = DecodePreviewFrame(EncodePreviewFrame(Frame));
    Check(Decoded.has_value() && Decoded->CapturedAtEpochMs == Frame.CapturedAtEpochMs &&
            Decoded->Width == 480 && Decoded->Height == 270 && Decoded->JpegBytes.size() == 4,
        "preview frame encode/decode round-trip");

    // T05/T06/T09: OSC 133 completion parser & terminal inventory codec
    const std::string Spoof = "stdout text saying 133;D;0 finished";
    Check(!terminal::ParseOsc133ExitCode(std::span<const std::uint8_t>(
              reinterpret_cast<const std::uint8_t*>(Spoof.data()), Spoof.size()))
               .has_value(),
        "plain stdout never spoofs OSC 133 completion");
    const std::string RealOsc = "build failed\x1b]133;D;2\x07next prompt";
    const auto Code = terminal::ParseOsc133ExitCode(std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(RealOsc.data()), RealOsc.size()));
    Check(Code.has_value() && *Code == 2, "real OSC 133 exit code parsed");

    const auto InvBytes = terminal::EncodeTerminalInventory(
        {{1, 4242, "Phone", true, "H:\\RemoteControl", "powershell", 1700000600, 1, 0, "abcd"}});
    const std::string InvText(InvBytes.begin(), InvBytes.end());
    Check(InvText.find("1\t4242\tPhone\t1\tpowershell\tH:\\RemoteControl\t1700000600\t1\t0\tabcd\n") == 0,
        "terminal inventory TSV encoding");

    std::cout << "Extended Windows host modules (Gamepad, DevPreview, GameLibrary, Preview, OSC133) passed\n";
    return 0;
}
catch (const std::exception& Failure)
{
    std::cerr << Failure.what() << '\n';
    return 1;
}
