#include <media/CodecQuirks.hpp>
#include <media/DeviceCaps.hpp>
#include <media/Endpoint.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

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
    // 1) GPU fingerprint determinism & change detection
    const std::vector<GpuAdapterCap> A1{
        {"NVIDIA GeForce RTX 5070 Ti", 0x10DE, 0x2C05, 0, 1, 16000000000ull, "32.0.16.2147"}};
    auto A2 = A1;
    A2[0].DriverVersion = "32.0.16.9999";
    const auto Fp1 = ComputeGpuFingerprint(A1);
    const auto Fp1Repeat = ComputeGpuFingerprint(A1);
    const auto Fp2 = ComputeGpuFingerprint(A2);
    Check(Fp1 == Fp1Repeat && Fp1.size() == 64 && Fp1 != Fp2,
        "GPU fingerprint must be deterministic and change on driver update");

    // 2) JSON serialize/parse round-trip
    DeviceCapsReport Sample{};
    Sample.SchemaVersion = 1;
    Sample.GpuFingerprint = Fp1;
    Sample.GstreamerVersion = "1.28.9";
    Sample.ProbedAtUtc = "2026-12-25T00:00:00Z";
    Sample.Adapters = A1;
    Sample.Codecs.push_back({"h265", "encode", "nvd3d11h265enc", "10", "444", 8192, 4320, true});
    const auto Json = SerializeDeviceCapsJson(Sample);
    const auto Parsed = ParseDeviceCapsJson(Json);
    Check(Parsed && Parsed->GpuFingerprint == Fp1 && Parsed->Adapters.size() == 1 &&
            Parsed->Codecs.size() == 1 && Parsed->Codecs[0].Factory == "nvd3d11h265enc" &&
            Parsed->Codecs[0].Available,
        "device_caps.json round-trip mismatch");

    // 3) Codec quirks matching
    const auto Rules = DefaultCodecQuirks();
    const auto LegacyNv = EvaluateCodecQuirks(
        {"NVIDIA GeForce GTX 970", "host", "windows", ""}, Rules);
    Check(LegacyNv.DisableHevc && LegacyNv.Disable444 && LegacyNv.MaxFps == 60 &&
            !LegacyNv.Reasons.empty(),
        "GTX 970 quirk rule did not fire");

    const auto ModernNv = EvaluateCodecQuirks(
        {"NVIDIA GeForce RTX 5070 Ti", "host", "windows", ""}, Rules);
    Check(!ModernNv.DisableHevc && !ModernNv.DisableAv1 && !ModernNv.Disable444,
        "RTX 5070 Ti must not hit legacy GPU quirk rules");

    const auto IntelUhd = EvaluateCodecQuirks(
        {"Intel(R) UHD Graphics 770", "host", "windows", ""}, Rules);
    Check(IntelUhd.DisableAv1 && IntelUhd.Disable444,
        "Intel UHD 770 quirk rule did not fire");

    const auto Tb371 = EvaluateCodecQuirks(
        {"", "controller", "android", "Lenovo TB371FC"}, Rules);
    Check(Tb371.DisableAv1 && Tb371.MaxWidth == 2560 && Tb371.MaxFps == 120,
        "TB371FC android cap rule did not fire");

    // 4) Load quirks JSON from disk
    const auto TempPath = std::filesystem::temp_directory_path() / "paperkite-quirks-test.json";
    {
        std::ofstream Out(TempPath);
        Out << R"({"schemaVersion":1,"rules":[{"ruleId":"test-r1","gpuRegex":"MockGpu","role":"any","platform":"windows","disableCodec":"av1","disable444":true,"reason":"test reason"}]})";
    }
    const auto Loaded = LoadCodecQuirks(TempPath);
    std::error_code Ec;
    std::filesystem::remove(TempPath, Ec);
    const auto MockHit = EvaluateCodecQuirks({"MockGpu 9000", "host", "windows", ""}, Loaded);
    Check(MockHit.DisableAv1 && MockHit.Disable444 && MockHit.MatchedRuleIds.size() == 1 &&
            MockHit.MatchedRuleIds[0] == "test-r1",
        "disk codec_quirks.json loading failed");

    // 5) Fallback chain ordering
    Check(NextFallbackStep("av1", false, false) == "hevc:420:hw" &&
            NextFallbackStep("hevc", true, false) == "hevc:420:hw" &&
            NextFallbackStep("hevc", false, false) == "h264:420:hw" &&
            NextFallbackStep("h264", false, false) == "h264:420:sw" &&
            NextFallbackStep("h264", false, true) == "none",
        "codec fallback chain order mismatch");

#ifdef _WIN32
    // 6) ActiveCodecQuirkReasons runs cleanly without crashing on real host GPU
    const auto HostReasons = ActiveCodecQuirkReasons("host");
    const auto CtrlReasons = ActiveCodecQuirkReasons("controller");
    (void)HostReasons;
    (void)CtrlReasons;
#endif

    std::cout << "DeviceCaps, CodecQuirks and fallback chain tests passed\n";
    return 0;
}
catch (const std::exception& Failure)
{
    std::cerr << Failure.what() << '\n';
    return 1;
}
