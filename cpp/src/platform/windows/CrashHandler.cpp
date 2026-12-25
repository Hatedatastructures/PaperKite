#include <platform/windows/CrashHandler.hpp>

#include <windows.h>
#include <dbghelp.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <mutex>
#include <regex>
#include <string>
#include <utility>
#include <vector>

namespace lr::windows
{
    namespace
    {
        std::mutex CrashMutex;
        std::filesystem::path GlobalCrashDir;
        std::string GlobalAppVersion = "0.0.0";

        [[nodiscard]] auto TimestampTag() -> std::string
        {
            const auto Now = std::chrono::system_clock::now();
            const std::time_t T = std::chrono::system_clock::to_time_t(Now);
            std::tm Utc{};
            gmtime_s(&Utc, &T);
            char Buf[32]{};
            std::snprintf(Buf, sizeof(Buf), "%04d%02d%02d-%02d%02d%02d",
                Utc.tm_year + 1900, Utc.tm_mon + 1, Utc.tm_mday,
                Utc.tm_hour, Utc.tm_min, Utc.tm_sec);
            return Buf;
        }

        LONG WINAPI OnUnhandledException(EXCEPTION_POINTERS* Info)
        {
            std::scoped_lock Guard(CrashMutex);
            if (!GlobalCrashDir.empty())
            {
                std::error_code Ec;
                std::filesystem::create_directories(GlobalCrashDir, Ec);
                const auto Stamp = TimestampTag();
                const auto DumpPath = GlobalCrashDir / ("crash-" + Stamp + ".dmp");
                const auto MetaPath = GlobalCrashDir / ("crash-" + Stamp + ".json");
                HANDLE File = CreateFileW(DumpPath.c_str(), GENERIC_WRITE, 0, nullptr,
                    CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (File != INVALID_HANDLE_VALUE)
                {
                    MINIDUMP_EXCEPTION_INFORMATION Mei{};
                    Mei.ThreadId = GetCurrentThreadId();
                    Mei.ExceptionPointers = Info;
                    Mei.ClientPointers = FALSE;
                    (void)MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), File,
                        static_cast<MINIDUMP_TYPE>(
                            MiniDumpWithIndirectlyReferencedMemory | MiniDumpScanMemory),
                        Info ? &Mei : nullptr, nullptr, nullptr);
                    CloseHandle(File);
                }
                std::ofstream Meta(MetaPath, std::ios::binary | std::ios::trunc);
                if (Meta)
                {
                    const unsigned long Code = (Info && Info->ExceptionRecord)
                        ? Info->ExceptionRecord->ExceptionCode
                        : 0ul;
                    Meta << "{\n"
                         << "  \"version\":\"" << GlobalAppVersion << "\",\n"
                         << "  \"timestamp\":\"" << Stamp << "\",\n"
                         << "  \"exceptionCode\":\"0x" << std::hex << Code << std::dec << "\"\n"
                         << "}\n";
                }
                (void)PruneOldCrashDumps(GlobalCrashDir, 5u);
            }
            return EXCEPTION_CONTINUE_SEARCH;
        }
    } // namespace

    auto InstallCrashHandler(const std::filesystem::path& CrashDir, std::string AppVersion)
        -> void
    {
        std::scoped_lock Guard(CrashMutex);
        GlobalCrashDir = CrashDir;
        GlobalAppVersion = std::move(AppVersion);
        std::error_code Ec;
        std::filesystem::create_directories(GlobalCrashDir, Ec);
        (void)PruneOldCrashDumps(GlobalCrashDir, 5u);
        (void)SetUnhandledExceptionFilter(OnUnhandledException);
    }

    auto PruneOldCrashDumps(const std::filesystem::path& CrashDir, std::size_t MaxKeep)
        -> std::size_t
    {
        std::error_code Ec;
        if (!std::filesystem::is_directory(CrashDir, Ec))
        {
            return 0;
        }
        struct Entry
        {
            std::filesystem::path Path;
            std::filesystem::file_time_type Mtime;
        };
        std::vector<Entry> Dumps;
        for (const auto& Item : std::filesystem::directory_iterator(CrashDir, Ec))
        {
            if (Ec)
            {
                break;
            }
            if (Item.is_regular_file(Ec) && Item.path().extension() == ".dmp")
            {
                Dumps.push_back({Item.path(), Item.last_write_time(Ec)});
            }
        }
        std::sort(Dumps.begin(), Dumps.end(),
            [](const Entry& A, const Entry& B) { return A.Mtime > B.Mtime; });
        std::size_t Removed = 0;
        for (std::size_t I = MaxKeep; I < Dumps.size(); ++I)
        {
            std::filesystem::remove(Dumps[I].Path, Ec);
            auto Meta = Dumps[I].Path;
            Meta.replace_extension(".json");
            std::filesystem::remove(Meta, Ec);
            ++Removed;
        }
        return Removed;
    }

    auto RedactSensitiveText(std::string_view Raw)
        -> std::string
    {
        std::string Out(Raw);
        try
        {
            // 移除 PEM 私钥块
            Out = std::regex_replace(Out,
                std::regex("-----BEGIN [A-Z0-9 ]*PRIVATE KEY-----[\\s\\S]*?-----END [A-Z0-9 ]*PRIVATE KEY-----"),
                "[REDACTED_PRIVATE_KEY]");
            // 脱敏 LR1 / LRH1 / LRH2 配对码与邀请码
            Out = std::regex_replace(Out,
                std::regex("(LR1|LRH1|LRH2):[^\\s\"']+"),
                "$1:[REDACTED]");
            // 脱敏 Bearer / token / password 字段
            Out = std::regex_replace(Out,
                std::regex("(Bearer\\s+)[A-Za-z0-9._\\-]+", std::regex_constants::icase),
                "$1[REDACTED]");
            Out = std::regex_replace(Out,
                std::regex("(\"(?:password|token|accessToken|secret|invitation)\"\\s*:\\s*\")[^\"]+(\")",
                    std::regex_constants::icase),
                "$1[REDACTED]$2");
        }
        catch (const std::regex_error&)
        {
        }
        return Out;
    }

    auto ExportDiagnosticsBundle(const std::filesystem::path& OutDir,
        std::string_view DriverJson, std::string_view CapsJson, std::string_view RecentLog)
        -> bool
    {
        std::error_code Ec;
        std::filesystem::create_directories(OutDir, Ec);
        if (Ec)
        {
            return false;
        }
        const auto WriteOne = [&](const char* Name, std::string_view Content) -> bool
        {
            std::ofstream Out(OutDir / Name, std::ios::binary | std::ios::trunc);
            if (!Out)
            {
                return false;
            }
            const auto Safe = RedactSensitiveText(Content);
            Out.write(Safe.data(), static_cast<std::streamsize>(Safe.size()));
            return static_cast<bool>(Out);
        };
        return WriteOne("driver_health.json", DriverJson) &&
            WriteOne("device_caps.json", CapsJson) &&
            WriteOne("recent_log_redacted.txt", RecentLog);
    }

} // namespace lr::windows
