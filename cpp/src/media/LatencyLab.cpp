#include <media/LatencyLab.hpp>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <map>
#include <string>
#include <utility>

namespace lr::media
{
    namespace
    {
        [[nodiscard]] auto ReadEnvEnabled() noexcept -> bool
        {
#ifdef _WIN32
            char Value[16]{};
            const DWORD Len = GetEnvironmentVariableA("LR_LATENCY_LAB", Value, sizeof(Value));
            return Len > 0 && Value[0] == '1';
#else
            const char* Value = std::getenv("LR_LATENCY_LAB");
            return Value != nullptr && Value[0] == '1';
#endif
        }

        [[nodiscard]] auto Percentile(std::vector<double>& Sorted, double Fraction) noexcept -> double
        {
            if (Sorted.empty())
            {
                return 0.0;
            }
            const auto Index = static_cast<std::size_t>(
                std::ceil(Fraction * static_cast<double>(Sorted.size())));
            const std::size_t Clamped = std::clamp<std::size_t>(Index, 1, Sorted.size()) - 1;
            return Sorted[Clamped];
        }

        struct StageBudgetSpec
        {
            const char* Name;
            LatencyStage From;
            LatencyStage To;
            double BudgetMs;
        };

        constexpr std::array<StageBudgetSpec, 8> BudgetSpecs{{
            {"input_dispatch", LatencyStage::T0InputArrival, LatencyStage::T1InputDispatch, 1.0},
            {"input_to_host", LatencyStage::T1InputDispatch, LatencyStage::T2HostCallback, 5.0},
            {"capture", LatencyStage::T3CaptureFrame, LatencyStage::T4EncodeIn, 8.0},
            {"encode", LatencyStage::T4EncodeIn, LatencyStage::T5EncodeOut, 6.0},
            {"network", LatencyStage::T6PacketSend, LatencyStage::T7PacketRecv, 10.0},
            {"decode", LatencyStage::T7PacketRecv, LatencyStage::T8DecodeOut, 8.0},
            {"present", LatencyStage::T8DecodeOut, LatencyStage::T9Present, 8.0},
            {"input_to_present", LatencyStage::T0InputArrival, LatencyStage::T9Present, 20.0},
        }};
    } // namespace

    auto QueryLatencyTick() noexcept
        -> std::int64_t
    {
#ifdef _WIN32
        LARGE_INTEGER Value{};
        QueryPerformanceCounter(&Value);
        return Value.QuadPart;
#else
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count();
#endif
    }

    auto QueryLatencyFrequency() noexcept
        -> std::int64_t
    {
#ifdef _WIN32
        static const std::int64_t Freq = []() noexcept -> std::int64_t
        {
            LARGE_INTEGER Value{};
            QueryPerformanceFrequency(&Value);
            return Value.QuadPart > 0 ? Value.QuadPart : 10000000;
        }();
        return Freq;
#else
        return 1000000000;
#endif
    }

    LatencyRecorder::LatencyRecorder(bool InitiallyEnabled) noexcept
        : Enabled_(InitiallyEnabled)
    {
    }

    auto LatencyRecorder::SetEnabled(bool Enabled) noexcept
        -> void
    {
        Enabled_.store(Enabled, std::memory_order_release);
    }

    auto LatencyRecorder::Reset() noexcept
        -> void
    {
        WriteCursor_.store(0, std::memory_order_release);
        TraceSequence_.store(0, std::memory_order_release);
        for (std::size_t I = 0; I < Capacity; ++I)
        {
            TraceIds_[I].store(0, std::memory_order_relaxed);
            Ticks_[I].store(0, std::memory_order_relaxed);
            FrameIds_[I].store(0, std::memory_order_relaxed);
            Extras_[I].store(0, std::memory_order_relaxed);
            Stages_[I].store(0, std::memory_order_relaxed);
        }
    }

    auto LatencyRecorder::RecordAt(LatencyStage Stage, std::uint64_t TraceId, std::int64_t QpcTick,
        std::uint32_t FrameId, std::uint32_t Extra) noexcept
        -> void
    {
        if (!Enabled_.load(std::memory_order_relaxed))
        {
            return;
        }
        const auto Slot = WriteCursor_.fetch_add(1, std::memory_order_acq_rel) % Capacity;
        TraceIds_[Slot].store(TraceId, std::memory_order_relaxed);
        Ticks_[Slot].store(QpcTick, std::memory_order_relaxed);
        FrameIds_[Slot].store(FrameId, std::memory_order_relaxed);
        Extras_[Slot].store(Extra, std::memory_order_relaxed);
        Stages_[Slot].store(static_cast<std::uint8_t>(Stage), std::memory_order_release);
    }

