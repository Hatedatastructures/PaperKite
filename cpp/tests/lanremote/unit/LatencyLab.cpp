#include <media/LatencyLab.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace
{
    using namespace lr::media;

    auto Check(bool Ok, const char* Label) -> void
    {
        if (!Ok)
        {
            throw std::runtime_error(Label);
        }
    }
} // namespace

int main()
try
{
    // Disabled recorder drops samples with zero state mutation
    auto Disabled = std::make_unique<LatencyRecorder>(false);
    Disabled->Record(LatencyStage::T0InputArrival, 1);
    Check(Disabled->TotalWritten() == 0 && Disabled->Snapshot().empty(),
        "disabled latency recorder must not record samples");

    // Enabled recorder pairs stages accurately and computes P50/P95/P99
    auto Recorder = std::make_unique<LatencyRecorder>(true);
    const auto Freq = QueryLatencyFrequency();
    const auto TicksPerMs = Freq / 1000;
    for (std::uint64_t I = 1; I <= 100; ++I)
    {
        const std::int64_t Base = static_cast<std::int64_t>(I) * 100 * TicksPerMs;
        Recorder->RecordAt(LatencyStage::T0InputArrival, I, Base, static_cast<std::uint32_t>(I));
        Recorder->RecordAt(LatencyStage::T1InputDispatch, I, Base + TicksPerMs / 2, static_cast<std::uint32_t>(I));
        Recorder->RecordAt(LatencyStage::T2HostCallback, I, Base + 2 * TicksPerMs, static_cast<std::uint32_t>(I));
        Recorder->RecordAt(LatencyStage::T9Present, I, Base + static_cast<std::int64_t>(I <= 95 ? 10 : 30) * TicksPerMs,
            static_cast<std::uint32_t>(I));
    }
    const auto Summaries = Recorder->SummarizeStages();
    bool FoundInputHost = false;
    bool FoundInputPresent = false;
    for (const auto& S : Summaries)
    {
        if (S.Name == "input_to_host")
        {
            FoundInputHost = true;
            Check(S.MatchedCount == 100 && std::abs(S.P50Ms - 1.5) < 0.05 && S.WithinBudget,
                "input_to_host stage summary mismatch");
        }
        else if (S.Name == "input_to_present")
        {
            FoundInputPresent = true;
            Check(S.MatchedCount == 100 && std::abs(S.P50Ms - 10.0) < 0.1 &&
                    std::abs(S.P95Ms - 10.0) < 0.1 && S.P99Ms >= 29.0 && S.WithinBudget,
                "input_to_present percentile summary mismatch");
        }
    }
    Check(FoundInputHost && FoundInputPresent, "expected stage summaries missing");

    // CSV export verification
    const auto TempCsv = std::filesystem::temp_directory_path() / "paperkite-latency-lab-test.csv";
    Check(Recorder->ExportCsv(TempCsv), "CSV export failed");
    {
        std::ifstream In(TempCsv);
        std::string Header;
        std::getline(In, Header);
        Check(Header == "trace_id,stage,stage_name,qpc_tick,qpc_freq,frame_id,extra",
            "CSV header mismatch");
        std::size_t Rows = 0;
        std::string Line;
        while (std::getline(In, Line))
        {
            if (!Line.empty())
            {
                ++Rows;
            }
        }
        Check(Rows == 400, "CSV row count mismatch");
    }
    std::error_code Ec;
    std::filesystem::remove(TempCsv, Ec);

    // Ring buffer wrap-around safety
    auto Ring = std::make_unique<LatencyRecorder>(true);
    for (std::uint64_t I = 0; I < LatencyRecorder::Capacity + 250; ++I)
    {
        Ring->RecordAt(LatencyStage::T3CaptureFrame, I + 1, static_cast<std::int64_t>(I + 1));
    }
    const auto Wrapped = Ring->Snapshot();
    Check(Wrapped.size() == LatencyRecorder::Capacity &&
            Wrapped.front().TraceId == 251 &&
            Wrapped.back().TraceId == LatencyRecorder::Capacity + 250,
        "ring buffer wrap-around lost newest samples");

    std::cout << "LatencyLab unit tests passed\n";
    return 0;
}
catch (const std::exception& Failure)
{
    std::cerr << Failure.what() << '\n';
    return 1;
}
