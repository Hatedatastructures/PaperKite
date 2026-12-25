#include <platform/windows/Runtime.hpp>
#include "Runtime/State.hpp"

#include <platform/windows/Desktop.hpp>

#include <openssl/rand.h>

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

namespace lr::windows
{
    namespace
    {
        // 接收管道的总时限为 1500 毫秒，保留剩余时间用于管道调度和回包。
        constexpr auto ReceiverChangeWait = std::chrono::seconds(1);
        constexpr auto ReceiverChangeFailed = "接收服务未能保存设置，请重试。";
    }

    DesktopService::State::State(std::filesystem::path Directory, std::string DeviceName,
        DesktopOptions Config)
        : Options(std::move(Config)), Lock(runtime::LockStore(Directory)),
          Name(CleanName(DeviceName)),
          DeviceIdentity(Options.MachineIdentity
              ? *Options.MachineIdentity
              : IdentityStore(Directory).LoadOrCreate("LanRemote Device")),
          Store(Directory / "trust.bin"),
          Trust(Options.MachineIdentity ? std::move(Options.MachinePeers) : Store.Load()),
          Server(DeviceIdentity, true), Client(DeviceIdentity, false),
          DiagnosticPath(Directory / "diagnostics.log"),
          Journal(Options.ManagedReceiver ? std::filesystem::path{} : Directory / L"connections.bin"),
          KeepAlive(asio::make_work_guard(Io))
    {
        RecoverHiddenHostCursors(Directory / "cursor-hidden.flag");
        ValidateInternet(Options.Internet, Options.TestInternet);
        LoadAccountLanCache();
        if (!Trust.Peers().empty())
        {
            PrepareVideo(false);
        }
        Update();
        asio::co_spawn(Io, MaintainAccount(), asio::detached);
        asio::co_spawn(Io, MaintainPairOffers(), asio::detached);
        Worker = std::thread([this] { Io.run(); });
    }

    auto DesktopService::State::Update()
        -> void
    {
        DesktopState Latest;
        Latest.Accepting = ListenInterface.has_value();
        Latest.LanListening = static_cast<bool>(Listener);
        Latest.HubOnline = HubOnline;
        Latest.HubStatus = HubStatus;
        Latest.Network = ListenInterface;
        Latest.TailnetNetwork = TailnetBound_;
        Latest.Pairing = Code;
        Latest.ShortPairingCode = ShortPairingCode;
        Latest.PublishingShortPairingCode = PairOffer && ShortPairingCode.empty();
        Latest.PairUntil = PairUntil;
        Latest.PairingPermanent = (PairUntil == Clock::time_point::max()) &&
            (Code.has_value() || !ShortPairingCode.empty());
        Latest.PairingReusable = Tokens.Reusable();
        Latest.Confirmation = PendingConfirmation;
        Latest.Terminals = Terminals.Inventory();
        Latest.Peers = Trust.Peers();
        Latest.Account = Account;
        Latest.Assistance = Assistance;
        Latest.UnattendedAccessEnabled = UnattendedAccessEnabled_;
        Latest.SecureDesktopEnabled = Options.SecureDesktop;
        Latest.TrustedLanDirectEnabled = TrustedLanDirectEnabled_;
        Latest.AccessPasswordEnabled = AccessPasswordSet_;
        Latest.AccessLocked = AccessLocked_;
        if (Active)
        {
            Latest.Session = Active->Info;
            if (Active->Files)
            {
                Latest.Session.File = Active->Files->Progress();
            }
        }
        const bool Pending = Latest.Session.Hosting && Latest.Session.File.Phase == FilePhase::Incoming;
        if (FilePrompt != Pending)
        {
            // 收到请求就暂停远端输入，不等选择框显示，也不覆盖仍在进行的本机交互。
            {
                std::scoped_lock Guard(InteractionMutex);
                FilePrompt = Pending;
                LocalInteraction = Pending || UserDialog;
            }
            if (Pending && Active && Active->Permit) Active->Permit->Release();
        }
        Latest.Status = Status;
        Latest.Adding = PairingClient && !PairingCancelled;
        Latest.StatusCode = runtime::StatusCategory(Status);
        if (!Options.ManagedReceiver)
        {
            std::uint64_t Data = 0;
            if (Active && !Active->Info.Hosting)
            {
                if (Active->Wire) Data += Active->Wire->TakeTraffic();
                if (Active->FastInputSend) Data += Active->FastInputSend->TakeTraffic();
                if (Active->FileDial && Active->FileDial != Active->Wire)
                {
                    Data += Active->FileDial->TakeTraffic();
                }
            }
            Journal.Observe(Latest.Session, {Active ? Active->Peer : Digest{},
                Active ? Active->Clicked : Clock::time_point{}, Data, Latest.StatusCode});
        }
        if (Latest.Adding || Status == "paired")
        {
            Latest.PairedDevice = PairedDevice;
        }
        Latest.PairRequestId = PairRequestId;
        if (Status == "paired" && !PairingClient)
        {
            Latest.PairedId = PairedId;
        }
        LogState(Latest);
        bool ResumePreload = false;
        {
            std::scoped_lock Guard(ViewMutex);
            ResumePreload = runtime::DeferHardwarePreload(View.Session) &&
                !runtime::DeferHardwarePreload(Latest.Session);
            View = std::move(Latest);
        }
        if (ResumePreload)
        {
            VideoReady.notify_all();
        }
        if (Options.StateChanged)
        {
            Options.StateChanged();
        }
    }

