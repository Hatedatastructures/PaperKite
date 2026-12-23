/**
 * @file ReceiverStartup.cpp
 * @brief 用进程内管道替身回放安装版接收端的启动、身份校验和偏好恢复。
 */
#include "ReceiverClient.hpp"

#include <base/Pairing.hpp>
#include <base/Protocol.hpp>
#include <network/signaling/Identity.hpp>
#include <platform/windows/Network.hpp>
#include <platform/windows/ReceiverPipe.hpp>

#include <windows.h>

#include <array>
#include <chrono>
#include <deque>
#include <functional>
#include <future>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace
{
    namespace Win = lr::windows;

    /// 每步精确匹配一条请求，包括含零字节的签名摘要。空回复表示代理不可用。
    struct Exchange
    {
        std::string Request;
        std::optional<std::string> Reply;
        std::function<void()> BeforeReply{};
    };

    // 异步用例只在启动工作线程前写入队列，取回结果后再检查，不与管道替身并发访问。
    std::deque<Exchange> Pending;
    bool UnexpectedRequest = false;

    auto Require(bool Passed, const char* Message)
        -> void
    {
        if (!Passed)
        {
            throw std::logic_error(Message);
        }
    }

    auto CheckRequests()
        -> void
    {
        Require(!UnexpectedRequest, "unexpected receiver command, payload or call order");
        Require(Pending.empty(), "missing receiver command");
    }
} // namespace

namespace lr::windows
{
    /// 此可执行文件只链接客户端。意外请求一律拒绝且记为失败，不访问系统管道。
    auto CallReceiverPipe(std::string_view Request)
        -> std::optional<std::string>
    {
        if (Pending.empty() || Pending.front().Request != Request)
        {
            UnexpectedRequest = true;
            return std::nullopt;
        }
        auto Current = std::move(Pending.front());
        Pending.pop_front();
        if (Current.BeforeReply)
        {
            Current.BeforeReply();
        }
        return std::move(Current.Reply);
    }
} // namespace lr::windows

namespace
{
    constexpr lr::IPv4 Loopback{0x7f000001u};
    constexpr lr::Digest PeerId{0x23, 0x00, 0x0a, 0xff};

    /// 只编解码内存中的虚构配置，未创建运行时服务或网络连接。
    [[nodiscard]] auto NetworkReply()
        -> std::string
    {
        Win::InternetSettings Settings;
        Settings.Enabled = true;
        Settings.RouteMode = Win::RouteMode::Relay;
        Settings.UseHub = true;
        Settings.HubAddress = Loopback;
        Settings.HubPort = 5443;
        Settings.HubCertificate = PeerId;
        return "OK " + lr::String(Win::EncodeInternet(Settings));
    }

    /// 回复按代理的线上字段顺序独立构造。授权正文的最后一段为二进制配对记录。
    struct Fixture
    {
        lr::Identity Machine = lr::CreateIdentity("Fixture receiver");
        std::string Prefix = "OK " + lr::Hex(Machine.Fingerprint) + " 1 0 1 0 0 ";
        std::string Owner = Prefix + "1 4 127.0.0.1 4294967301 1 0 30";
        std::string Limited = Prefix + "0 0 - 0 0 0 0" + " 0 0" + " 0 0 0 0 0 0";
        std::string Details = "\n12345678\n21 1 " + lr::Hex(PeerId) + " Fixture peer\n" +
            lr::String(lr::EncodePeers(std::array{lr::Peer{PeerId, "Known peer", {Loopback}, true}}));
        std::string Status = Owner + " 1 0 0 0 0 0 0 0" + Details;
        std::string Paused = "OK " + lr::Hex(Machine.Fingerprint) + " 0 0 0 0 0 1 0 - 0 0 0 0 0 0";
        std::string NoPeers = lr::String(lr::EncodePeers({}));
        std::string EmptyDetails = "\n-\n-\n" + NoPeers;
        std::string Certificate = "OK " + Machine.CertificatePem;
        std::string Network = NetworkReply();
    };

