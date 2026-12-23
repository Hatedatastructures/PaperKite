#include <platform/windows/detail/runtime/ConnectionJournal.hpp>

#include <platform/windows/Credentials.hpp>
#include <platform/windows/Runtime.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <span>
#include <stdexcept>
#include <utility>

namespace lr::windows
{
    namespace
    {
        using namespace std::chrono_literals;

        // 固定字节序，禁止持久化结构体填充字节、原始异常、设备名或用户输入。
        template<class T>
        auto Put(Bytes& Data, T Value) -> void
        {
            for (unsigned Index = 0; Index < sizeof(T); ++Index)
            {
                Data.push_back(static_cast<std::uint8_t>(Value >> (Index * 8)));
            }
        }

        template<class T>
        auto Take(std::span<const std::uint8_t>& Data) -> T
        {
            if (Data.size() < sizeof(T)) throw ProtocolError("incomplete connection record");
            T Value = 0;
            for (unsigned Index = 0; Index < sizeof(T); ++Index)
            {
                Value |= static_cast<T>(Data[Index]) << (Index * 8);
            }
            Data = Data.subspan(sizeof(T));
            return Value;
        }

        auto Encode(const std::deque<ConnectionRecord>& Rows) -> Bytes
        {
            Bytes Data{'P', 'K', 'C', 1};
            for (const auto& Row : Rows)
            {
                Data.insert(Data.end(), Row.Device.begin(), Row.Device.end());
                for (auto Value : {Row.Started, Row.LanMs, Row.OtherMs, Row.LanBytes, Row.OtherBytes}) Put(Data, Value);
                for (auto Value : {Row.Stalls, Row.Recoveries, Row.Lost, Row.Dropped, Row.PeakRtt, Row.PeakJitter, Row.Routes})
                {
                    Put(Data, Value);
                }
                Data.push_back((Row.Files ? 1 : 0) | (Row.Connected ? 2 : 0));
                for (const auto& Event : Row.Issues)
                {
                    Put(Data, Event.Second);
                    Data.push_back(static_cast<std::uint8_t>(Event.Kind));
                    Put(Data, Event.Value);
                }
            }
            return Data;
        }

        auto Decode(std::span<const std::uint8_t> Data) -> std::deque<ConnectionRecord>
        {
            std::deque<ConnectionRecord> Rows;
            if (Data.empty()) return Rows;
            if (Take<unsigned>(Data) != 0x01434b50) throw ProtocolError("unknown connection record");
            while (!Data.empty())
            {
                if (Rows.size() == ConnectionJournal::Capacity || Data.size() < Digest{}.size())
                {
                    throw ProtocolError("invalid connection history");
                }
                auto& Row = Rows.emplace_back();
                std::copy_n(Data.begin(), Row.Device.size(), Row.Device.begin());
                Data = Data.subspan(Row.Device.size());
                for (auto* Value : {&Row.Started, &Row.LanMs, &Row.OtherMs, &Row.LanBytes, &Row.OtherBytes})
                {
                    *Value = Take<std::uint64_t>(Data);
                }
                for (auto* Value : {&Row.Stalls, &Row.Recoveries, &Row.Lost, &Row.Dropped, &Row.PeakRtt,
                         &Row.PeakJitter, &Row.Routes})
                {
                    *Value = Take<std::uint32_t>(Data);
                }
                const auto Flags = Take<std::uint8_t>(Data);
                Row.Files = (Flags & 1) != 0;
                Row.Connected = (Flags & 2) != 0;
                for (auto& Event : Row.Issues)
                {
                    Event.Second = Take<unsigned>(Data);
                    Event.Kind = static_cast<ConnectionEvent>(Take<std::uint8_t>(Data));
                    Event.Value = Take<unsigned>(Data);
                    if (Event.Kind > ConnectionEvent::File) throw ProtocolError("invalid connection event");
                }
            }
            return Rows;
        }

        auto ErrorCategory(std::string_view Status) -> ConnectionEvent
        {
            if (Status == "media-packets-stalled") return ConnectionEvent::Stall;
            if (Status.starts_with("media") || Status.starts_with("input-")) return ConnectionEvent::Media;
            if (Status == "network" || Status == "signaling-interrupted") return ConnectionEvent::Network;
            if (Status == "trust" || Status == "authorization") return ConnectionEvent::Denied;
            if (Status.starts_with("peer-")) return ConnectionEvent::Unavailable;
            return ConnectionEvent::None;
        }

        auto Millis(double Value) -> unsigned
        {
            return std::isfinite(Value) ? static_cast<unsigned>(std::clamp(std::round(Value), 0., 3600000.)) : 0;
        }

        auto Delta(std::uint64_t Value, std::uint64_t& Previous) -> std::uint64_t
        {
            const auto Before = std::exchange(Previous, Value);
            return Value >= Before ? Value - Before : Value;
        }
    }