    auto DesktopService::State::Post(std::function<void()> Task)
        -> void
    {
        asio::post(Io,
            [this, Task = std::move(Task)]
            {
                if (Closing)
                {
                    return;
                }
                try
                {
                    Task();
                }
                catch (const std::exception& Error)
                {
                    Status = Error.what();
                    Update();
                }
            });
    }

    auto DesktopService::State::Commit(TrustRegistry Next)
        -> void
    {
        if (!Options.MachineIdentity)
        {
            Store.Save(Next.Peers());
        }
        for (auto* Query : {&Hardware_, &Wallpaper_})
        {
            if (!Query->Wire) continue;
            const auto* Before = Trust.Find(Query->Peer);
            const auto* After = Next.Find(Query->Peer);
            if (!Before && !After) continue;
            if (!Before || !After || Before->Address != After->Address ||
                Before->HubCertificate != After->HubCertificate)
            {
                Query->Stop();
            }
        }
        Trust = std::move(Next);
    }

    auto DesktopService::State::Remember(Peer PeerInfo)
        -> void
    {
        auto Next = Trust;
        if (const auto* Existing = Next.Find(PeerInfo.Fingerprint))
        {
            PeerInfo.Direct = Existing->Direct;
            Next.Revoke(PeerInfo.Fingerprint);
        }
        if (Options.MachineIdentity &&
            (!Options.StoreMachinePeer || !Options.StoreMachinePeer(PeerInfo)))
        {
            throw std::runtime_error("machine receiver could not save the paired device");
        }
        Next.Add(std::move(PeerInfo));
        Commit(std::move(Next));
    }

    auto DesktopService::State::SetPhase(const std::shared_ptr<runtime::Session>& Current,
        Phase Next)
        -> void
    {
        if (Current->Stopped)
        {
            throw std::runtime_error("session cancelled");
        }
        if (!Current->Machine.Transition(Next))
        {
            throw std::logic_error("invalid session transition");
        }
        Current->Info.Phase = Next;
        Update();
    }

    auto DesktopService::State::CloseDirectListener()
        -> void
    {
        CloseTailnet();
        if (Listener)
        {
            boost::system::error_code Ignored;
            Listener->close(Ignored);
            Listener.reset();
        }
    }

