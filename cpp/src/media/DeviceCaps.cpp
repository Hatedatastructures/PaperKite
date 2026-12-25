#include <media/DeviceCaps.hpp>
#include <media/Endpoint.hpp>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dxgi.h>
#include <wrl/client.h>
#endif

#include <gst/gst.h>
#include <openssl/sha.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <regex>
#include <sstream>
#include <string>
#include <utility>

namespace lr::media
{
    namespace
    {
        [[nodiscard]] auto JsonEscape(std::string_view Text) -> std::string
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

        [[nodiscard]] auto ReadJsonStringField(const std::string& Json, const std::string& Key)
            -> std::optional<std::string>
        {
            const std::string Needle = "\"" + Key + "\":\"";
            const auto Pos = Json.find(Needle);
            if (Pos == std::string::npos)
            {
                return std::nullopt;
            }
            std::string Out;
            for (std::size_t I = Pos + Needle.size(); I < Json.size(); ++I)
            {
                const char Ch = Json[I];
                if (Ch == '\\' && I + 1 < Json.size())
                {
                    const char Next = Json[++I];
                    Out.push_back(Next == 'n' ? '\n' : Next == 'r' ? '\r' : Next);
                    continue;
                }
                if (Ch == '"')
                {
                    return Out;
                }
                Out.push_back(Ch);
            }
            return std::nullopt;
        }

        [[nodiscard]] auto ReadJsonUintField(const std::string& Json, const std::string& Key)
            -> std::optional<std::uint64_t>
        {
            const std::string Needle = "\"" + Key + "\":";
            const auto Pos = Json.find(Needle);
            if (Pos == std::string::npos)
            {
                return std::nullopt;
            }
            std::size_t Cur = Pos + Needle.size();
            while (Cur < Json.size() && (Json[Cur] == ' ' || Json[Cur] == '\t'))
            {
                ++Cur;
            }
            if (Cur >= Json.size() || Json[Cur] < '0' || Json[Cur] > '9')
            {
                return std::nullopt;
            }
            std::uint64_t Value = 0;
            while (Cur < Json.size() && Json[Cur] >= '0' && Json[Cur] <= '9')
            {
                Value = Value * 10 + static_cast<std::uint64_t>(Json[Cur] - '0');
                ++Cur;
            }
            return Value;
        }

        [[nodiscard]] auto CurrentUtcIso() -> std::string
        {
            const auto Now = std::chrono::system_clock::now();
            const std::time_t Time = std::chrono::system_clock::to_time_t(Now);
            std::tm Utc{};
#ifdef _WIN32
            gmtime_s(&Utc, &Time);
#else
            gmtime_r(&Time, &Utc);
#endif
            char Buf[32]{};
            std::snprintf(Buf, sizeof(Buf), "%04d-%02d-%02dT%02d:%02d:%02dZ",
                Utc.tm_year + 1900, Utc.tm_mon + 1, Utc.tm_mday,
                Utc.tm_hour, Utc.tm_min, Utc.tm_sec);
            return Buf;
        }

        [[nodiscard]] auto CurrentGstVersion() -> std::string
        {
            guint Major = 0, Minor = 0, Micro = 0, Nano = 0;
            gst_version(&Major, &Minor, &Micro, &Nano);
            return std::to_string(Major) + "." + std::to_string(Minor) + "." + std::to_string(Micro);
        }

        [[nodiscard]] auto FactoryPresent(const char* Name) noexcept -> bool
        {
            auto* Factory = gst_element_factory_find(Name);
            if (!Factory)
            {
                return false;
            }
            gst_object_unref(Factory);
            return true;
        }

#ifdef _WIN32
        [[nodiscard]] auto WideToUtf8(const wchar_t* Text) -> std::string
        {
            if (!Text || !*Text)
            {
                return {};
            }
            const int Bytes = WideCharToMultiByte(CP_UTF8, 0, Text, -1, nullptr, 0, nullptr, nullptr);
            if (Bytes <= 1)
            {
                return {};
            }
            std::string Out(static_cast<std::size_t>(Bytes - 1), '\0');
            WideCharToMultiByte(CP_UTF8, 0, Text, -1, Out.data(), Bytes - 1, nullptr, nullptr);
            return Out;
        }