    /// 已发布的三种旧状态行可省略末尾扩展，但出现的字段必须完整、有效。
    auto CheckSnapshots(const Fixture& Data)
        -> void
    {
        const auto Basic = DecodeReceiverSnapshot(Data.Owner + Data.Details);
        auto Extended = Data.Owner;
        Extended.replace(Data.Prefix.find(" 1 0 1 0 0 "), 11, " 1 1 1 0 0 ");
        Extended += " 1 0 0 0 0 0 0 0 ts=";
        const auto WithTailnet = DecodeReceiverSnapshot(Extended + "100.77.1.2" + Data.Details);
        Require(WithTailnet && WithTailnet->State.TailnetNetwork &&
                WithTailnet->State.TailnetNetwork->Address.Str() == "100.77.1.2" &&
                !DecodeReceiverSnapshot(Extended + "8.8.8.8" + Data.Details) &&
                !DecodeReceiverSnapshot(Extended + "100.70.1.1 extra" + Data.Details) &&
                !DecodeReceiverSnapshot(Data.Limited + " ts=100.70.1.1\n"),
            "receiver exposed an invalid or unauthorized Tailscale status");
        Require(Basic && Basic->CanManage && Basic->Fingerprint == Data.Machine.Fingerprint &&
                !Basic->State.TrustedLanDirectEnabled && !Basic->State.Session.WirelessDisplay &&
                !Basic->NetworkNeedsSetup && !Basic->InterfaceNeedsSetup && !Basic->NetworkReadOnly &&
                !Basic->InterfaceReadOnly && !Basic->NetworkRetryable && !Basic->InterfaceRetryable,
            "legacy receiver status lost its defaults");
        const auto& State = Basic->State;
        Require(State.Accepting && !State.LanListening && State.HubOnline && State.Network &&
                State.Network->Address == Loopback && State.Session.Phase == lr::Phase::Streaming &&
                State.Session.Hosting && State.Session.Generation == 4294967301ULL &&
                State.Session.ClipboardSupported && !State.Session.ClipboardAllowed,
            "receiver status fields shifted");
        Require(State.ShortPairingCode == "12345678" && State.Confirmation && State.Confirmation->Id == 21 &&
                State.Confirmation->Pairing && State.Confirmation->Peer.Fingerprint == PeerId &&
                State.Confirmation->Peer.Name == "Fixture peer" && State.Peers.size() == 1 &&
                State.Peers.front().Fingerprint == PeerId && State.Peers.front().Name == "Known peer",
            "receiver approval or binary peer record lost");
        const auto Lan = DecodeReceiverSnapshot(Data.Owner + " 1" + Data.Details);
        const auto Display = DecodeReceiverSnapshot(Data.Owner + " 0 1" + Data.Details);
        Require(Lan && Lan->State.TrustedLanDirectEnabled && !Lan->State.Session.WirelessDisplay &&
                Display && !Display->State.TrustedLanDirectEnabled && Display->State.Session.WirelessDisplay,
            "legacy LAN or wireless display field misread");

        for (const auto* Suffix : {" x", " 1 x", " 0 0 1", " 0 0 1 0 1 0 1", " 0 0 1 0 1 0 2 0",
                 " 0 0 0 0 0 0 0 0 extra"})
        {
            Require(!DecodeReceiverSnapshot(Data.Owner + Suffix + Data.Details),
                "malformed optional status fields treated as an older version");
        }
        Require(!DecodeReceiverSnapshot("OK bad 0 0 0 0 0 0 0 - 0 0 0 0\n") &&
                !DecodeReceiverSnapshot(Data.Prefix + "0 99 - 0 0 0 0\n") &&
                !DecodeReceiverSnapshot(Data.Prefix + "0 0 127.0.0.999 0 0 0 0\n") &&
                !DecodeReceiverSnapshot(Data.Owner + "\n-\n") &&
                !DecodeReceiverSnapshot(Data.Owner + "\n-\n21 1 bad Fixture peer\n" + Data.NoPeers),
            "bad fingerprint, phase, address or approval accepted");
        const auto Empty = DecodeReceiverSnapshot(Data.Owner + Data.EmptyDetails);
        Require(Empty && Empty->State.Peers.empty() && !DecodeReceiverSnapshot(Data.Owner + "\n-\n-\n") &&
                !DecodeReceiverSnapshot(Data.Status.substr(0, Data.Status.size() - 1)),
            "missing or truncated peer list confused with an encoded empty list");
        CheckRequests();
    }

