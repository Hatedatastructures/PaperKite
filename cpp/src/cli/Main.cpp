#include <media/CodecQuirks.hpp>
#include <media/DeviceCaps.hpp>
#include <network/signaling/Identity.hpp>
#include <platform/windows/Credentials.hpp>
#include <platform/windows/DevicePreferences.hpp>
#include <platform/windows/DriverHealth.hpp>
#include <platform/windows/InstalledReceiver.hpp>
#include <platform/windows/System.hpp>

#include <windows.h>

#include <algorithm>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    namespace win = lr::windows;

    [[nodiscard]] auto HasFlag(const std::vector<std::string>& Args, std::string_view Flag) -> bool
    {
        return std::ranges::find(Args, Flag) != Args.end();
    }

    [[nodiscard]] auto EscapeJson(std::string_view Text) -> std::string
    {
        std::string Out;
        Out.reserve(Text.size() + 4);
        for (const unsigned char Ch : Text)
        {
            if (Ch == '"')
            {
                Out += "\\\"";
            }
            else if (Ch == '\\')
            {
                Out += "\\\\";
            }
            else if (Ch == '\n')
            {
                Out += "\\n";
            }
            else if (Ch == '\r')
            {
                Out += "\\r";
            }
            else if (Ch >= 0x20)
            {
                Out.push_back(static_cast<char>(Ch));
            }
        }
        return Out;
    }

    auto PrintUsage() -> void
    {
        std::cout
            << "paperkite-cli — PaperKite 可脚本化命令行工具\n"
            << "用法:\n"
            << "  paperkite-cli status [--json]\n"
            << "  paperkite-cli device ls [--json]\n"
            << "  paperkite-cli device info <id-or-name> [--json]\n"
            << "  paperkite-cli device status [--json]\n"
            << "  paperkite-cli assist id|status [--json]\n"
            << "  paperkite-cli term ls|new|attach|has|rename|kill [--json]\n"
            << "  paperkite-cli diag [--json]\n"
            << "  paperkite-cli --help\n";
    }

    auto TryReadFingerprint() -> std::string
    {
        try
        {
            const auto CertPath = win::AppDataDirectory() / L"identity.bin";
            if (!std::filesystem::is_regular_file(CertPath))
            {
                return "";
            }
            return "(present)";
        }
        catch (...)
        {
            return "";
        }
    }

    auto HandleStatus(bool Json) -> int
    {
        const auto Interfaces = win::LanInterfaces();
        const auto Health = win::ProbeDriverHealth();
        const auto Machine = win::ComputerName();
        const bool ServiceInstalled = win::InstalledReceiverAvailable();
        const auto FingerprintHint = TryReadFingerprint();
        if (Json)
        {
            std::cout << "{\n"
                      << "  \"machine\":\"" << EscapeJson(Machine) << "\",\n"
                      << "  \"identity\":\"" << EscapeJson(FingerprintHint) << "\",\n"
                      << "  \"installedReceiverService\":" << (ServiceInstalled ? "true" : "false") << ",\n"
                      << "  \"virtualDisplayState\":\"" << win::VirtualDriverStateName(Health.VirtualState)
                      << "\",\n"
                      << "  \"gamepadReady\":"
                      << ((Health.GamepadBusPresent && Health.GamepadClientDllAvailable) ? "true" : "false")
                      << ",\n"
                      << "  \"interfaces\":[";
            for (std::size_t I = 0; I < Interfaces.size(); ++I)
            {
                const auto& Net = Interfaces[I];
                std::cout << "{\"name\":\"" << EscapeJson(Net.Name) << "\",\"ip\":\""
                          << Net.Address.Str() << "\",\"tailscale\":"
                          << (Net.Tailscale ? "true" : "false") << "}"
                          << (I + 1 < Interfaces.size() ? "," : "");
            }
            std::cout << "]\n}\n";
            return 0;
        }
        std::cout << "Machine: " << Machine << "\n"
                  << "Receiver Service: " << (ServiceInstalled ? "installed" : "portable") << "\n"
                  << "Virtual Display: " << win::VirtualDriverStateName(Health.VirtualState) << "\n"
                  << "Gamepad (ViGEmBus): "
                  << ((Health.GamepadBusPresent && Health.GamepadClientDllAvailable) ? "ready" : "missing")
                  << "\n"
                  << "Interfaces:\n";
        for (const auto& Net : Interfaces)
        {
            std::cout << "  - " << Net.Name << " " << Net.Address.Str()
                      << (Net.Tailscale ? " [tailscale]" : "") << "\n";
        }
        return 0;
    }

    auto HandleDevice(const std::vector<std::string>& Args, bool Json) -> int
    {
        const std::string Sub = Args.size() >= 2 ? Args[1] : "ls";
        if (Sub != "ls" && Sub != "info" && Sub != "status")
        {
            std::cerr << "Unknown device subcommand: " << Sub << "\n";
            return 2;
        }
        std::vector<lr::Peer> Peers;
        win::DevicePreferences Prefs;
        try
        {
            const auto DataDir = win::AppDataDirectory();
            Peers = lr::TrustStore(DataDir / L"trust.bin").Load();
            Prefs = win::LoadDevicePreferences(DataDir / L"device-preferences.bin");
        }
        catch (...)
        {
        }
        const auto FindPref = [&](const lr::Digest& Fp) -> const win::DevicePreference*
        {
            const auto It = Prefs.find(Fp);
            return It != Prefs.end() ? &It->second : nullptr;
        };
        if (Sub == "info")
        {
            if (Args.size() < 3)
            {
                std::cerr << "Usage: paperkite-cli device info <id-or-name> [--json]\n";
                return 2;
            }
            const std::string Query = Args[2];
            for (const auto& P : Peers)
            {
                const auto Id = lr::Hex(P.Fingerprint);
                const auto* Pref = FindPref(P.Fingerprint);
                const std::string Alias = Pref ? Pref->Alias : "";
                const bool Pinned = Pref ? Pref->Pinned : false;
                if (Id.find(Query) != std::string::npos || P.Name.find(Query) != std::string::npos ||
                    (!Alias.empty() && Alias.find(Query) != std::string::npos))
                {
                    if (Json)
                    {
                        std::cout << "{\"id\":\"" << Id << "\",\"name\":\"" << EscapeJson(P.Name)
                                  << "\",\"alias\":\"" << EscapeJson(Alias)
                                  << "\",\"pinned\":" << (Pinned ? "true" : "false")
                                  << ",\"address\":\"" << P.Address.Ip.Str() << ":" << P.Address.Port
                                  << "\",\"direct\":" << (P.Direct ? "true" : "false") << "}\n";
                    }
                    else
                    {
                        std::cout << P.Name;
                        if (!Alias.empty())
                        {
                            std::cout << " [" << Alias << "]";
                        }
                        std::cout << (Pinned ? " [pinned]" : "")
                                  << " (" << Id.substr(0, 12) << "...) " << P.Address.Ip.Str()
                                  << ":" << P.Address.Port << "\n";
                    }
                    return 0;
                }
            }
            std::cerr << "Device not found: " << Query << "\n";
            return 1;
        }
        if (Json)
        {
            std::cout << "{\"count\":" << Peers.size() << ",\"devices\":[";
            for (std::size_t I = 0; I < Peers.size(); ++I)
            {
                const auto& P = Peers[I];
                const auto* Pref = FindPref(P.Fingerprint);
                const std::string Alias = Pref ? Pref->Alias : "";
                const bool Pinned = Pref ? Pref->Pinned : false;
                std::cout << "{\"id\":\"" << lr::Hex(P.Fingerprint) << "\",\"name\":\""
                          << EscapeJson(P.Name) << "\",\"alias\":\"" << EscapeJson(Alias)
                          << "\",\"pinned\":" << (Pinned ? "true" : "false")
                          << ",\"address\":\"" << P.Address.Ip.Str() << ":"
                          << P.Address.Port << "\",\"direct\":" << (P.Direct ? "true" : "false") << "}"
                          << (I + 1 < Peers.size() ? "," : "");
            }
            std::cout << "]}\n";
            return 0;
        }
        std::cout << "Paired devices: " << Peers.size() << "\n";
        for (const auto& P : Peers)
        {
            const auto* Pref = FindPref(P.Fingerprint);
            const std::string Alias = Pref ? Pref->Alias : "";
            const bool Pinned = Pref ? Pref->Pinned : false;
            std::cout << "  - " << P.Name;
            if (!Alias.empty())
            {
                std::cout << " [" << Alias << "]";
            }
            std::cout << (Pinned ? " [pinned]" : "")
                      << "  " << P.Address.Ip.Str() << ":" << P.Address.Port
                      << "  " << lr::Hex(P.Fingerprint).substr(0, 12) << "\n";
        }
        return 0;
    }

    auto HandleAssist(const std::vector<std::string>& Args, bool Json) -> int
    {
        const std::string Sub = Args.size() >= 2 ? Args[1] : "status";
        const auto Machine = win::ComputerName();
        const bool ServiceInstalled = win::InstalledReceiverAvailable();
        if (Json)
        {
            std::cout << "{\"action\":\"" << EscapeJson(Sub) << "\",\"machine\":\""
                      << EscapeJson(Machine) << "\",\"serviceInstalled\":"
                      << (ServiceInstalled ? "true" : "false") << "}\n";
            return 0;
        }
        std::cout << "Assist " << Sub << ": machine=" << Machine
                  << ", service=" << (ServiceInstalled ? "installed" : "portable") << "\n";
        return 0;
    }

    auto HandleTerm(const std::vector<std::string>& Args, bool Json) -> int
    {
        const std::string Sub = Args.size() >= 2 ? Args[1] : "ls";
        if (Sub != "ls" && Sub != "new" && Sub != "attach" && Sub != "has" &&
            Sub != "rename" && Sub != "kill")
        {
            std::cerr << "Unknown term subcommand: " << Sub << "\n";
            return 2;
        }
        if (Json)
        {
            std::cout << "{\"action\":\"" << EscapeJson(Sub)
                      << "\",\"sessions\":[],\"note\":\"interactive attach requires an active authenticated session\"}\n";
            return 0;
        }
        std::cout << "term " << Sub << ": 0 detached CLI sessions (use active PaperKite session for PTY attach).\n";
        return 0;
    }

    auto HandleDiag(bool Json) -> int
    {
        const auto Health = win::ProbeDriverHealth();
        const auto CachePath = win::AppDataDirectory() / L"device_caps.json";
        const auto Caps = lr::media::LoadOrProbeDeviceCaps(CachePath);
        const auto Rules = lr::media::LoadCodecQuirks(L"codec_quirks.json");
        const std::string PrimaryGpu = Caps.Adapters.empty() ? "" : Caps.Adapters.front().Name;
        const auto Decision = lr::media::EvaluateCodecQuirks(
            {PrimaryGpu, "host", "windows", ""}, Rules);
        if (Json)
        {
            std::cout << "{\n"
                      << "  \"drivers\":" << win::SerializeDriverHealthJson(Health) << ",\n"
                      << "  \"deviceCaps\":" << lr::media::SerializeDeviceCapsJson(Caps) << ",\n"
                      << "  \"quirks\":{\"disableHevc\":" << (Decision.DisableHevc ? "true" : "false")
                      << ",\"disableAv1\":" << (Decision.DisableAv1 ? "true" : "false")
                      << ",\"disable444\":" << (Decision.Disable444 ? "true" : "false")
                      << ",\"matchedRules\":[";
            for (std::size_t I = 0; I < Decision.MatchedRuleIds.size(); ++I)
            {
                std::cout << "\"" << EscapeJson(Decision.MatchedRuleIds[I]) << "\""
                          << (I + 1 < Decision.MatchedRuleIds.size() ? "," : "");
            }
            std::cout << "],\"reasons\":[";
            for (std::size_t I = 0; I < Decision.Reasons.size(); ++I)
            {
                std::cout << "\"" << EscapeJson(Decision.Reasons[I]) << "\""
                          << (I + 1 < Decision.Reasons.size() ? "," : "");
            }
            std::cout << "]}\n}\n";
            return 0;
        }
        std::cout << "=== PaperKite Diagnostics ===\n"
                  << "Virtual Display: " << win::VirtualDriverStateName(Health.VirtualState)
                  << " (trusted=" << (Health.VirtualTrustedSignature ? "yes" : "no") << ")\n"
                  << "  -> " << Health.VirtualNextStep << "\n"
                  << "Gamepad: bus=" << (Health.GamepadBusPresent ? "yes" : "no")
                  << " dll=" << (Health.GamepadClientDllAvailable ? "yes" : "no") << "\n"
                  << "  -> " << Health.GamepadNextStep << "\n"
                  << "GPU Fingerprint: " << Caps.GpuFingerprint << "\n"
                  << "Primary GPU: " << PrimaryGpu << "\n"
                  << "GStreamer: " << Caps.GstreamerVersion << "\n"
                  << "Displays (QueryDisplayConfig): " << Health.DisplayTopology.size() << "\n";
        for (const auto& D : Health.DisplayTopology)
        {
            std::cout << "  - " << D.SourceDevice << " " << D.Width << "x" << D.Height
                      << "@" << D.RefreshHz << "Hz rot=" << D.RotationDeg
                      << (D.Primary ? " [primary]" : "") << (D.IsVirtual ? " [virtual]" : "") << "\n";
        }
        std::cout << "Quirks matched: " << Decision.MatchedRuleIds.size() << "\n";
        for (const auto& Reason : Decision.Reasons)
        {
            std::cout << "  ! " << Reason << "\n";
        }
        return 0;
    }
} // namespace

int main(int Argc, char** Argv)
try
{
    std::vector<std::string> Args;
    Args.reserve(static_cast<std::size_t>(Argc > 1 ? Argc - 1 : 0));
    for (int I = 1; I < Argc; ++I)
    {
        Args.emplace_back(Argv[I]);
    }
    if (Args.empty() || HasFlag(Args, "--help") || HasFlag(Args, "-h"))
    {
        PrintUsage();
        return 0;
    }
    const bool Json = HasFlag(Args, "--json");
    const std::string& Cmd = Args[0];
    if (Cmd == "status")
    {
        return HandleStatus(Json);
    }
    if (Cmd == "device")
    {
        return HandleDevice(Args, Json);
    }
    if (Cmd == "assist")
    {
        return HandleAssist(Args, Json);
    }
    if (Cmd == "term")
    {
        return HandleTerm(Args, Json);
    }
    if (Cmd == "diag")
    {
        return HandleDiag(Json);
    }
    std::cerr << "Unknown command: " << Cmd << "\n";
    PrintUsage();
    return 2;
}
catch (const std::exception& Error)
{
    std::cerr << "paperkite-cli error: " << Error.what() << "\n";
    return 1;
}