        [[nodiscard]] auto EnumerateAdapters() -> std::vector<GpuAdapterCap>
        {
            std::vector<GpuAdapterCap> Out;
            Microsoft::WRL::ComPtr<IDXGIFactory1> Factory;
            if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1),
                    reinterpret_cast<void**>(Factory.GetAddressOf()))))
            {
                return Out;
            }
            for (UINT Index = 0;; ++Index)
            {
                Microsoft::WRL::ComPtr<IDXGIAdapter1> Adapter;
                if (FAILED(Factory->EnumAdapters1(Index, Adapter.GetAddressOf())) || !Adapter)
                {
                    break;
                }
                DXGI_ADAPTER_DESC1 Desc{};
                if (FAILED(Adapter->GetDesc1(&Desc)) ||
                    (Desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0)
                {
                    continue;
                }
                GpuAdapterCap Cap{};
                Cap.Name = WideToUtf8(Desc.Description);
                Cap.VendorId = Desc.VendorId;
                Cap.DeviceId = Desc.DeviceId;
                Cap.SubSysId = Desc.SubSysId;
                Cap.Revision = Desc.Revision;
                Cap.DedicatedVideoMemoryBytes = static_cast<std::uint64_t>(Desc.DedicatedVideoMemory);
                LARGE_INTEGER DriverVer{};
                if (SUCCEEDED(Adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &DriverVer)))
                {
                    const auto Raw = static_cast<std::uint64_t>(DriverVer.QuadPart);
                    char VerBuf[64]{};
                    std::snprintf(VerBuf, sizeof(VerBuf), "%u.%u.%u.%u",
                        static_cast<unsigned>((Raw >> 48) & 0xFFFFu),
                        static_cast<unsigned>((Raw >> 32) & 0xFFFFu),
                        static_cast<unsigned>((Raw >> 16) & 0xFFFFu),
                        static_cast<unsigned>(Raw & 0xFFFFu));
                    Cap.DriverVersion = VerBuf;
                }
                Out.push_back(std::move(Cap));
            }
            return Out;
        }