    /// 每次独立探测均从 STATUS 开始。与工作区取回后台结果时一样，格式错误使本轮失败。
    [[nodiscard]] auto Probe(std::initializer_list<Exchange> Requests)
        -> std::optional<ReceiverStartup>
    {
        Pending = Requests;
        std::optional<ReceiverStartup> Result;
        try
        {
            Result = ReadReceiverStartup();
        }
        catch (const std::runtime_error&)
        {
            // 损坏的证书或网络回复可能从解码器抛出。仍须核对失败后没有继续请求。
        }
        CheckRequests();
        return Result;
    }

    /// 只读用户不能获得代理签名回调、网络配置、配对码或配对记录。
    auto CheckPermissions(const Fixture& Data)
        -> void
    {
        const auto Limited = Probe({{"STATUS", Data.Limited + "\n"}});
        Require(Limited && !Limited->Snapshot.CanManage && !Limited->Identity && !Limited->Network &&
                Limited->Snapshot.Fingerprint == Data.Machine.Fingerprint &&
                !Limited->Snapshot.State.Network && !Limited->Snapshot.State.Session.Hosting,
            "read-only startup failed or obtained machine credentials");
        const auto Extra = Probe({{"STATUS", Data.Limited + Data.Details}});
        if (Extra)
        {
            const auto& State = Extra->Snapshot.State;
            Require(!Extra->Snapshot.CanManage && !Extra->Identity && !Extra->Network &&
                    State.Peers.empty() && !State.Confirmation && State.ShortPairingCode.empty(),
                "privileged data leaked through a read-only status");
        }

        const auto Owner = Probe({{"STATUS", Data.Status}, {"CERTIFICATE", Data.Certificate},
            {"NETWORK", Data.Network}});
        Require(Owner && Owner->Identity && Owner->Identity->PrivateKeyPem.empty() &&
                Owner->Identity->Fingerprint == Data.Machine.Fingerprint && Owner->Identity->SignTlsDigest &&
                Owner->Network && Owner->Network->UseHub && Owner->Network->HubAddress == Loopback &&
                Owner->Network->HubPort == 5443 && Owner->Network->HubCertificate == PeerId &&
                Owner->Network->RouteMode == Win::RouteMode::Relay,
            "owner startup lost the delegated identity or relay settings");
        const auto Request = "SIGN " + lr::String(PeerId);
        Pending = {{Request, "ERR permission"}};
        Require(Owner->Identity->SignTlsDigest(PeerId).empty(), "denied signature treated as successful");
        CheckRequests();
        const auto Signature = lr::SignIdentityDigest(Data.Machine, PeerId);
        Pending = {{Request, "OK " + lr::String(Signature)}};
        Require(!Signature.empty() && Owner->Identity->SignTlsDigest(PeerId) == Signature,
            "binary delegated signature changed in transit");
        CheckRequests();
    }