    auto DesktopService::State::CloseTailnet() -> void
    {
        for (auto* Socket : {&TailnetPairListener_, &TailnetListener_})
        {
            if (*Socket)
            {
                boost::system::error_code Ignored;
                (*Socket)->close(Ignored);
                Socket->reset();
            }
        }
        for (const auto& Entry : TailnetChannels_)
        {
            if (const auto Wire = Entry.lock())
            {
                if (Active && Active->Info.Hosting && Active->Wire == Wire)
                {
                    CloseSession();
                }
                Wire->Close();
            }
        }
        TailnetChannels_.clear();
        TailnetBound_.reset();
    }

    auto DesktopService::State::RefreshTailnet() -> void
    {
        const auto& Link = TailnetCandidate_;
        const bool Fixture = Options.TestPattern && Options.TestInterface && Link &&
            Link->Address.Value == 0x7f000002 && Options.TestInterface->Address.Value == 0x7f000001;
        const bool Eligible = Link && Link->Tailscale && Link->Mesh && Link->Index &&
            (Fixture || ((Link->Address.Value >> 22) == 0x191 && !Options.TestInterface));
        if (!Listener || !ListenInterface || !Eligible || !Options.Internet.TailnetEnabled ||
            Closing || Options.TestInternet || !CanUseRoute(MediaRoute::Lan))
        {
            CloseTailnet();
            return;
        }
        if (TailnetBound_ && TailnetBound_->Address == Link->Address && TailnetBound_->Index == Link->Index)
        {
            return;
        }
        CloseTailnet();
        // 接收者已有活动主网卡。若主入口恰是同一网卡，仅复用套接字，不重复绑定。
        if (Link->Address != ListenInterface->Address)
        {
            try
            {
                TailnetListener_ = Bind(*Link, Options.Control, false);
            }
            catch (const std::exception&)
            {
                Status = "Tailscale 接收端口不可用，原接收网卡保持不变。";
                return;
            }
        }
        TailnetBound_ = Link;
        if (PairListener && Code && Code->Address.Ip == ListenInterface->Address)
        {
            BindTailnetPairing();
        }
    }

    auto DesktopService::State::StopListening()
        -> void
    {
        WallpaperCache_ = std::make_shared<WallpaperCache>();
        Terminals.Clear();
        StopHubRegistration();
        ClosePairing();
        CloseDirectListener();
        for (const auto& Channel : Incoming)
        {
            Channel->Close();
        }
        if (Active && Active->Info.Hosting)
        {
            CloseSession();
        }
        MediaResume.reset();
        ListenInterface.reset();
    }

    auto DesktopService::State::PrepareVideo(bool Sending)
        -> void
    {
        auto& Task = Sending ? CapturePreparation : DisplayPreparation;
        if (Task.joinable() || Closing)
        {
            return;
        }
        try
        {
            Task = std::jthread(
                [this, Sending](std::stop_token Stop)
                {
                    try
                    {
                        media::PreloadVideoPlugins(Sending, Stop, [this, Stop]
                        {
                            std::unique_lock Guard(ViewMutex);
                            VideoReady.wait(Guard, Stop,
                                [this] { return !runtime::DeferHardwarePreload(View.Session); });
                        });
                    }
                    catch (const std::exception&)
                    {
                        // Session startup reports any missing backend.
                    }
                });
        }
        catch (const std::system_error&)
        {
            // The session can still load its plugins on demand.
        }
    }

    auto DesktopService::State::Shutdown()
        -> void
    {
        asio::post(Io,
            [this]
            {
                Closing = true;
                Hardware_.Stop();
                Wallpaper_.Stop();
                if (EnrollmentLink)
                {
                    EnrollmentLink->Close();
                }
                ++AccountGeneration;
                if (AccountRequest)
                {
                    AccountRequest->Close();
                }
                AccountTimer.cancel();
                CapturePreparation.request_stop();
                DisplayPreparation.request_stop();
                StopListening();
                CloseSession();
                if (PairingClient)
                {
                    PairingClient->Close();
                }
                KeepAlive.reset();
            });
        Worker.join();
    }

    DesktopService::DesktopService(std::filesystem::path Directory, std::string Name,
        DesktopOptions Options)
        : Implementation(std::make_unique<State>(
              std::move(Directory), std::move(Name), std::move(Options)))
    {
    }

