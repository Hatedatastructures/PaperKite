#include <platform/windows/Runtime.hpp>
#include <media/LatencyLab.hpp>
#include "Runtime/State.hpp"

#include <algorithm>
#include <chrono>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace lr::windows
{
    void DesktopService::ChangeQuality(VideoConfig Quality, std::uint64_t Generation,
        QualityPolicy Policy)
    {
        const auto Submitted = Clock::now();
        Implementation->Post(
            [Owner = Implementation.get(), Quality, Generation, Policy, Submitted]
            {
                const auto& Current = Owner->Active;
                if (Current && !Current->Info.Hosting && Current->Ready && !Current->Stopped &&
                    Current->Info.VideoTransition.empty() &&
                    (!Generation || Current->Info.Generation == Generation))
                {
                    Current->NextQuality.emplace(Quality, Policy);
                    Current->VideoChangeStarted = Submitted;
                    Current->Info.VideoChangeMs.reset();
                    Current->Info.QualityFallback.clear();
                    Current->Info.VideoTransition = "正在核对两端能力…";
                    if (Current->QualityWake)
                    {
                        Current->QualityWake->cancel();
                    }
                    Owner->Update();
                }
            });
    }

    void DesktopService::SendInputEvent(Input Event, std::uint64_t Generation, unsigned Display)
    {
        if (media::LatencyLab().Enabled())
        {
            media::LatencyLab().Record(media::LatencyStage::T0InputArrival,
                media::LatencyLab().NextTraceId(), Display, static_cast<std::uint32_t>(Event.Kind));
        }
        Implementation->EnqueueInput(Event, Generation, Display);
    }

    void DesktopService::SendSas(std::uint64_t Generation)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Generation]
            {
                const auto& Current = Owner->Active;
                if (Current && !Current->Info.Hosting && Current->Ready && !Current->Stopped &&
                    Current->Info.Generation == Generation && Current->Info.SasAvailable)
                {
                    Current->SasPending = true;
                    if (Current->QualityWake)
                    {
                        Current->QualityWake->cancel();
                    }
                }
            });
    }

    void DesktopService::SetPrivacyScreen(bool Enabled, std::uint64_t Generation)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Enabled, Generation]
            {
                const auto& Current = Owner->Active;
                if (Current && !Current->Info.Hosting && Current->Ready && !Current->Stopped &&
                    Current->Info.Generation == Generation)
                {
                    Current->NextPrivacyBlank = Enabled;
                    if (Current->QualityWake)
                    {
                        Current->QualityWake->cancel();
                    }
                }
            });
    }

    std::shared_ptr<const media::VideoStill> DesktopService::CaptureScreenshot() const
    {
        auto Promise = std::make_shared<std::promise<std::shared_ptr<const media::VideoStill>>>();
        auto Future = Promise->get_future();
        Implementation->Post(
            [Owner = Implementation.get(), Promise]
            {
                std::shared_ptr<const media::VideoStill> Still;
                const auto& Current = Owner->Active;
                if (Current && !Current->Info.Hosting && Current->Media && Current->Ready &&
                    !Current->Stopped)
                {
                    Still = Current->Media->CopyVideoStill(true);
                }
                Promise->set_value(std::move(Still));
            });
        if (Future.wait_for(std::chrono::seconds(2)) == std::future_status::ready)
        {
            return Future.get();
        }
        return {};
    }

    bool DesktopService::StartRecording(std::filesystem::path OutputPath, std::uint64_t Generation)
    {
        auto Promise = std::make_shared<std::promise<bool>>();
        auto Future = Promise->get_future();
        Implementation->Post(
            [Owner = Implementation.get(), OutputPath = std::move(OutputPath), Generation,
                Promise]() mutable
            {
                bool Started = false;
                const auto& Current = Owner->Active;
                if (Current && !Current->Info.Hosting && Current->Media && Current->Ready &&
                    !Current->Stopped && Current->Info.Generation == Generation)
                {
                    Started = Current->Media->StartRecording(OutputPath);
                    Current->Info.Recording = Current->Media->IsRecording();
                    if (Started && Current->Info.DamageSupported && Current->QualityPolicy.DataSaver)
                        Current->QueuePerformance();
                    if (Started && Current->QualityWake) Current->QualityWake->cancel();
                    Owner->Update();
                }
                Promise->set_value(Started);
            });
        if (Future.wait_for(std::chrono::seconds(3)) == std::future_status::ready)
        {
            return Future.get();
        }
        return false;
    }

    void DesktopService::StopRecording()
    {
        Implementation->Post(
            [Owner = Implementation.get()]
            {
                const auto& Current = Owner->Active;
                if (Current && !Current->Info.Hosting && Current->Media)
                {
                    Current->Media->StopRecording();
                    Current->Info.Recording = false;
                    if (Current->Info.DamageSupported && Current->QualityPolicy.DataSaver)
                        Current->QueuePerformance();
                    if (Current->QualityWake) Current->QualityWake->cancel();
                    Owner->Update();
                }
            });
    }

    void DesktopService::AllowClipboard(bool Allowed, std::uint64_t Generation)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Allowed, Generation]
            {
                auto& Current = Owner->Active;
                if (!Current || !Current->Info.Hosting || !Current->Ready || Current->Stopped ||
                    Current->Info.Generation != Generation || !Current->Info.ClipboardSupported)
                {
                    return;
                }
                Current->Info.ClipboardAllowed = Allowed;
                Owner->Update();
            });
    }

    void DesktopService::RequestClipboard(bool ReadRemote, std::uint64_t Generation)
    {
        const auto Current = Snapshot().Session;
        if (Current.Hosting || Current.Phase != Phase::Streaming ||
            Current.Generation != Generation || !Current.ClipboardSupported ||
            Current.ClipboardPending)
        {
            return;
        }
        ClipboardContent Content{ClipboardResult::Success, {}};
        if (!ReadRemote)
        {
            Content = Implementation->ReadClipboard();
        }
        Implementation->Post(
            [Owner = Implementation.get(), ReadRemote, Generation,
                Content = std::move(Content)]() mutable
            {
                auto& ActiveSession = Owner->Active;
                if (!ActiveSession || ActiveSession->Info.Hosting || !ActiveSession->Ready ||
                    ActiveSession->Stopped || ActiveSession->Info.Generation != Generation ||
                    !ActiveSession->Info.ClipboardSupported || ActiveSession->Info.ClipboardPending)
                {
                    return;
                }
                ActiveSession->ClipboardRequest.emplace(
                    runtime::ClipboardRequest{ReadRemote, std::move(Content)});
                ActiveSession->Info.ClipboardPending = true;
                ActiveSession->Info.ClipboardResult.reset();
                if (ActiveSession->QualityWake)
                {
                    ActiveSession->QualityWake->cancel();
                }
                Owner->Update();
            });
    }

    void DesktopService::SyncClipboard(bool Enabled, std::uint64_t Generation)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Enabled, Generation]
            {
                const auto& Current = Owner->Active;
                if (!Current || Current->Info.Hosting || !Current->Ready || Current->Stopped ||
                    Current->Info.Generation != Generation || !Current->Info.ClipboardSupported)
                {
                    return;
                }
                Owner->StopClipboardSync(*Current);
                Current->Info.ClipboardSync = Enabled;
                Current->LastClipboardSeq = ClipboardSequence();
                Current->NextRichClipboardPoll = {};
                Current->NextClipboardSample = {};
                if (Current->QualityWake)
                {
                    Current->QualityWake->cancel();
                }
                Owner->Update();
            });
    }

    void DesktopService::NotifyClipboardChanged(std::uint64_t Generation)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Generation]
            {
                const auto& Current = Owner->Active;
                if (!Current || Current->Info.Hosting || Current->Info.Generation != Generation ||
                    !Current->Ready || Current->Stopped || !Current->Info.ClipboardSupported ||
                    !Current->Info.ClipboardSync || Current->InputRecoverySince || Owner->LocalInteraction)
                {
                    return;
                }
                Current->ClipboardPushPending = true;
                Current->NextRichClipboardPoll = {};
                Current->NextClipboardSample = {};
                Current->NextClipboardWake = {};
                if (Current->QualityWake)
                {
                    Current->QualityWake->cancel();
                }
            });
    }

    void DesktopService::ClipboardShortcut(std::uint64_t Generation, std::function<void(bool)> ResumePaste)
    {
        const auto Requested = Clock::now();
        const auto Sequence = ClipboardSequence();
        Implementation->Post(
            [Owner = Implementation.get(), Generation, Requested, Sequence, Resume = std::move(ResumePaste)]() mutable
            {
                const auto& Current = Owner->Active;
                if (!Current || Current->Info.Hosting || Current->Info.Generation != Generation ||
                    !Current->Ready || Current->Stopped || !Current->Info.ClipboardSupported ||
                    !Current->Info.ClipboardSync || Current->InputRecoverySince || Owner->LocalInteraction)
                {
                    if (Resume)
                    {
                        Resume(false);
                    }
                    return;
                }
                Current->LastForegroundAt = Requested;
                if (Resume)
                {
                    if (Current->ResumePaste)
                    {
                        Resume(false);
                        return;
                    }
                    Current->ResumePaste = std::move(Resume);
                    // 富剪贴板支持大图片与最多 256 MiB 文件拷贝，给予充裕上传屏障防止大文件粘贴被 2 秒超时误取消。
                    Current->PasteDeadline = Requested + (Current->RichClipboardSupported
                        ? std::chrono::seconds(15)
                        : std::chrono::seconds(2));
                }
                else
                {
                    Current->CopyUntil = Requested + std::chrono::milliseconds(900);
                    Current->CopySequence = Sequence;
                }
                Current->NextRichClipboardPoll = {};
                Current->NextClipboardSample = {};
                Current->NextClipboardWake = {};
                if (Current->QualityWake)
                {
                    Current->QualityWake->cancel();
                }
            });
    }

    void DesktopService::MuteSystemAudio(bool Muted, std::uint64_t Generation)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Muted, Generation]
            {
                auto& Current = Owner->Active;
                if (!Current || Current->Info.Generation != Generation || !Current->Media ||
                    !Current->Info.AudioShared || Current->Stopped)
                {
                    return;
                }
                Current->Media->MuteAudio(Muted);
                Current->Info.AudioMuted = Muted;
                Owner->Update();
            });
    }

    void DesktopService::SelectDisplay(unsigned Display, std::uint64_t Generation)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Display, Generation]
            {
                auto& Current = Owner->Active;
                if (!Current || Current->Info.Generation != Generation || !Current->Media ||
                    Current->Stopped || !Current->Info.VideoTransition.empty() ||
                    Display == Current->Info.Display ||
                    std::ranges::find(Current->Info.Displays, Display, &DisplayMode::Id) ==
                        Current->Info.Displays.end())
                {
                    return;
                }
                Current->NextDisplay = Display;
                Current->VideoChangeStarted = Clock::now();
                Current->Info.VideoChangeMs.reset();
                Current->Info.QualityFallback.clear();
                Current->Info.VideoTransition = "正在核对显示器…";
                if (Current->QualityWake)
                {
                    Current->QualityWake->cancel();
                }
                Owner->Update();
            });
    }

    void DesktopService::OpenDisplayStream(unsigned Display, void* RenderWindow,
        std::uint64_t Generation)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Display, RenderWindow, Generation]
            {
                const auto& Current = Owner->Active;
                if (!Current || !Generation || Current->Info.Generation != Generation ||
                    !Current->Ready || Current->Stopped || Current->Info.Hosting ||
                    !Current->Info.DisplayStreamsSupported || Display == Current->Info.Display ||
                    std::ranges::find(Current->Info.Displays, Display, &DisplayMode::Id) ==
                        Current->Info.Displays.end())
                {
                    return;
                }
                auto& Streams = Current->Info.DisplayStreams;
                std::erase(Current->Info.ClosedDisplayStreams, Display);
                if (auto Existing = std::ranges::find(Streams, Display, &DisplayStreamInfo::Id);
                    Existing != Streams.end())
                {
                    Current->DisplaySurfaces[Display] = RenderWindow;
                    Existing->Error.clear();
                }
                else if (Streams.size() < runtime::MaxDetachedDisplays)
                {
                    Current->DisplaySurfaces.emplace(Display, RenderWindow);
                    Streams.push_back({Display});
                }
                if (Current->QualityWake)
                {
                    Current->QualityWake->cancel();
                }
                Owner->Update();
            });
    }

    void DesktopService::CloseDisplayStream(unsigned Display)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Display]
            {
                const auto& Current = Owner->Active;
                if (!Current || Current->Info.Hosting)
                {
                    return;
                }
                Current->DisplaySurfaces.erase(Display);
                if (std::ranges::find(Current->Info.DisplayStreams, Display, &DisplayStreamInfo::Id) ==
                    Current->Info.DisplayStreams.end())
                {
                    Owner->ConfirmDisplayStreamClosed(*Current, Display);
                    Owner->Update();
                }
                if (Current->QualityWake)
                {
                    Current->QualityWake->cancel();
                }
            });
    }

    void DesktopService::SetDisplayStreamFps(unsigned Display, unsigned Fps,
        std::uint64_t Generation)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Display, Fps, Generation]
            {
                const auto& Current = Owner->Active;
                if (!Current || Current->Info.Generation != Generation || Current->Info.Hosting ||
                    !Current->Ready || Current->Stopped)
                {
                    return;
                }
                Current->PendingDisplayRates.emplace_back(Display, Fps);
                if (Current->QualityWake)
                {
                    Current->QualityWake->cancel();
                }
            });
    }

    void DesktopService::SetStreamPerformance(bool FullFps, bool FullBitrate, std::uint64_t Generation)
    {
        Implementation->Post(
            [Owner = Implementation.get(), FullFps, FullBitrate, Generation]
            {
                const auto& Current = Owner->Active;
                if (!Current || Current->Info.Generation != Generation || Current->Info.Hosting ||
                    !Current->Ready || Current->Stopped)
                {
                    return;
                }
                Current->Info.FullFps = FullFps;
                Current->Info.FullBitrate = FullBitrate;
                Current->QueuePerformance();
                if (Current->QualityWake)
                {
                    Current->QualityWake->cancel();
                }
                Owner->Update();
            });
    }

    void DesktopService::ExposeVideo(std::uint64_t Generation, unsigned Display)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Generation, Display]
            {
                const auto& Current = Owner->Active;
                if (!Current || Current->Info.Hosting || !Current->Ready || Current->Stopped ||
                    (Generation && Current->Info.Generation != Generation))
                {
                    return;
                }
                if (Display != 0 && Display != Current->Info.Display)
                {
                    if (const auto It = Current->DisplayEndpoints.find(Display);
                        It != Current->DisplayEndpoints.end() && It->second)
                    {
                        It->second->Expose();
                        return;
                    }
                }
                if (Current->Media)
                {
                    Current->Media->Expose();
                }
            });
    }

    void DesktopService::SetZoomOneToOne(bool Enabled, std::uint64_t Generation)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Enabled, Generation]
            {
                const auto& Current = Owner->Active;
                if (!Current || Current->Info.Hosting || Current->Stopped ||
                    (Generation && Current->Info.Generation != Generation))
                {
                    return;
                }
                Current->ZoomOneToOne = Enabled;
                if (Current->Media)
                {
                    Current->Media->SetZoomOneToOne(Enabled);
                }
                for (const auto& [Id, Ep] : Current->DisplayEndpoints)
                {
                    if (Ep)
                    {
                        Ep->SetZoomOneToOne(Enabled);
                    }
                }
            });
    }

    void DesktopService::SetVoiceUplinkEnabled(bool Enabled, std::uint64_t Generation)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Enabled, Generation]
            {
                const auto& Current = Owner->Active;
                if (!Current || Current->Info.Generation != Generation || Current->Info.Hosting ||
                    !Current->Ready || Current->Stopped)
                {
                    return;
                }
                if (Enabled && !Current->VoiceMic)
                {
                    auto WeakSession = std::weak_ptr(Current);
                    auto Executor = Owner->Io.get_executor();
                    Current->VoiceMic = std::make_unique<VoiceMicSender>(
                        [WeakSession, Executor](std::vector<std::uint8_t> Frame)
                        {
                            if (auto Locked = WeakSession.lock())
                            {
                                {
                                    std::scoped_lock Guard(Locked->VoiceQueueMutex);
                                    while (Locked->PendingVoiceFrames.size() >= 6)
                                    {
                                        Locked->PendingVoiceFrames.pop_front();
                                    }
                                    Locked->PendingVoiceFrames.push_back(std::move(Frame));
                                }
                                asio::post(Executor,
                                    [WeakSession]()
                                    {
                                        if (auto S = WeakSession.lock(); S && S->QualityWake)
                                        {
                                            S->QualityWake->cancel();
                                        }
                                    });
                            }
                        });
                }
                else if (!Enabled && Current->VoiceMic)
                {
                    Current->VoiceMic->Close();
                    Current->VoiceMic.reset();
                }
                Current->Info.VoiceUplinkActive = static_cast<bool>(Current->VoiceMic);
                Owner->Update();
            });
    }

    void DesktopService::SetScreenSize(ScreenSize Size, std::uint64_t Generation,
        unsigned DisplayId)
    {
        (void)MakeScreenSize(Size);
        Implementation->Post(
            [Owner = Implementation.get(), Size, Generation, DisplayId]
            {
                const auto& Current = Owner->Active;
                if (!Current || Current->Info.Generation != Generation || !Current->Media ||
                    Current->Stopped || Current->Info.Hosting ||
                    !Current->Info.VideoTransition.empty())
                {
                    return;
                }
                const bool HasOptions = Current->Info.ScreenModeOptions.has_value() ||
                    (DisplayId && Current->Info.DisplayScreenModes.contains(DisplayId));
                if (!HasOptions)
                {
                    return;
                }
                Current->NextScreenSize = std::make_pair(Size, DisplayId);
                Current->VideoChangeStarted = Clock::now();
                Current->Info.VideoChangeMs.reset();
                Current->Info.QualityFallback.clear();
                Current->Info.VideoTransition = "正在切换被控屏分辨率…";
                if (Current->QualityWake)
                {
                    Current->QualityWake->cancel();
                }
                Owner->Update();
            });
    }

    void DesktopService::SetScreenScale(unsigned Percent, std::uint64_t Generation,
        unsigned DisplayId)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Percent, Generation, DisplayId]
            {
                const auto& Current = Owner->Active;
                if (!Current || Current->Info.Generation != Generation || !Current->Media ||
                    Current->Stopped || Current->Info.Hosting ||
                    !Current->Info.VideoTransition.empty())
                {
                    return;
                }
                const ScreenScales* Opts = nullptr;
                if (DisplayId)
                {
                    if (const auto It = Current->Info.DisplayScreenScales.find(DisplayId);
                        It != Current->Info.DisplayScreenScales.end())
                    {
                        Opts = &It->second;
                    }
                }
                if (!Opts && Current->Info.ScreenScaleOptions)
                {
                    Opts = &*Current->Info.ScreenScaleOptions;
                }
                if (!Opts)
                {
                    return;
                }
                if (std::ranges::find(Opts->Values, Percent) == Opts->Values.end())
                {
                    return;
                }
                Current->NextScreenScale = std::make_pair(Percent, DisplayId);
                if (Current->QualityWake)
                {
                    Current->QualityWake->cancel();
                }
            });
    }

    void DesktopService::RequestDisplayScreenOptions(unsigned DisplayId, std::uint64_t Generation)
    {
        Implementation->Post(
            [Owner = Implementation.get(), DisplayId, Generation]
            {
                const auto& Current = Owner->Active;
                if (!Current || Current->Info.Generation != Generation || !Current->Media ||
                    Current->Stopped || Current->Info.Hosting)
                {
                    return;
                }
                Current->NextScreenOptionsDisplay = DisplayId;
                if (Current->QualityWake)
                {
                    Current->QualityWake->cancel();
                }
            });
    }

    void DesktopService::ManageDisplay(DisplayCommand Command, std::uint64_t Generation)
    {
        (void)MakeDisplayCommand(Command);
        Implementation->Post(
            [Owner = Implementation.get(), Command, Generation]
            {
                const auto& Current = Owner->Active;
                if (!Current || Current->Info.Hosting || !Current->Ready || Current->Stopped ||
                    Current->Info.Generation != Generation || !Current->Info.ManagedDisplays ||
                    Current->Info.DisplayCommandPending || !Current->Info.VideoTransition.empty())
                {
                    return;
                }
                Current->NextDisplayCommand = Command;
                Current->Info.DisplayCommandPending = true;
                if (Current->QualityWake)
                {
                    Current->QualityWake->cancel();
                }
                Owner->Update();
            });
    }

    void DesktopService::SetMuteHostAudio(bool Enabled)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Enabled]
            {
                Owner->Options.MuteHostAudio = Enabled;
                if (Owner->Active)
                {
                    Owner->Active->Info.HostAudioIsolation = EvaluateHostMuteIsolation(Enabled);
                    Owner->Update();
                }
            });
    }

    void DesktopService::SetGamepadDeadzone(std::uint16_t Threshold)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Threshold]
            {
                Owner->Options.GamepadDeadzone = std::min<std::uint16_t>(Threshold, 16000u);
            });
    }

    void DesktopService::OfferFile(std::filesystem::path Source, std::uint64_t Generation)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Source = std::move(Source), Generation]
            {
                const auto& Current = Owner->Active;
                if (Current && Current->Info.Generation == Generation && Current->Files &&
                    Current->Ready && !Current->Stopped)
                {
                    Current->Files->Offer(Source);
                }
            });
    }

    void DesktopService::OfferFiles(std::vector<std::filesystem::path> Sources, std::uint64_t Generation)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Sources = std::move(Sources), Generation]() mutable
            {
                const auto& Current = Owner->Active;
                if (Current && Current->Info.Generation == Generation && Current->Files &&
                    Current->Ready && !Current->Stopped)
                {
                    Current->Files->OfferBatch(Sources);
                }
            });
    }

    void DesktopService::OfferClipboardBitmap(Bytes Bitmap, std::uint64_t Generation)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Bitmap = std::move(Bitmap), Generation]() mutable
            {
                const auto& Current = Owner->Active;
                if (Current && Current->Info.Generation == Generation && Current->Files &&
                    Current->Ready && !Current->Stopped)
                {
                    Current->Files->OfferBitmap(std::move(Bitmap));
                }
            });
    }

    void DesktopService::ApproveFile(std::optional<std::filesystem::path> Destination,
        std::uint64_t Generation, std::uint64_t Id)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Destination = std::move(Destination), Generation,
                Id]() mutable
            {
                const auto& Current = Owner->Active;
                if (Current && Current->Info.Generation == Generation && Current->Files &&
                    Current->Ready && !Current->Stopped)
                {
                    Current->Files->Decide(Id, std::move(Destination));
                }
            });
    }

    void DesktopService::CancelFile(std::uint64_t Generation, std::uint64_t Id)
    {
        Implementation->Post(
            [Owner = Implementation.get(), Generation, Id]
            {
                const auto& Current = Owner->Active;
                if (Current && Current->Info.Generation == Generation && Current->Files)
                {
                    Current->Files->Cancel(Id);
                }
            });
    }

    void DesktopService::SetLocalInteraction(bool Engaged)
    {
        std::scoped_lock Lock(Implementation->InteractionMutex);
        Implementation->UserDialog = Engaged;
        const bool WasEngaged = Implementation->LocalInteraction.exchange(Engaged || Implementation->FilePrompt);
        if (Engaged && !WasEngaged)
        {
            Implementation->Post(
                [Owner = Implementation.get()]
                {
                    if (Owner->Active && Owner->Active->Permit)
                    {
                        Owner->Active->Permit->Release();
                    }
                });
        }
    }

    void DesktopService::Interrupted()
    {
        Implementation->Post(
            [Owner = Implementation.get()]
            {
                if (Owner->Options.ManagedReceiver)
                {
                    if (Owner->PendingConfirmation)
                    {
                        Owner->Decision = false;
                    }
                    Owner->ClosePairing();
                }
                else
                {
                    Owner->StopListening();
                }
                Owner->CloseSession();
                Owner->Status = "the desktop was locked or the display changed";
                Owner->Update();
            });
    }

    void DesktopService::DisplayChanged()
    {
        Implementation->Post(
            [Owner = Implementation.get()]
            {
                const auto& Current = Owner->Active;
                if (!Current || !Current->Info.Hosting || !Current->Ready ||
                    Current->UpdatingDisplay || Owner->Options.TestPattern ||
                    Owner->Options.TestHdr)
                {
                    return;
                }
                if (Clock::now() < Current->SuppressDisplayChangeUntil)
                {
                    const auto PrevBounds = Current->Display.Bounds;
                    if (runtime::RefreshCaptureDisplay(Current->Display) &&
                        Current->Display.Bounds != PrevBounds && Current->Permit)
                    {
                        Current->Permit->Enable(Current->Display.Bounds);
                    }
                    return;
                }
                const auto PrevBounds = Current->Display.Bounds;
                if (!runtime::RefreshCaptureDisplay(Current->Display))
                {
                    Owner->CloseSession();
                    Owner->Status = "the capture display mode changed";
                    Owner->Update();
                }
                else if (Current->Display.Bounds != PrevBounds && Current->Permit)
                {
                    Current->Permit->Enable(Current->Display.Bounds);
                }
            });
    }
} // namespace lr::windows