    /// 网络文件损坏时跳过 NETWORK，只有网卡不可读时仍可读取已验证的网络设置。
    auto CheckPreferences(const Fixture& Data)
        -> void
    {
        const auto Legacy = Probe({{"STATUS", Data.Owner + " 1" + Data.Details},
            {"CERTIFICATE", Data.Certificate}, {"NETWORK", "OK LRNET1 0 0 0 3478 0 \"\" \"\" -"}});
        Require(Legacy && Legacy->Identity && Legacy->Network && !Legacy->Network->Enabled &&
                Legacy->Network->RouteMode == Win::RouteMode::Automatic && !Legacy->Network->UseHub,
            "legacy receiver failed to start with a valid disabled network");
        const auto Damaged = Probe({{"STATUS", Data.Paused + " 1 0 0 0 0 0" + Data.EmptyDetails},
            {"CERTIFICATE", Data.Certificate}});
        Require(Damaged && Damaged->Identity && !Damaged->Network && Damaged->Snapshot.NetworkNeedsSetup &&
                !Damaged->Snapshot.NetworkReadOnly && !Damaged->Snapshot.NetworkRetryable,
            "damaged network was mistaken for a valid or temporarily locked file");
        const auto Network = Probe({{"STATUS", Data.Paused + " 1 0 1 0 1 0" + Data.EmptyDetails},
            {"CERTIFICATE", Data.Certificate}});
        Require(Network && Network->Identity && !Network->Network && !Network->Snapshot.State.Accepting &&
                Network->Snapshot.NetworkNeedsSetup && Network->Snapshot.NetworkReadOnly &&
                Network->Snapshot.NetworkRetryable && !Network->Snapshot.InterfaceNeedsSetup &&
                !Network->Snapshot.InterfaceReadOnly && !Network->Snapshot.InterfaceRetryable,
            "network failure discarded the identity or queried unusable settings");
        const auto Interface = Probe({{"STATUS", Data.Paused + " 0 1 0 1 0 1" + Data.EmptyDetails},
            {"CERTIFICATE", Data.Certificate}, {"NETWORK", Data.Network}});
        Require(Interface && Interface->Identity && Interface->Network &&
                !Interface->Snapshot.NetworkNeedsSetup && !Interface->Snapshot.NetworkReadOnly &&
                !Interface->Snapshot.NetworkRetryable && Interface->Snapshot.InterfaceNeedsSetup &&
                Interface->Snapshot.InterfaceReadOnly && Interface->Snapshot.InterfaceRetryable,
            "interface error incorrectly suppressed valid network settings");
    }

    /// 只有显式登录可请求替换坏档，回执失败不重复投递，旧版明确拒绝命令时才允许兼容回退。
    auto CheckAccountSync() -> void
    {
        const auto Value = std::string("fixture ") + lr::Hex(PeerId);
        Pending = {{"ACCOUNT-SET " + Value, "OK"}, {"ACCOUNT-LOGIN " + Value, "ERR account-not-saved"},
            {"ACCOUNT-LOGIN " + Value, "ERR command"}, {"ACCOUNT-SET " + Value, "OK"},
            {"ACCOUNT-CLEAR", std::nullopt}, {"ACCOUNT-CLEAR", "OK"}};
        Require(SyncReceiverAccount("fixture", PeerId), "automatic account sync refused");
        Require(!SyncReceiverAccount("fixture", PeerId, true), "unconfirmed login treated as saved");
        Require(SyncReceiverAccount("fixture", PeerId, true), "old receiver login fallback failed");
        Require(!SyncReceiverAccount({}, std::nullopt), "interrupted logout treated as confirmed");
        Require(SyncReceiverAccount({}, std::nullopt), "confirmed logout refused");
        CheckRequests();
    }