    DesktopService::~DesktopService()
    {
        Implementation->Shutdown();
    }

    void DesktopService::Listen(std::optional<Interface> Network)
    {
        auto& Owner = *Implementation;
        Owner.Post(
            [&Owner, Network = std::move(Network)]
            {
                Owner.StopListening();
                if (Network)
                {
                    // 回环测试使用注入的网卡，无需枚举用户实际网卡或防火墙配置。
                    const auto Interfaces = Owner.Options.TestInterface ? std::vector<Interface>{}
                                                                        : LanInterfaces();
                    const auto Found = std::ranges::find_if(Interfaces,
                        [&](const auto& Device)
                        {
                            return Network->Index == Device.Index &&
                                Network->Address == Device.Address;
                        });
                    if (!Owner.Options.TestInterface && Found == Interfaces.end())
                    {
                        Owner.Update();
                        throw std::runtime_error("the selected LAN interface is unavailable");
                    }
                    const auto Selected = Found == Interfaces.end() ? *Network : *Found;
                    if (!runtime::HubOnlyReceiving(Owner.Options.Internet))
                    {
                        try
                        {
                            Owner.Listener = Owner.Bind(Selected, Owner.Options.Control, false);
                        }
                        catch (const std::exception&)
                        {
                            std::this_thread::sleep_for(std::chrono::milliseconds(120));
                            try
                            {
                                Owner.Listener = Owner.Bind(Selected, Owner.Options.Control, false);
                            }
                            catch (const std::exception&)
                            {
                                Owner.Status =
                                    "端口 45861 被另一个 PaperKite 进程占用，请关闭重复窗口或后台服务后重试。";
                                Owner.Update();
                                return;
                            }
                        }
                    }
                    Owner.Status.clear();
                    Owner.ListenInterface = Selected;
                    Owner.RefreshTailnet();
                    Owner.PrepareVideo(true);
                    Owner.StartHubRegistration();
                }
                else
                {
                    Owner.Status.clear();
                }
                Owner.Update();
            });
    }

    void DesktopService::SetTailnetInterface(std::optional<Interface> Network)
    {
        Implementation->Post([Owner = Implementation.get(), Network = std::move(Network)]
        {
            Owner->TailnetCandidate_ = Network;
            Owner->RefreshTailnet();
            Owner->Update();
        });
    }

    void DesktopService::RefreshHubRegistration()
    {
        Implementation->Post(
            [Owner = Implementation.get()]
            {
                if (Owner->Registration)
                {
                    Owner->RefreshHubRequested_ = true;
                    Owner->Registration->Close();
                }
                else
                {
                    Owner->HubRetry.cancel();
                }
            });
    }

    void DesktopService::ConfigureInternet(InternetSettings Settings)
    {
        ValidateInternet(Settings, Implementation->Options.TestInternet);
        Implementation->Post(
            [Owner = Implementation.get(), Settings = std::move(Settings)]
            {
                Owner->Hardware_.Stop();
                Owner->Wallpaper_.Stop();
                const bool HubOnly = runtime::HubOnlyReceiving(Settings);
                bool ListenerFailed = false;
                if (Owner->ListenInterface && !HubOnly && !Owner->Listener)
                {
                    try
                    {
                        Owner->Listener =
                            Owner->Bind(*Owner->ListenInterface, Owner->Options.Control, false);
                    }
                    catch (const std::exception&)
                    {
                        Owner->StopListening();
                        ListenerFailed = true;
                    }
                }
                if (HubOnly)
                {
                    Owner->CloseDirectListener();
                }
                Owner->StopHubRegistration();
                ++Owner->AccountGeneration;
                if (Owner->AccountRequest)
                {
                    Owner->AccountRequest->Close();
                }
                Owner->AccountRequest.reset();
                Owner->AccountAuth.reset();
                // 切换网络后旧请求的回调会因代次不符退出，不能让它负责清除忙碌状态。
                Owner->Account.Busy = false;
                Owner->Account.Status.clear();
                if (Owner->AccountLanSecret_ && !Owner->AccountLanUser_.empty())
                {
                    Owner->Account.User = Owner->AccountLanUser_;
                    Owner->Account.Online = false;
                    Owner->Account.Devices.clear();
                    Owner->Account.LanTag =
                        runtime::DeriveAccountLanTag(*Owner->AccountLanSecret_);
                }
                else
                {
                    Owner->Account = {};
                }
                Owner->RestoreAccount = true;
                Owner->Options.Internet = Settings;
                Owner->ClosePairing();
                Owner->RefreshTailnet();
                if (Owner->PairingClient)
                {
                    Owner->PairingCancelled = true;
                    Owner->PairingClient->Close();
                }
                if (Owner->Active && (HubOnly || Owner->Active->Info.Route != MediaRoute::Lan ||
                    (Owner->Active->Info.TailnetPeer.Value && !Settings.TailnetEnabled)))
                {
                    Owner->CloseSession();
                }
                Owner->StartHubRegistration();
                Owner->AccountTimer.cancel();
                if (ListenerFailed)
                {
                    Owner->Status = "局域网端口不可用，已暂停接收。请检查端口后重新开启。";
                }
                Owner->Update();
            });
    }