    auto LatencyRecorder::Snapshot() const
        -> std::vector<LatencySample>
    {
        const auto Total = WriteCursor_.load(std::memory_order_acquire);
        const std::size_t Count = static_cast<std::size_t>(std::min<std::uint64_t>(Total, Capacity));
        const std::uint64_t Start = Total > Capacity ? (Total - Capacity) : 0;
        std::vector<LatencySample> Out;
        Out.reserve(Count);
        for (std::size_t I = 0; I < Count; ++I)
        {
            const auto Slot = static_cast<std::size_t>((Start + I) % Capacity);
            const auto StageByte = Stages_[Slot].load(std::memory_order_acquire);
            const auto Tick = Ticks_[Slot].load(std::memory_order_relaxed);
            if (Tick == 0 && TraceIds_[Slot].load(std::memory_order_relaxed) == 0)
            {
                continue;
            }
            Out.push_back({
                TraceIds_[Slot].load(std::memory_order_relaxed),
                Tick,
                FrameIds_[Slot].load(std::memory_order_relaxed),
                Extras_[Slot].load(std::memory_order_relaxed),
                static_cast<LatencyStage>(std::min<std::uint8_t>(
                    StageByte, static_cast<std::uint8_t>(LatencyStage::T10ExternalVisible))),
            });
        }
        return Out;
    }

    auto LatencyRecorder::ExportCsv(const std::filesystem::path& Path) const
        -> bool
    {
        if (Path.has_parent_path())
        {
            std::error_code Ec;
            std::filesystem::create_directories(Path.parent_path(), Ec);
        }
        std::ofstream Out(Path, std::ios::binary | std::ios::trunc);
        if (!Out)
        {
            return false;
        }
        const auto Freq = QueryLatencyFrequency();
        const auto Samples = Snapshot();
        Out << "trace_id,stage,stage_name,qpc_tick,qpc_freq,frame_id,extra\n";
        for (const auto& Sample : Samples)
        {
            Out << Sample.TraceId << ','
                << static_cast<unsigned>(Sample.Stage) << ','
                << LatencyStageName(Sample.Stage) << ','
                << Sample.QpcTick << ','
                << Freq << ','
                << Sample.FrameId << ','
                << Sample.Extra << '\n';
        }
        return static_cast<bool>(Out);
    }

    auto LatencyRecorder::SummarizeStages() const
        -> std::vector<LatencyStageSummary>
    {
        const auto Samples = Snapshot();
        const double Freq = static_cast<double>(QueryLatencyFrequency());
        std::array<std::map<std::uint64_t, std::int64_t>,
            static_cast<std::size_t>(LatencyStage::Count)>
            ByStage;
        for (const auto& Sample : Samples)
        {
            if (Sample.TraceId == 0)
            {
                continue;
            }
            const auto Index = static_cast<std::size_t>(Sample.Stage);
            if (Index < ByStage.size())
            {
                ByStage[Index].try_emplace(Sample.TraceId, Sample.QpcTick);
            }
        }
        std::vector<LatencyStageSummary> Results;
        Results.reserve(BudgetSpecs.size());
        for (const auto& Spec : BudgetSpecs)
        {
            const auto& FromMap = ByStage[static_cast<std::size_t>(Spec.From)];
            const auto& ToMap = ByStage[static_cast<std::size_t>(Spec.To)];
            std::vector<double> Deltas;
            Deltas.reserve(std::min(FromMap.size(), ToMap.size()));
            for (const auto& [TraceId, StartTick] : FromMap)
            {
                const auto It = ToMap.find(TraceId);
                if (It == ToMap.end() || It->second < StartTick)
                {
                    continue;
                }
                Deltas.push_back(static_cast<double>(It->second - StartTick) * 1000.0 / Freq);
            }
            std::sort(Deltas.begin(), Deltas.end());
            LatencyStageSummary Summary{};
            Summary.Name = Spec.Name;
            Summary.From = Spec.From;
            Summary.To = Spec.To;
            Summary.MatchedCount = Deltas.size();
            Summary.P50Ms = Percentile(Deltas, 0.50);
            Summary.P95Ms = Percentile(Deltas, 0.95);
            Summary.P99Ms = Percentile(Deltas, 0.99);
            Summary.MaxMs = Deltas.empty() ? 0.0 : Deltas.back();
            Summary.BudgetMs = Spec.BudgetMs;
            Summary.WithinBudget = Deltas.empty() || Summary.P95Ms <= Spec.BudgetMs;
            Results.push_back(std::move(Summary));
        }
        return Results;
    }

    auto FlushLatencyLabCsvFromEnv() noexcept
        -> bool
    {
        try
        {
            std::filesystem::path Target;
#ifdef _WIN32
            wchar_t Buffer[1024]{};
            const DWORD Len = GetEnvironmentVariableW(L"LR_LATENCY_LAB_CSV", Buffer,
                static_cast<DWORD>(std::size(Buffer)));
            if (Len == 0 || Len >= std::size(Buffer))
            {
                return false;
            }
            Target = Buffer;
#else
            const char* Value = std::getenv("LR_LATENCY_LAB_CSV");
            if (!Value || !*Value)
            {
                return false;
            }
            Target = Value;
#endif
            auto& Lab = LatencyLab();
            if (Lab.TotalWritten() == 0)
            {
                return false;
            }
            return Lab.ExportCsv(Target);
        }
        catch (...)
        {
            return false;
        }
    }

    auto LatencyLab() noexcept
        -> LatencyRecorder&
    {
        static LatencyRecorder Instance = []() -> LatencyRecorder
        {
            const bool Enabled = ReadEnvEnabled();
            if (Enabled)
            {
                std::atexit([]() noexcept { (void)FlushLatencyLabCsvFromEnv(); });
            }
            return LatencyRecorder(Enabled);
        }();
        return Instance;
    }

} // namespace lr::media