    auto ConnectionJournal::ActiveRecord::Issue(ConnectionEvent Kind, unsigned Value) -> void
    {
        if (Kind == ConnectionEvent::None) return;
        auto& Items = Row.Issues;
        const auto Second = static_cast<unsigned>((Row.LanMs + Row.OtherMs) / 1000);
        if (Items.front().Kind == Kind && Items.front().Second == Second) return;
        std::move_backward(Items.begin(), Items.end() - 1, Items.end());
        Items.front() = {Second, Kind, Value};
    }

    auto ConnectionJournal::ActiveRecord::Update(SessionInfo& Info, ConnectionSample Sample) -> void
    {
        const auto Now = Sample.Now;
        const bool Ready = Info.Phase == Phase::Streaming;
        if (Streaming && Now > Last)
        {
            const auto Elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Now - Last);
            (Totals.Lan ? Row.LanMs : Row.OtherMs) += Elapsed.count();
            Last += Elapsed;
        }
        else Last = Now;
        const bool Lan = Info.Route == MediaRoute::Lan && !Info.TailnetPeer.Value && !Info.Proxied && !Info.SignalingViaHub;
        if (Info.Generation != Generation || Totals.Lan != Lan || Streaming != Ready)
        {
            if (Info.Generation != Generation)
            {
                Streams.clear();
                Generation = Info.Generation;
            }
            RateAt = LastFrame = Now;
            Totals.BytesPerSecond = Totals.VideoMbps = -1;
            Video = Bytes = 0;
            Stalled = Slow = Loss = false;
        }
        Streaming = Ready;
        Totals.Lan = Lan;
        Row.Connected |= Ready;
        if (Ready) Row.Routes |= Info.TailnetPeer.Value ? 16u :
            (!Lan && Info.Route == MediaRoute::Lan ? 2u : 1u << static_cast<unsigned>(Info.Route));
        std::uint64_t Added = Sample.ControlBytes;
        std::uint64_t VideoAdded = 0, Lost = 0;
        if (Ready && !Row.Files)
        {
            for (auto& [Id, Previous] : Streams) Previous.Seen = false;
            const auto Collect = [&](unsigned Id, const media::Stats& Stats)
            {
                auto& Previous = Streams[Id];
                Previous.Seen = true;
                VideoAdded += Delta(Stats.RtpBytes, Previous.Video);
                Added += Delta(Stats.AudioBytes + Stats.InputBytes, Previous.Extra);
                Row.Dropped += static_cast<unsigned>(Delta(Stats.Dropped, Previous.Dropped));
                if (Stats.PacketsLost >= 0)
                {
                    const auto Count = static_cast<std::uint64_t>(Stats.PacketsLost);
                    Lost += Count - std::min(Count, Previous.Lost);
                    Previous.Lost = Count;
                }
            };
            Collect(0, Info.Video);
            for (const auto& Stream : Info.DisplayStreams)
            {
                if (Stream.Id && Stream.Error.empty()) Collect(Stream.Id, Stream.Video);
            }
            std::erase_if(Streams, [](const auto& Pair) { return !Pair.second.Seen; });
        }
        Added += VideoAdded;
        (Lan ? Totals.LanBytes : Totals.OtherBytes) += Added;
        Row.LanBytes = Totals.LanBytes;
        Row.OtherBytes = Totals.OtherBytes;
        Bytes += Added;
        Video += VideoAdded;
        if (Now - RateAt >= 1s)
        {
            const auto Seconds = std::chrono::duration<double>(Now - RateAt).count();
            Totals.BytesPerSecond = Bytes / Seconds;
            Totals.VideoMbps = Video * .000008 / Seconds;
            Bytes = Video = 0;
            RateAt = Now;
        }
        Info.Traffic = Totals;
        const bool Interruption = Info.MediaRecovering || (Row.Connected && Info.Phase == Phase::Reconnecting &&
            Info.VideoTransition.empty() && Sample.Status != "ok");
        if (Interruption && !Recovering)
        {
            ++Row.Recoveries;
            Issue(ConnectionEvent::Recovery);
        }
        Recovering = Interruption;
        if (Info.File.Phase == FilePhase::Failed && !FileFailed) Issue(ConnectionEvent::File);
        FileFailed = Info.File.Phase == FilePhase::Failed;
        if (!Ready) return;
        const auto Rtt = Millis(Info.Video.MediaRttMs >= 0 ? Info.Video.MediaRttMs : Info.SignalingRttMs);
        Row.PeakRtt = std::max(Row.PeakRtt, Rtt);
        Row.PeakJitter = std::max(Row.PeakJitter, Millis(Info.Video.JitterMs));
        if (!Slow && Rtt >= 200) Issue(ConnectionEvent::Latency, Rtt);
        Slow = Rtt >= 200;
        Row.Lost += static_cast<unsigned>(Lost);
        if (Lost && !Loss) Issue(ConnectionEvent::Loss, static_cast<unsigned>(Lost));
        Loss = Lost != 0;
        // 静止去重、换屏以及主动降帧不能按黑屏卡顿处理。
        if (!Info.SendingMedia || Info.Video.Frames != Frames || !Info.VideoTransition.empty() ||
            Info.TransitionStill || Row.Files || Info.TargetFps < 5)
        {
            LastFrame = Now;
            Frames = Info.Video.Frames;
            Stalled = false;
        }
        else if (!Stalled && Now - LastFrame >= 750ms)
        {
            Stalled = true;
            ++Row.Stalls;
            Issue(ConnectionEvent::Stall, Millis(std::chrono::duration<double, std::milli>(Now - LastFrame).count()));
        }
    }

    ConnectionJournal::ConnectionJournal(std::filesystem::path Path) : Path_(std::move(Path))
    {
        if (Path_.empty()) return;
        try
        {
            Completed_ = Decode(LoadUserSettings(Path_));
        }
        catch (...)
        {
            Locked_ = true;
            Failed_ = true;
        }
    }

    ConnectionJournal::~ConnectionJournal()
    {
        try
        {
            std::scoped_lock Lock(Mutex_);
            Finish("ok", Clock::now());
            Stopping_ = true;
        }
        catch (...)
        {
            std::scoped_lock Lock(Mutex_);
            Stopping_ = true;
        }
        Wake_.notify_one();
    }

    auto ConnectionJournal::Observe(SessionInfo& Info, ConnectionSample Sample) noexcept -> void
    {
        try
        {
            std::scoped_lock Lock(Mutex_);
            if (Info.Phase == Phase::Disconnected || Info.Hosting ||
                (Info.Tool != SessionTool::Desktop && Info.Tool != SessionTool::Files))
            {
                Finish(Sample.Status, Sample.Now);
                return;
            }
            if (Active_ && (Active_->Clicked != Sample.Clicked || Active_->Row.Device != Sample.Device))
                Finish("ok", Sample.Now);
            if (!Active_)
            {
                auto& New = Active_.emplace();
                New.Clicked = Sample.Clicked;
                New.SaveAt = New.RateAt = New.Last = New.LastFrame = Sample.Now;
                New.Row.Files = Info.Tool == SessionTool::Files;
                New.Row.Device = Sample.Device;
                New.Row.Started = std::chrono::duration_cast<std::chrono::seconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count();
                New.Keep = Info.Origin != ConnectionOrigin::Assistance && Sample.Device != Digest{};
            }
            auto& Active = *Active_;
            Active.Update(Info, Sample);
            if (Active.Keep && Sample.Now - Active.SaveAt >= 60s)
            {
                Active.SaveAt = Sample.Now;
                QueueSave();
            }
        }
        catch (...)
        {
            Failed_ = true;
        }
    }

    auto ConnectionJournal::Finish(std::string_view Status, Clock::time_point Now) -> void
    {
        if (!Active_) return;
        if (!Active_->Keep)
        {
            Active_.reset();
            return;
        }
        if (Active_->Streaming && Now > Active_->Last)
        {
            const auto Remaining = std::chrono::duration_cast<std::chrono::milliseconds>(Now - Active_->Last);
            (Active_->Totals.Lan ? Active_->Row.LanMs : Active_->Row.OtherMs) += Remaining.count();
        }
        auto Fault = ErrorCategory(Status);
        if (Fault == ConnectionEvent::Stall && !Active_->Stalled) ++Active_->Row.Stalls;
        if (!Active_->Row.Connected && Fault == ConnectionEvent::None && Status != "ok") Fault = ConnectionEvent::Other;
        Active_->Issue(Fault);
        if (Completed_.size() >= Capacity) Completed_.pop_back();
        Completed_.push_front(Active_->Row);
        Active_.reset();
        QueueSave();
    }

    auto ConnectionJournal::Read(std::optional<Digest> Device) const -> ConnectionHistory
    {
        std::scoped_lock Lock(Mutex_);
        ConnectionHistory Answer;
        Answer.StorageError = Failed_;
        if (Active_ && Active_->Keep && (!Device || *Device == Active_->Row.Device))
        {
            Answer.Rows.push_back(Active_->Row);
            Answer.Rows.back().Live = true;
        }
        for (const auto& Row : Completed_)
        {
            if (!Device || *Device == Row.Device) Answer.Rows.push_back(Row);
        }
        return Answer;
    }

    auto ConnectionJournal::QueueSave() -> void
    {
        if (Path_.empty() || Locked_) return;
        if (!Writer_.joinable()) Writer_ = std::jthread([this] { SaveLoop(); });
        Dirty_ = true;
        Wake_.notify_one();
    }

    auto ConnectionJournal::SaveLoop() -> void
    {
        while (true)
        {
            try
            {
                std::unique_lock Guard(Mutex_);
                Wake_.wait(Guard, [this] { return Dirty_ || Stopping_; });
                if (!Dirty_ && Stopping_) return;
                Dirty_ = false;
                auto Rows = Completed_;
                if (Active_ && Active_->Keep)
                {
                    if (Rows.size() >= Capacity) Rows.pop_back();
                    Rows.push_front(Active_->Row);
                }
                Guard.unlock();
                SaveUserSettings(Path_, Encode(Rows));
                Failed_ = false;
            }
            catch (...)
            {
                Failed_ = true;
            }
        }
    }
}
