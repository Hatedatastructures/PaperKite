#pragma once

/** @file
 * @brief 独立文件会话的隔离回环回归：真实软件回环、TestInterface + TestPattern、临时目录。
 */

#include <platform/windows/Runtime.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace lr::windows::filesession_fixture
{
    using namespace std::chrono_literals;

    inline auto ReadAll(const std::filesystem::path& Source)
        -> std::string
    {
        std::ifstream Input(Source, std::ios::binary);
        return {std::istreambuf_iterator<char>(Input), {}};
    }

    inline auto WriteAll(const std::filesystem::path& Target, std::string_view Content)
        -> void
    {
        std::ofstream Output(Target, std::ios::binary);
        Output.write(Content.data(), static_cast<std::streamsize>(Content.size()));
        if (!Output)
        {
            throw std::runtime_error("could not write the isolated file fixture");
        }
    }

    /** @brief 用系统分配的回环端口，避免与同一进程内其它回环用例争用固定端口。 */
    inline auto FreePorts()
        -> std::pair<std::uint16_t, std::uint16_t>
    {
        asio::io_context Context;
        const Tcp::endpoint Address(asio::ip::address_v4::loopback(), 0);
        Tcp::acceptor Control(Context, Address, false), Pairing(Context, Address, false);
        return {Control.local_endpoint().port(), Pairing.local_endpoint().port()};
    }

    /** @brief 检查条件直到成立或超时；失败信息回显两端状态，便于判断拒绝为何没有生效。 */
    template <class Condition>
    auto Until(Condition Prediction, DesktopService& Left, DesktopService& Right, std::string_view Label,
        std::chrono::seconds Budget = 10s)
        -> void
    {
        const auto Deadline = Clock::now() + Budget;
        while (Clock::now() < Deadline)
        {
            if (Prediction(Left.Snapshot(), Right.Snapshot()))
            {
                return;
            }
            std::this_thread::sleep_for(20ms);
        }
        throw std::runtime_error(std::string(Label) + " | left=" + Left.Snapshot().Status +
            " | right=" + Right.Snapshot().Status);
    }

    /**
     * @brief 在隔离目录和回环上检查独立文件会话的同意、收发、拒绝和断开。
     * @param Root 独立临时根目录，调用方负责回收。
     */
    inline auto Verify(const std::filesystem::path& Root)
        -> void
    {
        const Interface Loopback{{0x7f000001}, 32, 0, "File session loopback"};
        const auto [Control, Pair] = FreePorts();
        DesktopOptions HostOptions{Control, Pair, Loopback, true, {}, {}};
        HostOptions.FileTransfer = true;
        DesktopService Host(Root / "host", "File session host", HostOptions);
        // 主控同样使用 TestPattern 和 TestInterface，不读取本机输入桌面或显示设备。
        DesktopOptions ViewerOptions{HostOptions};
        DesktopService Viewer(Root / "viewer", "File session viewer", ViewerOptions);
        Host.Listen(Loopback);
        Until([](auto HostState, auto) { return HostState.LanListening; }, Host, Viewer,
            "file session host listener did not open");

        Host.StartPairing(20s);
        Until([](auto HostState, auto) { return HostState.Pairing.has_value(); }, Host, Viewer,
            "file session pair entry did not open");
        Viewer.Pair(*Host.Snapshot().Pairing);
        Until(
            [](auto HostState, auto)
            {
                return HostState.Confirmation && HostState.Confirmation->Pairing;
            },
            Host, Viewer, "file session pairing confirmation did not appear");
        Host.Confirm(Host.Snapshot().Confirmation->Id, true);
        Until([](auto HostState, auto ViewerState)
            { return HostState.Peers.size() == 1 && ViewerState.Peers.size() == 1; }, Host, Viewer,
            "file session pairing was not persisted");
        const auto HostId = Host.Fingerprint();

        // 未配对证书不能进入独立文件会话；服务线程拒绝后状态保留且不创建会话。
        Digest Unknown{};
        Unknown.front() = 0x11;
        Viewer.ConnectFiles(Unknown);
        Until([](auto, auto ViewerState)
            { return ViewerState.Status == "只能向已配对的其他电脑发起文件传输。"; }, Host, Viewer,
            "unpaired file session was not refused");
        if (Viewer.Snapshot().Session.Phase != Phase::Disconnected)
        {
            throw std::runtime_error("unpaired file session created a session");
        }

        // 1) 独立会话需要被控端明确同意，测试不跳过该确认。
        Viewer.ConnectFiles(HostId);
        Until(
            [](auto HostState, auto)
            {
                return HostState.Confirmation && HostState.Confirmation->Tool == SessionTool::Files;
            },
            Host, Viewer, "independent file session did not request consent");
        const auto Pending = Host.Snapshot().Confirmation;
        if (!Pending || Pending->Pairing)
        {
            throw std::runtime_error("file session consent was treated as a pairing approval");
        }
        Host.Confirm(Pending->Id, true);
        Until(
            [HostId](auto HostState, auto ViewerState)
            {
                return ViewerState.Session.Tool == SessionTool::Files &&
                    ViewerState.Session.Phase == Phase::Streaming && HostState.Session.Tool == SessionTool::Files &&
                    HostState.Session.Phase == Phase::Streaming && ViewerState.Session.FilePeer.has_value() &&
                    *ViewerState.Session.FilePeer == HostId && ViewerState.Session.File.Available &&
                    HostState.Session.File.Available &&
                    ViewerState.Session.Generation != 0;
            },
            Host, Viewer, "independent file session did not become ready");
        const auto Session = Viewer.Snapshot();
        if (Session.Session.Hosting || Session.Session.Video.Frames != 0 ||
            Session.Session.InputBlocked || Session.Session.AudioShared ||
            Session.Session.ClipboardSupported || Session.Session.ClipboardAllowed ||
            !Session.Session.File.Available)
        {
            throw std::runtime_error("independent file session exposed desktop features");
        }
        std::cout << "File session established without a desktop window or input permission\n";

        // 2) 逐文件确认仍要单独同意：未批准时不落盘，拒绝后状态为 Declined。
        const auto SourceText = std::string("file session payload ") + std::string(70001, '\x5a');
        const auto Upload = Root / "upload.txt";
        WriteAll(Upload, SourceText);
        const auto Destination = Root / "received-upload.txt";
        Viewer.OfferFile(Upload, Viewer.Snapshot().Session.Generation);
        Until([](auto HostState, auto) { return HostState.Session.File.Phase == FilePhase::Incoming; }, Host,
            Viewer, "file offer was not awaiting per-file consent");
        const auto Offer = Host.Snapshot().Session.File;
        Host.ApproveFile(std::nullopt, Host.Snapshot().Session.Generation, Offer.Id);
        Until([](auto HostState, auto ViewerState)
            { return HostState.Session.File.Phase == FilePhase::Declined &&
                  ViewerState.Session.File.Phase == FilePhase::Declined; }, Host, Viewer,
            "declined file offer was not withdrawn");
        if (std::filesystem::exists(Destination))
        {
            throw std::runtime_error("declined file offer touched the destination");
        }
        Viewer.OfferFile(Upload, Viewer.Snapshot().Session.Generation);
        Until([](auto HostState, auto) { return HostState.Session.File.Phase == FilePhase::Incoming; }, Host,
            Viewer, "second file offer was not awaiting per-file consent");
        const auto Accepted = Host.Snapshot().Session.File;
        Host.ApproveFile(Destination, Host.Snapshot().Session.Generation, Accepted.Id);
        Until([](auto HostState, auto ViewerState)
            { return HostState.Session.File.Phase == FilePhase::Complete &&
                     ViewerState.Session.File.Phase == FilePhase::Complete; }, Host, Viewer,
            "approved file offer was not committed");
        if (ReadAll(Destination) != SourceText)
        {
            throw std::runtime_error("file session upload bytes differed");
        }

        // 3) 独立会话没有桌面控制通道，反向来件仍应在保活期限之前到达。
        const auto Download = Root / "download.txt";
        WriteAll(Download, "reverse file session payload");
        Host.OfferFile(Download, Host.Snapshot().Session.Generation);
        Until([](auto, auto ViewerState) { return ViewerState.Session.File.Phase == FilePhase::Incoming; },
            Host, Viewer, "reverse file offer was not shown", 5s);
        const auto Reverse = Viewer.Snapshot().Session.File;
        const auto Incoming = Root / "received-download.txt";
        Viewer.ApproveFile(Incoming, Viewer.Snapshot().Session.Generation, Reverse.Id);
        Until([](auto HostState, auto ViewerState)
            { return HostState.Session.File.Phase == FilePhase::Complete &&
                     ViewerState.Session.File.Phase == FilePhase::Complete; }, Host, Viewer,
            "reverse file transfer was not committed");
        if (ReadAll(Incoming) != "reverse file session payload")
        {
            throw std::runtime_error("file session download bytes differed");
        }

        // 4) 断开：主动断开即结束文件会话，不留下活动会话或文件进度。
        Viewer.Disconnect();
        Until([](auto HostState, auto ViewerState)
            { return ViewerState.Session.Phase == Phase::Disconnected && !ViewerState.Session.File.Available &&
                     !ViewerState.Session.FilePeer.has_value() &&
                     HostState.Session.Phase == Phase::Disconnected; }, Host, Viewer,
            "disconnect did not close the independent file session", 12s);
        if (Viewer.Snapshot().Session.Generation == Session.Session.Generation)
        {
            throw std::runtime_error("disconnected file session kept its generation");
        }

        // 5) 被控端拒绝：本端确认拒绝后，主控状态转为拒绝文本且会话结束。
        Viewer.ConnectFiles(HostId);
        Until([](auto HostState, auto) { return HostState.Confirmation.has_value(); }, Host, Viewer,
            "file session retry did not request consent again");
        Host.Confirm(Host.Snapshot().Confirmation->Id, false);
        Until([](auto HostState, auto ViewerState)
            { return HostState.Session.Phase == Phase::Disconnected &&
                     ViewerState.Session.Phase == Phase::Disconnected &&
                     ViewerState.Status == "对方已拒绝文件会话，或确认已超时。"; }, Host, Viewer,
            "declined file session did not report a clear refusal", 12s);
        std::cout << "File session consent refusal, per-file approval and disconnect passed\n";

        // 6) 被控端未开放独立文件传输：未开启 FileTransfer 的主机直接拒绝。
        const auto [ClosedControl, ClosedPair] = FreePorts();
        DesktopOptions ClosedOptions{HostOptions};
        ClosedOptions.Control = ClosedControl;
        ClosedOptions.Pair = ClosedPair;
        ClosedOptions.FileTransfer = false;
        DesktopService Closed(Root / "closed-host", "Closed file host", ClosedOptions);
        DesktopOptions ClosedViewerOptions{HostOptions};
        ClosedViewerOptions.Control = ClosedControl;
        ClosedViewerOptions.Pair = ClosedPair;
        DesktopService ClosedViewer(Root / "closed-viewer", "Closed file viewer", ClosedViewerOptions);
        Closed.Listen(Loopback);
        Until([](auto State, auto) { return State.LanListening; }, Closed, ClosedViewer,
            "file session closed host did not listen");
        Closed.StartPairing(20s);
        Until([](auto State, auto) { return State.Pairing.has_value(); }, Closed, ClosedViewer,
            "file session closed host did not open pairing");
        ClosedViewer.Pair(*Closed.Snapshot().Pairing);
        Until([](auto State, auto) { return State.Confirmation && State.Confirmation->Pairing; }, Closed,
            ClosedViewer, "file session closed host did not request pairing consent");
        Closed.Confirm(Closed.Snapshot().Confirmation->Id, true);
        Until([](auto State, auto ViewerState) { return State.Peers.size() == 1 && ViewerState.Peers.size() == 1; },
            Closed, ClosedViewer, "file session closed host was not paired");
        ClosedViewer.ConnectFiles(Closed.Fingerprint());
        Until([](auto State, auto ViewerState)
            { return State.Session.Phase == Phase::Disconnected &&
                     ViewerState.Session.Phase == Phase::Disconnected &&
                     ViewerState.Status == "对方未开放文件传输。请确认接收端已更新、工作区正在运行并开启了接收文件。"; },
            Closed, ClosedViewer, "file session without FileTransfer was not reported", 12s);

        // 7) 未绑定获授权用户工作区的受管端仍须拒绝，不能将文件保存到系统账户。
        const auto [ManagedControl, ManagedPair] = FreePorts();
        DesktopOptions ManagedOptions{HostOptions};
        ManagedOptions.Control = ManagedControl;
        ManagedOptions.Pair = ManagedPair;
        ManagedOptions.FileTransfer = true;
        ManagedOptions.ManagedReceiver = true;
        DesktopService Managed(Root / "managed-host", "Managed file host", ManagedOptions);
        DesktopOptions ManagedViewerOptions{HostOptions};
        ManagedViewerOptions.Control = ManagedControl;
        ManagedViewerOptions.Pair = ManagedPair;
        DesktopService ManagedViewer(Root / "managed-viewer", "Managed file viewer", ManagedViewerOptions);
        Managed.Listen(Loopback);
        Until([](auto State, auto) { return State.LanListening; }, Managed, ManagedViewer,
            "managed file host did not listen");
        Managed.StartPairing(20s);
        Until([](auto State, auto) { return State.Pairing.has_value(); }, Managed, ManagedViewer,
            "managed file host did not open pairing");
        ManagedViewer.Pair(*Managed.Snapshot().Pairing);
        Until([](auto State, auto) { return State.Confirmation && State.Confirmation->Pairing; }, Managed,
            ManagedViewer, "managed file host did not request pairing consent");
        Managed.Confirm(Managed.Snapshot().Confirmation->Id, true);
        Until([](auto State, auto ViewerState)
            { return State.Peers.size() == 1 && ViewerState.Peers.size() == 1; }, Managed, ManagedViewer,
            "managed file host was not paired");
        ManagedViewer.ConnectFiles(Managed.Fingerprint());
        Until([](auto State, auto ViewerState)
            { return State.Session.Phase == Phase::Disconnected &&
                     ViewerState.Session.Phase == Phase::Disconnected &&
                     ViewerState.Status == "对方未开放文件传输。请确认接收端已更新、工作区正在运行并开启了接收文件。"; },
            Managed, ManagedViewer, "managed file host opened an independent file session", 12s);
        std::cout << "File session independent authorization and unsupported refusal passed\n";
    }
} // namespace lr::windows::filesession_fixture