    void DesktopService::VerifyRelayEnrollment(InternetSettings Settings,
        std::optional<Digest> Invitation, std::function<void(std::string)> Finished)
    {
        auto* Owner = Implementation.get();
        ValidateInternet(Settings, Owner->Options.TestInternet);
        if (!Settings.Enabled || !Settings.UseHub || !Settings.HubCertificate)
        {
            throw ProtocolError("invalid relay enrollment settings");
        }
        asio::co_spawn(Owner->Io, Owner->VerifyRelay(std::move(Settings), Invitation),
            [Finished = std::move(Finished)](std::exception_ptr Error, std::string Message)
            { Finished(Error ? "中转登记失败，请稍后重试。" : std::move(Message)); });
    }

    void DesktopService::AllowVirtualDisplay(bool Enabled)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Enabled]
            {
                Owner->Options.AllowVirtualDisplay = Enabled;
                if (!Enabled && Owner->Active && Owner->Active->Info.Hosting &&
                    (Owner->Active->Info.Requested.VirtualDisplay ||
                        (Owner->Active->Info.DisplayDevices &&
                            Owner->Active->Info.DisplayDevices->OwnedId)))
                {
                    Owner->CloseSession();
                }
                Owner->Update();
            });
    }

    void DesktopService::AllowScreenModes(bool Enabled)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Enabled]
            {
                Owner->Options.AllowScreenModes = Enabled;
                Owner->Options.AllowScreenScaling = Enabled;
                if (!Enabled && Owner->Active && Owner->Active->Info.Hosting &&
                    Owner->Active->Info.ScreenModeChanged)
                {
                    Owner->CloseSession();
                }
                Owner->Update();
            });
    }

    void DesktopService::SetFileLimit(unsigned Kbps)
    {
        if (Kbps && (Kbps < 32 || Kbps > MaxNetworkKbps))
        {
            throw ProtocolError("invalid file bandwidth limit");
        }
        Implementation->Post(
            [Owner = Implementation.get(), Kbps]
            {
                Owner->Options.FileLimitKbps = Kbps;
                if (Owner->Active)
                {
                    Owner->PaceFiles(*Owner->Active);
                }
            });
    }

    auto DesktopService::CanAwaitReceiverChange() const noexcept
        -> bool
    {
        const auto& Owner = *Implementation;
        const auto Window = static_cast<HWND>(Owner.Options.ClipboardOwner);
        return Owner.Options.ManagedReceiver && !Owner.Options.MachineIdentity &&
            Owner.Worker.get_id() != std::this_thread::get_id() &&
            (!Window || GetWindowThreadProcessId(Window, nullptr) != GetCurrentThreadId());
    }

    auto DesktopService::PostReceiverChange(std::function<bool()> Apply)
        -> std::future<bool>
    {
        auto* Owner = Implementation.get();
        const auto Deadline = CanAwaitReceiverChange() ? Clock::now() + ReceiverChangeWait
                                                       : Clock::time_point::max();
        std::promise<bool> Reply;
        auto Completion = Reply.get_future();
        // 由服务线程串行提交，管道超时后仍由该线程持有参数和回执，不借用调用方栈。
        asio::post(Owner->Io, [Owner, Deadline, Apply = std::move(Apply), Reply = std::move(Reply)]() mutable
        {
            if (Owner->Closing || Clock::now() >= Deadline)
            {
                Reply.set_value(false);
                return;
            }
            bool Saved = false;
            try
            {
                try
                {
                    Saved = Apply();
                    if (Saved && Owner->Status == ReceiverChangeFailed)
                    {
                        Owner->Status.clear();
                    }
                }
                catch (const std::exception& Error)
                {
                    Owner->Status = Owner->Options.ManagedReceiver ? ReceiverChangeFailed : Error.what();
                }
                Owner->Update();
            }
            catch (...)
            {
                Saved = false;
            }
            Reply.set_value(Saved);
        });
        return Completion;
    }

    auto DesktopService::AwaitReceiverChange(std::future<bool> Completion) const noexcept
        -> bool
    {
        if (!Completion.valid() || !CanAwaitReceiverChange())
        {
            return false;
        }
        try
        {
            return Completion.wait_for(ReceiverChangeWait) == std::future_status::ready && Completion.get();
        }
        catch (...)
        {
            return false;
        }
    }

    auto DesktopService::SetDirect(Digest Peer, bool Allow)
        -> std::future<bool>
    {
        return PostReceiverChange(
            [Owner = Implementation.get(), Peer, Allow]
            {
                auto Next = Owner->Trust;
                Next.SetDirect(Peer, Allow);
                Owner->Commit(std::move(Next));
                if (!Allow && Owner->Active && Owner->Active->SecureDesktop &&
                    Owner->Active->Peer == Peer)
                {
                    Owner->CloseSession(true);
                }
                if (!Allow && Owner->MediaResume && Owner->MediaResume->Peer == Peer)
                {
                    Owner->MediaResume.reset();
                }
                return true;
            });
    }

    void DesktopService::SetUnattendedAccess(bool Enabled)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Enabled]
            {
                if (!Owner->Options.ManagedReceiver)
                {
                    return;
                }
                Owner->UnattendedAccessEnabled_ = Enabled;
                Owner->Update();
            });
    }

    void DesktopService::SetTrustedLanDirect(bool Enabled)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Enabled]
            {
                if (Owner->TrustedLanDirectEnabled_ == Enabled)
                {
                    return;
                }
                Owner->TrustedLanDirectEnabled_ = Enabled;
                Owner->Update();
            });
    }

    void DesktopService::SetFileReceiving(bool Enabled)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Enabled]
            {
                Owner->Options.FileReceiving = Enabled;
                if (!Enabled && Owner->Active && Owner->Active->Files)
                {
                    auto& Link = Owner->Active->Files;
                    const auto File = Link->Progress();
                    if (File.Phase == FilePhase::Incoming) Link->Decide(File.Id, {});
                    if (File.Phase == FilePhase::Receiving) Link->Cancel(File.Id);
                }
                Owner->Update();
            });
    }

    void DesktopService::EndTerminal(std::uint64_t Id)
    {
        Implementation->Post([Owner = Implementation.get(), Id] { Owner->Terminals.End(Id); });
    }

    void DesktopService::AllowSecureDesktop(bool Enabled)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Enabled]
            {
                if (Owner->Options.ManagedReceiver)
                {
                    Owner->Options.SecureDesktop = Enabled;
                    if (!Enabled && Owner->Active && Owner->Active->SecureDesktop)
                    {
                        Owner->CloseSession(true);
                    }
                    Owner->Update();
                }
            });
    }

    auto DesktopService::Revoke(Digest Peer)
        -> std::future<bool>
    {
        return PostReceiverChange(
            [Owner = Implementation.get(), Peer]
            {
                auto Next = Owner->Trust;
                if (!Next.Revoke(Peer))
                {
                    return false;
                }
                Owner->Terminals.Revoke(Peer);
                Owner->Preview_.Clear();
                Owner->WallpaperCache_ = std::make_shared<State::WallpaperCache>();
                Owner->DevPreview_.RevokePeer(Hex(Peer));
                if (Owner->Active && Owner->Active->Peer == Peer)
                {
                    Owner->CloseSession(true);
                }
                if (Owner->MediaResume && Owner->MediaResume->Peer == Peer)
                {
                    Owner->MediaResume.reset();
                }
                Owner->Commit(std::move(Next));
                return true;
            });
    }

    auto DesktopService::RememberMachinePeer(Peer PeerInfo)
        -> std::future<bool>
    {
        return PostReceiverChange(
            [Owner = Implementation.get(), PeerInfo = std::move(PeerInfo)]() mutable
            {
                if (!Owner->Options.ManagedReceiver || Owner->Options.MachineIdentity ||
                    PeerInfo.Fingerprint == Owner->DeviceIdentity.Fingerprint || !PeerInfo.Address.Port)
                {
                    return false;
                }
                PeerInfo.Direct = false;
                Owner->Remember(std::move(PeerInfo));
                return true;
            });
    }

    void DesktopService::RefreshMachinePeers(std::vector<Peer> Peers)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Peers = std::move(Peers)]() mutable
            {
                if (Owner->Options.MachineIdentity)
                {
                    Owner->Commit(TrustRegistry(std::move(Peers)));
                    Owner->Update();
                }
            });
    }

    void DesktopService::AllowSystemAudio(bool Enabled)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Enabled]
            {
                Owner->Options.ShareAudio = Enabled;
                if (!Enabled && Owner->Active && Owner->Active->Info.Hosting &&
                    Owner->Active->Info.AudioShared)
                {
                    Owner->CloseSession();
                }
                Owner->Update();
            });
    }

    void DesktopService::SetAccessPassword(std::string Password)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Password = std::move(Password)]() mutable
            {
                if (Password.empty())
                {
                    Owner->AccessPasswordSet_ = false;
                    Owner->AccessPasswordSalt_.fill(0);
                    Owner->AccessPasswordHash_.fill(0);
                }
                else
                {
                    if (RAND_bytes(Owner->AccessPasswordSalt_.data(),
                            static_cast<int>(Owner->AccessPasswordSalt_.size())) == 1)
                    {
                        Owner->AccessPasswordHash_ = runtime::Sha256Concat(
                            {Owner->AccessPasswordSalt_, runtime::BytesView(Password)});
                        Owner->AccessPasswordSet_ = true;
                    }
                }
                Owner->Update();
            });
    }

    void DesktopService::SetAccessLocked(bool Locked)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Locked]
            {
                Owner->AccessLocked_ = Locked;
                Owner->Update();
            });
    }

    void DesktopService::SetClientAccessPassword(std::string Password)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Password = std::move(Password)]() mutable
            { Owner->ClientAccessPassword_ = std::move(Password); });
    }

    DesktopState DesktopService::Snapshot() const
    {
        std::scoped_lock Guard(Implementation->ViewMutex);
        return Implementation->View;
    }

    auto DesktopService::Connections(std::optional<Digest> Device) const -> ConnectionHistory
    {
        return Implementation->Journal.Read(Device);
    }

    auto DesktopService::UnattendedAccessEnabled() const
        -> bool
    {
        std::scoped_lock Guard(Implementation->ViewMutex);
        return Implementation->View.UnattendedAccessEnabled;
    }

    auto DesktopService::TrustedLanDirectEnabled() const
        -> bool
    {
        std::scoped_lock Guard(Implementation->ViewMutex);
        return Implementation->View.TrustedLanDirectEnabled;
    }

    Digest DesktopService::Fingerprint() const
    {
        return Implementation->DeviceIdentity.Fingerprint;
    }
} // namespace lr::windows