#endif
    } // namespace

    auto ComputeGpuFingerprint(const std::vector<GpuAdapterCap>& Adapters)
        -> std::string
    {
        std::ostringstream Stream;
        for (const auto& A : Adapters)
        {
            Stream << std::hex << A.VendorId << ':' << A.DeviceId << ':' << A.SubSysId << ':'
                   << A.Revision << ':' << A.DriverVersion << ':' << A.Name << ';';
        }
        const auto Data = Stream.str();
        unsigned char Digest[SHA256_DIGEST_LENGTH]{};
        SHA256(reinterpret_cast<const unsigned char*>(Data.data()), Data.size(), Digest);
        std::ostringstream Hex;
        for (const unsigned char B : Digest)
        {
            Hex << std::hex << std::setw(2) << std::setfill('0') << static_cast<unsigned>(B);
        }
        return Hex.str();
    }

    auto ProbeLocalDeviceCaps()
        -> DeviceCapsReport
    {
        Initialize({});
        DeviceCapsReport Report{};
        Report.SchemaVersion = 1;
        Report.GstreamerVersion = CurrentGstVersion();
        Report.ProbedAtUtc = CurrentUtcIso();
#ifdef _WIN32
        Report.Adapters = EnumerateAdapters();
#endif
        Report.GpuFingerprint = ComputeGpuFingerprint(Report.Adapters);

        struct ProbeSpec
        {
            const char* Codec;
            const char* Role;
            const char* Factory;
            const char* BitDepth;
            const char* Chroma;
            unsigned MaxW;
            unsigned MaxH;
        };
        constexpr ProbeSpec Specs[] = {
            {"h264", "encode", "nvd3d11h264enc", "8", "420", 4096, 4096},
            {"h264", "encode", "amfh264enc", "8", "420", 4096, 4096},
            {"h264", "encode", "qsvh264enc", "8", "420", 4096, 4096},
            {"h264", "encode", "mfh264enc", "8", "420", 4096, 2160},
            {"h264", "encode", "openh264enc", "8", "420", 1920, 1080},
            {"h265", "encode", "nvd3d11h265enc", "10", "444", 8192, 4320},
            {"h265", "encode", "amfh265enc", "10", "420", 7680, 4320},
            {"h265", "encode", "qsvh265enc", "10", "420", 7680, 4320},
            {"av1", "encode", "nvd3d11av1enc", "10", "420", 7680, 4320},
            {"av1", "encode", "amfav1enc", "10", "420", 7680, 4320},
            {"av1", "encode", "qsvav1enc", "10", "420", 7680, 4320},
            {"h264", "decode", "d3d11h264dec", "8", "420", 4096, 4096},
            {"h264", "decode", "openh264dec", "8", "420", 1920, 1080},
            {"h265", "decode", "d3d11h265dec", "10", "420", 8192, 4320},
            {"h265", "decode", "nvh265dec", "10", "444", 8192, 4320},
            {"av1", "decode", "d3d11av1dec", "10", "420", 7680, 4320},
        };
        for (const auto& S : Specs)
        {
            const bool Present = FactoryPresent(S.Factory);
            if (Present)
            {
                Report.Codecs.push_back(
                    {S.Codec, S.Role, S.Factory, S.BitDepth, S.Chroma, S.MaxW, S.MaxH, true});
            }
        }
        return Report;
    }

    auto SerializeDeviceCapsJson(const DeviceCapsReport& Report)
        -> std::string
    {
        std::ostringstream Out;
        Out << "{\n";
        Out << "  \"schemaVersion\":" << Report.SchemaVersion << ",\n";
        Out << "  \"gpuFingerprint\":\"" << JsonEscape(Report.GpuFingerprint) << "\",\n";
        Out << "  \"gstreamerVersion\":\"" << JsonEscape(Report.GstreamerVersion) << "\",\n";
        Out << "  \"probedAtUtc\":\"" << JsonEscape(Report.ProbedAtUtc) << "\",\n";
        Out << "  \"adapters\":[\n";
        for (std::size_t I = 0; I < Report.Adapters.size(); ++I)
        {
            const auto& A = Report.Adapters[I];
            Out << "    {\"name\":\"" << JsonEscape(A.Name) << "\",\"vendorId\":" << A.VendorId
                << ",\"deviceId\":" << A.DeviceId << ",\"subSysId\":" << A.SubSysId
                << ",\"revision\":" << A.Revision << ",\"vramBytes\":" << A.DedicatedVideoMemoryBytes
                << ",\"driverVersion\":\"" << JsonEscape(A.DriverVersion) << "\"}"
                << (I + 1 < Report.Adapters.size() ? "," : "") << "\n";
        }
        Out << "  ],\n";
        Out << "  \"codecs\":[\n";
        for (std::size_t I = 0; I < Report.Codecs.size(); ++I)
        {
            const auto& C = Report.Codecs[I];
            Out << "    {\"codec\":\"" << JsonEscape(C.Codec) << "\",\"role\":\"" << JsonEscape(C.Role)
                << "\",\"factory\":\"" << JsonEscape(C.Factory) << "\",\"bitDepth\":\""
                << JsonEscape(C.BitDepth) << "\",\"chroma\":\"" << JsonEscape(C.Chroma)
                << "\",\"maxWidth\":" << C.MaxWidth << ",\"maxHeight\":" << C.MaxHeight
                << ",\"available\":" << (C.Available ? "true" : "false") << "}"
                << (I + 1 < Report.Codecs.size() ? "," : "") << "\n";
        }
        Out << "  ]\n";
        Out << "}\n";
        return Out.str();
    }

    auto ParseDeviceCapsJson(const std::string& Json)
        -> std::optional<DeviceCapsReport>
    {
        const auto Schema = ReadJsonUintField(Json, "schemaVersion");
        const auto Fingerprint = ReadJsonStringField(Json, "gpuFingerprint");
        const auto GstVer = ReadJsonStringField(Json, "gstreamerVersion");
        const auto ProbedAt = ReadJsonStringField(Json, "probedAtUtc");
        if (!Schema || !Fingerprint || !GstVer || !ProbedAt)
        {
            return std::nullopt;
        }
        DeviceCapsReport Out{};
        Out.SchemaVersion = static_cast<unsigned>(*Schema);
        Out.GpuFingerprint = *Fingerprint;
        Out.GstreamerVersion = *GstVer;
        Out.ProbedAtUtc = *ProbedAt;
        // 轻量解析 adapters 与 codecs 对象数组
        const auto ParseArrayObjects = [&](const std::string& Key) -> std::vector<std::string>
        {
            std::vector<std::string> Items;
            const auto Start = Json.find("\"" + Key + "\":[");
            if (Start == std::string::npos)
            {
                return Items;
            }
            const auto End = Json.find(']', Start);
            if (End == std::string::npos)
            {
                return Items;
            }
            std::size_t Cur = Start;
            while (Cur < End)
            {
                const auto Open = Json.find('{', Cur);
                if (Open == std::string::npos || Open >= End)
                {
                    break;
                }
                const auto Close = Json.find('}', Open);
                if (Close == std::string::npos || Close >= End)
                {
                    break;
                }
                Items.push_back(Json.substr(Open, Close - Open + 1));
                Cur = Close + 1;
            }
            return Items;
        };
        for (const auto& Obj : ParseArrayObjects("adapters"))
        {
            GpuAdapterCap A{};
            A.Name = ReadJsonStringField(Obj, "name").value_or("");
            A.VendorId = static_cast<std::uint32_t>(ReadJsonUintField(Obj, "vendorId").value_or(0));
            A.DeviceId = static_cast<std::uint32_t>(ReadJsonUintField(Obj, "deviceId").value_or(0));
            A.SubSysId = static_cast<std::uint32_t>(ReadJsonUintField(Obj, "subSysId").value_or(0));
            A.Revision = static_cast<std::uint32_t>(ReadJsonUintField(Obj, "revision").value_or(0));
            A.DedicatedVideoMemoryBytes = ReadJsonUintField(Obj, "vramBytes").value_or(0);
            A.DriverVersion = ReadJsonStringField(Obj, "driverVersion").value_or("");
            Out.Adapters.push_back(std::move(A));
        }
        for (const auto& Obj : ParseArrayObjects("codecs"))
        {
            CodecBackendCap C{};
            C.Codec = ReadJsonStringField(Obj, "codec").value_or("");
            C.Role = ReadJsonStringField(Obj, "role").value_or("");
            C.Factory = ReadJsonStringField(Obj, "factory").value_or("");
            C.BitDepth = ReadJsonStringField(Obj, "bitDepth").value_or("8");
            C.Chroma = ReadJsonStringField(Obj, "chroma").value_or("420");
            C.MaxWidth = static_cast<unsigned>(ReadJsonUintField(Obj, "maxWidth").value_or(0));
            C.MaxHeight = static_cast<unsigned>(ReadJsonUintField(Obj, "maxHeight").value_or(0));
            C.Available = Obj.find("\"available\":true") != std::string::npos;
            Out.Codecs.push_back(std::move(C));
        }
        return Out;
    }

    auto LoadOrProbeDeviceCaps(const std::filesystem::path& CachePath)
        -> DeviceCapsReport
    {
        Initialize({});
        const auto ExpectedGst = CurrentGstVersion();
#ifdef _WIN32
        const auto CurrentAdapters = EnumerateAdapters();
        const auto ExpectedFp = ComputeGpuFingerprint(CurrentAdapters);
#else
        const std::string ExpectedFp = ComputeGpuFingerprint({});
#endif
        if (std::filesystem::is_regular_file(CachePath))
        {
            std::ifstream In(CachePath);
            std::ostringstream Buf;
            Buf << In.rdbuf();
            if (auto Cached = ParseDeviceCapsJson(Buf.str());
                Cached && Cached->SchemaVersion == 1 &&
                Cached->GpuFingerprint == ExpectedFp &&
                Cached->GstreamerVersion == ExpectedGst)
            {
                return *Cached;
            }
        }
        auto Fresh = ProbeLocalDeviceCaps();
        if (CachePath.has_parent_path())
        {
            std::error_code Ec;
            std::filesystem::create_directories(CachePath.parent_path(), Ec);
        }
        std::ofstream Out(CachePath, std::ios::binary | std::ios::trunc);
        if (Out)
        {
            Out << SerializeDeviceCapsJson(Fresh);
        }
        return Fresh;
    }

    auto NextFallbackStep(std::string_view CurrentCodec, bool Current444,
        bool CurrentSoftware) noexcept
        -> std::string
    {
        if (Current444)
        {
            return std::string(CurrentCodec) + ":420:hw";
        }
        if (CurrentCodec == "av1")
        {
            return "hevc:420:hw";
        }
        if (CurrentCodec == "hevc")
        {
            return "h264:420:hw";
        }
        if (!CurrentSoftware)
        {
            return "h264:420:sw";
        }
        return "none";
    }

} // namespace lr::media
