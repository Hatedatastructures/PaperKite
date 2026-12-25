#include <platform/windows/Updater.hpp>

#include <openssl/sha.h>

#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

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

    auto ComputeSha256(const std::string& Data) -> std::string
    {
        unsigned char Digest[SHA256_DIGEST_LENGTH]{};
        SHA256(reinterpret_cast<const unsigned char*>(Data.data()), Data.size(), Digest);
        std::ostringstream Out;
        for (const auto B : Digest)
        {
            Out << std::hex << std::setw(2) << std::setfill('0') << static_cast<unsigned>(B);
        }
        return Out.str();
    }
} // namespace

int main()
try
{
    // 1) SemVer comparison including +build metadata
    Check(CompareSemanticVersion("0.6.65", "0.6.66") < 0, "minor/patch compare failed");
    Check(CompareSemanticVersion("0.6.65+7", "0.6.65+8") < 0, "build compare failed");
    Check(CompareSemanticVersion("v0.6.65+7", "0.6.65+7") == 0, "v-prefix equality failed");
    Check(CompareSemanticVersion("0.7.0", "0.6.99") > 0, "major/minor jump failed");

    // 2) Manifest validation enforces HTTPS + 64-hex SHA-256
    const std::string Payload = "PaperKite synthetic update payload v0.6.66";
    const auto GoodHash = ComputeSha256(Payload);
    const std::string GoodJson =
        "{\"version\":\"0.6.66+8\",\"downloadUrl\":\"https://example.com/pk.msi\",\"sha256\":\"" +
        GoodHash + "\",\"releaseNotes\":\"fix\"}";
    const auto Parsed = ParseUpdateManifestJson(GoodJson);
    Check(Parsed && Parsed->Version == "0.6.66+8" && Parsed->Sha256 == GoodHash,
        "valid HTTPS manifest rejected");

    const std::string HttpJson =
        "{\"version\":\"0.6.66\",\"downloadUrl\":\"http://example.com/pk.msi\",\"sha256\":\"" +
        GoodHash + "\"}";
    Check(!ParseUpdateManifestJson(HttpJson).has_value(), "insecure HTTP manifest must be rejected");
    Check(!ParseUpdateManifestJson("{\"version\":\"0.6.66\",\"downloadUrl\":\"https://x/a\",\"sha256\":\"deadbeef\"}")
               .has_value(),
        "short SHA-256 must be rejected");

    // 3) SHA-256 file verification & tamper detection
    const auto TempDir = std::filesystem::temp_directory_path() / "paperkite-updater-test";
    std::error_code Ec;
    std::filesystem::remove_all(TempDir, Ec);
    std::filesystem::create_directories(TempDir);
    const auto Pkg = TempDir / "pkg.bin";
    {
        std::ofstream Out(Pkg, std::ios::binary | std::ios::trunc);
        Out.write(Payload.data(), static_cast<std::streamsize>(Payload.size()));
    }
    Check(VerifyFileSha256(Pkg, GoodHash), "valid SHA-256 verification failed");
    auto BadHash = GoodHash;
    BadHash[0] = (BadHash[0] == '0') ? '1' : '0';
    Check(!VerifyFileSha256(Pkg, BadHash), "tampered SHA-256 was accepted");

    // 4) Rollback state machine persistence
    const auto StateFile = TempDir / "update_state.json";
    UpdateStateRecord Rec{};
    Rec.Phase = UpdatePhase::RolledBack;
    Rec.PreviousVersion = "0.6.65+7";
    Rec.TargetVersion = "0.6.66+8";
    Rec.BackupPath = "C:/backup/0.6.65";
    Rec.LastError = "checksum mismatch";
    Check(SaveUpdateState(StateFile, Rec), "failed saving update state");
    const auto Loaded = LoadUpdateState(StateFile);
    Check(Loaded.Phase == UpdatePhase::RolledBack &&
            Loaded.PreviousVersion == "0.6.65+7" &&
            Loaded.TargetVersion == "0.6.66+8" &&
            Loaded.LastError == "checksum mismatch",
        "update state round-trip mismatch");

    std::filesystem::remove_all(TempDir, Ec);
    std::cout << "Updater unit tests passed\n";
    return 0;
}
catch (const std::exception& Failure)
{
    std::cerr << Failure.what() << '\n';
    return 1;
}
