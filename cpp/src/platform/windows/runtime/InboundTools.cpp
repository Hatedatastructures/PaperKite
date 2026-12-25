#include "Runtime/State.hpp"

#include <base/AsyncRuntime.hpp>
#include <base/Capabilities.hpp>
#include <platform/windows/Desktop.hpp>
#include <platform/windows/Display.hpp>
#include <platform/windows/ReceiverFiles.hpp>
#include <runtime/terminal/Terminal.hpp>

#include <algorithm>
#include <chrono>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace lr::windows
{
    auto DesktopService::State::HandleInboundToolRequest(const std::shared_ptr<ControlChannel>& Wire,
        const Digest& Fingerprint, const Message& First, bool LanAccountAuthorized,
        const std::function<bool()>& LinkAllowed)
        -> asio::awaitable<bool>
    {
        if ((First.Body.empty() || (First.Body.size() == 1 && First.Body[0] == 2)) &&
            First.Kind == Kind::ToolCapabilities)
        {
            const bool Shell = !Options.ManagedReceiver && terminal::Terminal::Available();
            const bool Files = Options.FileTransfer && Options.FileReceiving &&
                (!Options.ManagedReceiver || (Options.FileRelay && Options.FileRelay->Enabled()));
            const bool Clipboard = !Options.ManagedReceiver && HasClipboard();
            const std::uint8_t LegacyMask = static_cast<std::uint8_t>(
                (Files ? 1 : 0) | (Shell ? 2 : 0) |
                4 | (Clipboard ? 16 : 0));
            Bytes Capabilities{LegacyMask};
            if (!First.Body.empty())
            {
                HostCapabilityInputs CapIn{};
                CapIn.Files = Files;
                CapIn.FileResume = Files && !Options.ManagedReceiver;
                CapIn.Terminal = Shell;
                CapIn.TerminalSpectator = Shell;
                CapIn.RichClipboard = Clipboard;
                CapIn.MultiDisplay = Options.ListDisplays;
                CapIn.VirtualDisplay = Options.AllowVirtualDisplay &&
                    (Options.TestPattern || ProbeVirtualDisplay() == DisplayStatus::Available);
                CapIn.PrivacyScreen = !Options.ManagedReceiver;
                CapIn.Gamepad = GamepadHost::ProbeDriverPresent();
                CapIn.GameLibrary = !Options.ManagedReceiver;
                CapIn.PreviewWall = !Options.ManagedReceiver;
                CapIn.DevPreview = !Options.ManagedReceiver;
                CapIn.AudioUplink = !Options.ManagedReceiver && Options.ShareAudio;
                const auto Extended = BuildHostCapabilities(CapIn);
                const auto Bits = static_cast<std::uint64_t>(Extended);
                for (int Shift = 56; Shift >= 0; Shift -= 8)
                {
                    Capabilities.push_back(static_cast<std::uint8_t>((Bits >> Shift) & 0xffu));
                }
            }
            co_await Wire->Write(
                Kind::ToolCapabilitiesReply, std::move(Capabilities), runtime::WireWait);
            co_return true;
        }
        if (First.Kind == Kind::TerminalList && First.Body.empty())
        {
            const bool Authorized = Trust.Find(Fingerprint) != nullptr || LanAccountAuthorized;
            if (!Authorized || Options.ManagedReceiver)
            {
                co_await Reject(Wire, Rejection::Untrusted);
            }
            else
            {
                co_await Wire->Write(Kind::TerminalListReply,
                    terminal::EncodeTerminalInventory(Terminals.Inventory()), runtime::WireWait);
            }
            co_return true;
        }
        if (First.Kind == Kind::PreviewSnapshotReq)
        {
            const bool Authorized = Trust.Find(Fingerprint) != nullptr || LanAccountAuthorized;
            const bool Detail = (First.Body.size() == 2 || First.Body.size() == 2 + Digest{}.size()) &&
                First.Body[0] == 1 && (First.Body[1] == 2 || First.Body[1] == 3);
            const bool Native = Detail && First.Body[1] == 3;
            const bool WallpaperOnly = Detail || (First.Body.size() == 1 && First.Body[0] == 1);
            if (!WallpaperOnly && !First.Body.empty())
            {
                co_await Reject(Wire, Rejection::Protocol);
                co_return true;
            }
            if (!Authorized || (!WallpaperOnly && Options.ManagedReceiver))
            {
                co_await Reject(Wire, Rejection::Untrusted);
            }
            else if (!LinkAllowed() || !(Wire->ViaHub() ? CanUseRoute(MediaRoute::TurnTls, true)
                                                         : CanUseRoute(MediaRoute::Lan)))
            {
                co_await Reject(Wire, Rejection::Internet);
            }
            else if (WallpaperOnly)
            {
                // 磁盘和 WIC 不占用控制通道线程。撤销授权会替换缓存，即使重新配对也不交付旧响应。
                const auto Cache = WallpaperCache_;
                const auto Generation = AccountGeneration;
                const auto Tag = Account.LanTag;
                const bool DirectoryPeer = IsCachedAccountPeer(Fingerprint);
                const auto Guard = asio::make_work_guard(Io);
                const auto Read = [Cache, this, Detail, Native, Request = First.Body]
                {
                    std::scoped_lock Lock(Cache->Mutex);
                    Bytes Frame;
                    if (Options.TestPattern)
                    {
                        if (Options.TestWallpaper) Frame = Options.TestWallpaper();
                    }
                    else if (const auto Image = (Native ? Cache->Native : Detail ? Cache->Detail : Cache->Sampler)
                                  .CaptureWallpaper())
                    {
                        Frame = EncodePreviewFrame(*Image);
                    }
                    if (Detail && Request.size() > 2 && Frame.size() > PreviewSampler::HeaderBytes &&
                        std::ranges::equal(std::span(Request).subspan(2),
                            runtime::Sha256Concat({std::span(Frame).subspan(PreviewSampler::HeaderBytes)})))
                        return Bytes{PreviewSampler::Unchanged};
                    return Frame;
                };
                auto Body = co_await AsyncRuntime::CoRunCompute(AsyncRuntime::Shared().ComputePool(), Read);
                if (Closing || !Wire->Open()) co_return true;
                const auto Allowed = [&]
                {
                    const bool SameAccount = LanAccountAuthorized && Generation == AccountGeneration &&
                        Tag == Account.LanTag && (!DirectoryPeer || IsCachedAccountPeer(Fingerprint));
                    return !Closing && Wire->Open() && Cache == WallpaperCache_ && LinkAllowed() &&
                        (Trust.Find(Fingerprint) || SameAccount) && (Wire->ViaHub()
                            ? CanUseRoute(MediaRoute::TurnTls, true) : CanUseRoute(MediaRoute::Lan));
                };
                const auto Limit = Native ? PreviewSampler::NativeBytes
                    : Detail ? PreviewSampler::DetailBytes : PreviewSampler::MaxPayloadBytes;
                if (Body.size() > Limit + PreviewSampler::HeaderBytes) Body.clear();
                if (!Allowed())
                    co_await Reject(Wire, Rejection::Untrusted);
                else if (!Detail || Body.size() <= 1)
                    co_await Wire->Write(Kind::PreviewSnapshotData, std::move(Body), runtime::WireWait);
                else
                {
                    // TLS 有序可靠，首段前四字节为总长度。每段写入前重新核对撤权和路由状态。
                    const auto Total = Body.size();
                    for (std::size_t Offset = 0; Offset < Total; Offset += PreviewSampler::ChunkBytes)
                    {
                        if (!Allowed())
                        {
                            co_await Reject(Wire, Rejection::Untrusted);
                            break;
                        }
                        Bytes Part;
                        const auto End = std::min(Offset + PreviewSampler::ChunkBytes, Total);
                        Part.reserve(End - Offset + 4);
                        if (Offset == 0)
                        {
                            for (const unsigned Shift : {24u, 16u, 8u, 0u})
                                Part.push_back(static_cast<std::uint8_t>(Total >> Shift));
                        }
                        Part.insert(Part.end(), Body.begin() + Offset, Body.begin() + End);
                        co_await Wire->Write(Kind::PreviewSnapshotData, std::move(Part), runtime::WireWait);
                    }
                }
            }
            else
            {
                const auto Frame = Options.TestPattern ? std::nullopt
                    : Preview_.Capture(Privacy_.State().BlankDisplayActive, UserDesktopActive());
                co_await Wire->Write(Kind::PreviewSnapshotData,
                    Frame ? EncodePreviewFrame(*Frame) : Bytes{}, runtime::WireWait);
            }
            co_return true;
        }
        if (First.Kind == Kind::HostInfoReq && First.Body.empty())
        {
            const bool Authorized = Trust.Find(Fingerprint) != nullptr || LanAccountAuthorized;
            const bool AllowedRoute = Wire->ViaHub() ? CanUseRoute(MediaRoute::TurnTls, true)
                                                     : CanUseRoute(MediaRoute::Lan);
            if (!Authorized)
            {
                co_await Reject(Wire, Rejection::Untrusted);
            }
            else if (!AllowedRoute || !LinkAllowed())
            {
                co_await Reject(Wire, Rejection::Internet);
            }
            else if (Options.TestPattern)
            {
                auto Body = Options.TestHostInfo ? Options.TestHostInfo() : Bytes{};
                co_await Wire->Write(Kind::HostInfoReply, std::move(Body), runtime::WireWait);
            }
            else
            {
                const std::optional<IPv4> ActiveIp = ListenInterface
                    ? std::optional<IPv4>(ListenInterface->Address)
                    : std::nullopt;
                const auto VirtualStatus = Active && Active->Display.IsVirtual
                    ? DisplayStatus::Available
                    : ProbeVirtualDisplay();
                co_await Wire->Write(Kind::HostInfoReply, runtime::CollectHostSpecsJson(ActiveIp, VirtualStatus),
                    runtime::WireWait);
            }
            co_return true;
        }
        if (First.Kind == Kind::GameLibraryReq && First.Body.empty())
        {
            const bool Authorized = Trust.Find(Fingerprint) != nullptr || LanAccountAuthorized;
            if (!Authorized || Options.ManagedReceiver)
            {
                co_await Reject(Wire, Rejection::Untrusted);
            }
            else
            {
                Games_.RefreshInstalled();
                co_await Wire->Write(
                    Kind::GameLibraryReply, Games_.EncodeReply(), runtime::WireWait);
            }
            co_return true;
        }
        if (First.Kind == Kind::DevPreviewOpen && First.Body.size() >= 4)
        {
            const bool Authorized = Trust.Find(Fingerprint) != nullptr || LanAccountAuthorized;
            if (!Authorized || Options.ManagedReceiver)
            {
                co_await Reject(Wire, Rejection::Untrusted);
            }
            else
            {
                const auto Port = static_cast<std::uint16_t>(
                    (static_cast<std::uint16_t>(First.Body[0]) << 8) | First.Body[1]);
                const auto TtlSec = static_cast<std::uint16_t>(
                    (static_cast<std::uint16_t>(First.Body[2]) << 8) | First.Body[3]);
                const auto LabelBytes = std::min<std::size_t>(First.Body.size() - 4, 128);
                const std::string Label(
                    First.Body.begin() + 4, First.Body.begin() + 4 + LabelBytes);
                const auto Now = std::chrono::steady_clock::now();
                const auto Lease = DevPreview_.OpenLease(
                    Hex(Fingerprint), Label, Port, std::chrono::seconds(TtlSec), Now);
                if (!Lease)
                {
                    co_await Reject(Wire, Rejection::Unavailable);
                }
                else
                {
                    co_await Wire->Write(
                        Kind::DevPreviewData, EncodeDevPreviewReply(*Lease, Now), runtime::WireWait);
                }
            }
            co_return true;
        }
        if (First.Kind == Kind::DevPreviewClose)
        {
            const bool Authorized = Trust.Find(Fingerprint) != nullptr || LanAccountAuthorized;
            if (Authorized)
            {
                const std::string LeaseId(First.Body.begin(), First.Body.end());
                if (LeaseId.empty())
                {
                    DevPreview_.RevokePeer(Hex(Fingerprint));
                }
                else
                {
                    DevPreview_.RevokeLease(LeaseId);
                }
            }
            co_await Wire->Write(Kind::DevPreviewClose, {}, runtime::WireWait);
            co_return true;
        }
        if (First.Body.empty() && First.Kind == Kind::OpenFiles)
        {
            co_await HostFiles(Wire, Fingerprint, LanAccountAuthorized);
            co_return true;
        }
        if (First.Kind == Kind::ToolRequest && !First.Body.empty())
        {
            const auto* Saved = Trust.Find(Fingerprint);
            const bool Authorized = Saved != nullptr || LanAccountAuthorized;
            const bool Read = First.Body.front() == 1;
            const auto Text = std::span<const std::uint8_t>(First.Body).subspan(1);
            if (!Authorized || Options.ManagedReceiver || !HasClipboard() ||
                !InputDesktopIsDefault() ||
                (Read ? !Text.empty() : First.Body.front() != 2 || !ValidClipboardText(Text)))
            {
                co_await Reject(Wire, Rejection::Unavailable);
            }
            else
            {
                // 剪贴板强制默认双向自动同步，无需逐次审批弹窗，且支持在活跃远控会话中随时同步。
                ClipboardContent Value{ClipboardResult::Unavailable, {}};
                if (LinkAllowed() && InputDesktopIsDefault())
                {
                    if (Read)
                    {
                        Value = ReadClipboard();
                    }
                    else
                    {
                        Value.Result = WriteClipboard(Text);
                    }
                }
                Value.Text.insert(Value.Text.begin(), static_cast<std::uint8_t>(Value.Result));
                co_await Wire->Write(
                    Kind::ClipboardReply, std::move(Value.Text), runtime::WireWait);
            }
            co_return true;
        }
        if (First.Kind == Kind::OpenTerminal || First.Kind == Kind::OpenProjectTerminal)
        {
            const auto* Saved = Trust.Find(Fingerprint);
            const bool Authorized = Saved != nullptr || LanAccountAuthorized;
            const bool SessionCompatible = !Active || Active->Peer == Fingerprint;
            if (Authorized && SessionCompatible && !PairingClient && !Options.ManagedReceiver &&
                terminal::Terminal::Available() && InputDesktopIsDefault())
            {
                const Peer Owner = Saved
                    ? *Saved
                    : Peer{Fingerprint, "Same-Account Device", {}, true, std::nullopt};
                auto Request = terminal::ReadOpenRequest(First);
                const bool Approved = (LanAccountAuthorized || CanSkipPairedConsent(Owner, Wire))
                    ? true
                    : co_await Ask(Wire, Owner, false, false, SessionTool::Terminal,
                          Request.DirectoryLabel);
                if (Approved && !PairingClient && LinkAllowed() &&
                    (Trust.Find(Fingerprint) || LanAccountAuthorized) && InputDesktopIsDefault())
                {
                    co_await Terminals.Run(Wire, Owner, std::move(Request));
                }
                else
                {
                    co_await Reject(Wire, Rejection::Declined);
                }
            }
            else
            {
                co_await Reject(Wire, Rejection::Unavailable);
            }
            co_return true;
        }
        co_return false;
    }
} // namespace lr::windows
