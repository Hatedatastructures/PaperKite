#include <platform/windows/CrashHandler.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

namespace
{
    using namespace lr::windows;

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
    // 1) Redaction removes pairing codes, tokens, passwords and PEM blocks
    const std::string Raw =
        "pair=LR1:192.168.1.2:45862:abcdef0123456789 "
        "hub=LRH2:10.0.0.1:443:deadbeef:cafe "
        "Authorization: Bearer eyJhbGciOiJIUzI1NiJ9.payload.sig "
        "{\"password\":\"hunter2\",\"token\":\"tok123\"}\n"
        "-----BEGIN PRIVATE KEY-----\nMIIBVQIBADAN\n-----END PRIVATE KEY-----";
    const auto Safe = RedactSensitiveText(Raw);
    Check(Safe.find("abcdef0123456789") == std::string::npos, "LR1 pairing code leaked");
    Check(Safe.find("deadbeef") == std::string::npos, "LRH2 code leaked");
    Check(Safe.find("eyJhbGciOiJIUzI1NiJ9") == std::string::npos, "Bearer token leaked");
    Check(Safe.find("hunter2") == std::string::npos, "password leaked");
    Check(Safe.find("tok123") == std::string::npos, "token leaked");
    Check(Safe.find("MIIBVQIBADAN") == std::string::npos, "private key leaked");

    // 2) Dump rotation keeps at most 5 newest dumps
    const auto Root = std::filesystem::temp_directory_path() / "paperkite-crash-test";
    std::error_code Ec;
    std::filesystem::remove_all(Root, Ec);
    std::filesystem::create_directories(Root);
    for (int I = 0; I < 8; ++I)
    {
        const auto Dmp = Root / ("crash-" + std::to_string(I) + ".dmp");
        const auto Meta = Root / ("crash-" + std::to_string(I) + ".json");
        std::ofstream(Dmp) << "dmp";
        std::ofstream(Meta) << "{}";
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    const auto Removed = PruneOldCrashDumps(Root, 5u);
    Check(Removed == 3u, "expected 3 oldest dumps pruned");
    std::size_t Remaining = 0;
    for (const auto& Entry : std::filesystem::directory_iterator(Root))
    {
        if (Entry.path().extension() == ".dmp")
        {
            ++Remaining;
        }
    }
    Check(Remaining == 5u, "expected exactly 5 dumps retained");

    // 3) Diagnostics bundle export applies redaction
    const auto BundleDir = Root / "bundle";
    Check(ExportDiagnosticsBundle(BundleDir, "{\"state\":\"ready\"}", "{\"gpuFingerprint\":\"abc\"}", Raw),
        "diagnostics bundle export failed");
    std::ifstream LogIn(BundleDir / "recent_log_redacted.txt");
    const std::string LogText((std::istreambuf_iterator<char>(LogIn)), std::istreambuf_iterator<char>());
    Check(LogText.find("hunter2") == std::string::npos &&
            LogText.find("MIIBVQIBADAN") == std::string::npos,
        "exported bundle leaked secret");

    std::filesystem::remove_all(Root, Ec);
    std::cout << "CrashDiagnostics unit tests passed\n";
    return 0;
}
catch (const std::exception& Failure)
{
    std::cerr << Failure.what() << '\n';
    return 1;
}
