#include "ReceiverClient.hpp"

#include <platform/windows/ReceiverPipe.hpp>

#include <sstream>

auto ReadReceiverSnapshot() -> std::optional<ReceiverSnapshot>
{
    const auto Reply = lr::windows::CallReceiverPipe("STATUS");
    return Reply ? DecodeReceiverSnapshot(*Reply) : std::nullopt;
}

auto DecodeReceiverSnapshot(const std::string& Reply) -> std::optional<ReceiverSnapshot>
{
    try
    {
        std::istringstream Reader(Reply);
        std::string Header, Result, Fingerprint, Address;
        std::getline(Reader, Header);
        std::istringstream Fields(Header);
        ReceiverSnapshot Snapshot;
        auto& State = Snapshot.State;
        unsigned Phase = 0, Seconds = 0;
        if (!(Fields >> Result >> Fingerprint >> State.Accepting >> State.LanListening >>
                State.HubOnline >> State.UnattendedAccessEnabled >> State.SecureDesktopEnabled >>
                Snapshot.CanManage >> Phase >>
                Address >> State.Session.Generation >> State.Session.ClipboardSupported >>
                State.Session.ClipboardAllowed >> Seconds) ||
            Result != "OK" || Phase > static_cast<unsigned>(lr::Phase::Reconnecting))
        {
            return {};
        }
        // 只在字段边界兼容旧版本。解析失败的值不能默认为关闭，特别是恢复状态。
        const auto AtEnd = [&Fields]
        {
            Fields >> std::ws;
            return Fields.eof();
        };
        if (!AtEnd() && !(Fields >> State.TrustedLanDirectEnabled))
        {
            return {};
        }
        if (!AtEnd() && !(Fields >> State.Session.WirelessDisplay))
        {
            return {};
        }
        if (!AtEnd())
        {
            if (!(Fields >> Snapshot.NetworkNeedsSetup >> Snapshot.InterfaceNeedsSetup
                    >> Snapshot.NetworkReadOnly >> Snapshot.InterfaceReadOnly >> Snapshot.NetworkRetryable
                    >> Snapshot.InterfaceRetryable))
            {
                return {};
            }
            if (!AtEnd())
            {
                std::string Value;
                if (!Snapshot.CanManage || !State.Accepting || !State.LanListening || !(Fields >> Value) ||
                    !Value.starts_with("ts=") || !AtEnd())
                {
                    return {};
                }
                const auto Local = lr::IPv4::Parse(std::string_view(Value).substr(3));
                if (!Local || (Local->Value >> 22) != 0x191)
                {
                    return {};
                }
                State.TailnetNetwork = lr::windows::Interface{*Local, 32, 0, {}, false, true, true};
            }
        }
        const auto Digest = lr::Unhex(Fingerprint);
        if (!Digest)
        {
            return {};
        }
        Snapshot.Fingerprint = *Digest;
        State.Session.Phase = static_cast<lr::Phase>(Phase);
        State.Session.Hosting = State.Session.Phase != lr::Phase::Disconnected;
        if (const auto Ip = lr::IPv4::Parse(Address))
        {
            State.Network = lr::windows::Interface{*Ip, 0, 0, {}};
        }
        else if (Address != "-")
        {
            return {};
        }
        if (Snapshot.CanManage)
        {
            std::string Code, Pending;
            if (!std::getline(Reader, Code) || !std::getline(Reader, Pending))
            {
                return {};
            }
            if (!Code.empty() && Code != "-")
            {
                State.ShortPairingCode = std::move(Code);
                State.PairUntil = lr::Clock::now() + std::chrono::seconds(Seconds);
            }
            if (Pending != "-")
            {
                lr::windows::Confirmation Approval{};
                std::istringstream Data(Pending);
                std::string Peer;
                if (!(Data >> Approval.Id >> Approval.Pairing >> Peer))
                {
                    return {};
                }
                const auto PeerId = lr::Unhex(Peer);
                if (!PeerId)
                {
                    return {};
                }
                Approval.Peer.Fingerprint = *PeerId;
                std::getline(Data >> std::ws, Approval.Peer.Name);
                State.Confirmation = std::move(Approval);
            }
            const std::string Peers(std::istreambuf_iterator<char>(Reader), {});
            // 即使设备数为零也有计数字段。丢失正文不能被当作已撤销全部配对。
            if (Peers.empty())
            {
                return {};
            }
            State.Peers = lr::DecodePeers(lr::ToBytes(Peers));
        }
        return Snapshot;
    }
    catch (const std::exception&)
    {
        return {};
    }
}

auto ReadReceiverIdentity() -> std::optional<lr::Identity>
{
    const auto Reply = lr::windows::CallReceiverPipe("CERTIFICATE");
    if (!Reply || !Reply->starts_with("OK "))
    {
        return {};
    }
    return lr::RestoreDelegatedIdentity(Reply->substr(3),
        [](std::span<const std::uint8_t> Digest) -> lr::Bytes
        {
            const auto Signature = lr::windows::CallReceiverPipe("SIGN " + lr::String(Digest));
            return Signature && Signature->starts_with("OK ")
                ? lr::ToBytes(std::string_view(*Signature).substr(3)) : lr::Bytes{};
        });
}

auto ReadReceiverNetwork() -> std::optional<lr::windows::InternetSettings>
{
    const auto Reply = lr::windows::CallReceiverPipe("NETWORK");
    if (!Reply || !Reply->starts_with("OK ") || Reply->size() == 3)
    {
        return {};
    }
    return lr::windows::DecodeInternet(lr::ToBytes(std::string_view(*Reply).substr(3)));
}

auto ReadReceiverStartup() -> std::optional<ReceiverStartup>
{
    auto Status = ReadReceiverSnapshot();
    if (!Status)
    {
        return {};
    }
    ReceiverStartup Result;
    Result.Snapshot = std::move(*Status);
    if (Result.Snapshot.CanManage)
    {
        Result.Identity = ReadReceiverIdentity();
        if (!Result.Identity || Result.Identity->Fingerprint != Result.Snapshot.Fingerprint)
        {
            return {};
        }
        if (!Result.Snapshot.NetworkNeedsSetup)
        {
            Result.Network = ReadReceiverNetwork();
            if (!Result.Network)
            {
                return {};
            }
        }
    }
    return Result;
}

auto StoreReceiverPeer(const lr::Peer& Peer) -> bool
{
    const auto Reply = lr::windows::CallReceiverPipe("REMEMBER " + lr::String(lr::EncodePeers({&Peer, 1})));
    return Reply && *Reply == "OK";
}

auto SyncReceiverAccount(std::string_view User, std::optional<lr::Digest> Secret, bool ExplicitLogin) -> bool
{
    if (!Secret || User.empty())
    {
        const auto Reply = lr::windows::CallReceiverPipe("ACCOUNT-CLEAR");
        return Reply && *Reply == "OK";
    }
    const auto Data = std::string(User) + ' ' + lr::Hex(*Secret);
    auto Reply = lr::windows::CallReceiverPipe((ExplicitLogin ? "ACCOUNT-LOGIN " : "ACCOUNT-SET ") + Data);
    if (ExplicitLogin && Reply && *Reply == "ERR command")
    {
        // 旧接收端明确拒绝未知命令才可使用旧入口。超时和写失败不再重复同一次登录。
        Reply = lr::windows::CallReceiverPipe("ACCOUNT-SET " + Data);
    }
    return Reply && *Reply == "OK";
}