    /// 以同步点模拟迟到的超时回复，避免依赖实际服务、睡眠或精确计时。
    auto CheckColdStart(const Fixture& Data)
        -> void
    {
        std::promise<void> Entered;
        std::promise<void> Release;
        auto Waiting = Entered.get_future();
        auto Resume = Release.get_future();
        Pending = {{"STATUS", std::nullopt, [&]
            {
                Entered.set_value();
                Resume.wait();
            }}};
        auto Poll = std::async(std::launch::async, ReadReceiverStartup);
        const bool Blocked = Waiting.wait_for(std::chrono::seconds(5)) == std::future_status::ready &&
            Poll.wait_for(std::chrono::seconds(0)) == std::future_status::timeout;
        Release.set_value();
        const auto TimedOut = Poll.get();
        CheckRequests();
        Require(Blocked && !TimedOut, "late status produced a partial startup");

        const auto Retry = [&]
        {
            const auto Ready = Probe({{"STATUS", Data.Status}, {"CERTIFICATE", Data.Certificate},
                {"NETWORK", Data.Network}});
            Require(Ready && Ready->Identity && Ready->Identity->Fingerprint == Data.Machine.Fingerprint &&
                    Ready->Network && Ready->Snapshot.State.Peers.size() == 1,
                "fresh receiver probe did not recover");
        };
        Retry();
        Require(!Probe({{"STATUS", "ERR unavailable"}}), "failed status accepted");
        Retry();
        Require(!Probe({{"STATUS", Data.Owner + " 1 0 1" + Data.Details}}),
            "partial recovery flags accepted");
        Retry();
        const auto Other = lr::CreateIdentity("Fixture replacement");
        for (const auto& Certificate : {std::optional<std::string>{}, std::optional<std::string>{"OK bad"},
                 std::optional<std::string>{"OK " + Other.CertificatePem}})
        {
            Require(!Probe({{"STATUS", Data.Status}, {"CERTIFICATE", Certificate}}),
                "missing, malformed or mismatched machine certificate accepted");
            Retry();
        }
        for (const auto& Network : {std::optional<std::string>{}, std::optional<std::string>{"OK "},
                 std::optional<std::string>{"OK LRNET4 malformed"}})
        {
            Require(!Probe({{"STATUS", Data.Status}, {"CERTIFICATE", Data.Certificate},
                        {"NETWORK", Network}}),
                "missing or malformed network response accepted");
            Retry();
        }
    }

    /// 回放服务启动创建三个命名事件时的 Win32 错误码契约：先清零 LastError，
    /// 使残留的 ERROR_ALREADY_EXISTS 不误拒新事件，但真实重名仍须拒绝。
    auto CheckStartupEventContract() -> void
    {
        using EventHandle = std::unique_ptr<void, decltype(&CloseHandle)>;
        const auto Prefix = L"Local\\PaperKite.StartupEvent." +
            std::to_wstring(GetCurrentProcessId()) + L".";
        const auto Create = [&](unsigned Index)
        {
            const auto Name = Prefix + std::to_wstring(Index);
            SetLastError(ERROR_SUCCESS);
            EventHandle Event(CreateEventW(nullptr, TRUE, FALSE, Name.c_str()), CloseHandle);
            return std::pair{std::move(Event), GetLastError() == ERROR_ALREADY_EXISTS};
        };
        SetLastError(ERROR_ALREADY_EXISTS);
        auto First = Create(1);
        Require(First.first && !First.second, "stale last error rejected a fresh startup event");
        auto Duplicate = Create(1);
        Require(Duplicate.first && Duplicate.second, "an existing startup event was not rejected");
        First.first.reset();
        Duplicate.first.reset();
        auto Reused = Create(1);
        Require(Reused.first && !Reused.second, "released startup event stayed blocked");
    }
} // namespace

auto main()
    -> int
try
{
    const Fixture Data;
    CheckSnapshots(Data);
    CheckPermissions(Data);
    CheckPreferences(Data);
    CheckAccountSync();
    CheckColdStart(Data);
    CheckStartupEventContract();
    std::cout << "Receiver status, delegated startup, preference isolation and retries passed\n";
    return 0;
}
catch (const std::exception& Error)
{
    std::cerr << Error.what() << '\n';
    return 1;
}
