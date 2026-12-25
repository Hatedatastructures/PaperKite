#include <platform/windows/Updater.hpp>

#include <windows.h>
#include <winhttp.h>
#include <openssl/sha.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>

namespace lr::windows
{
    namespace
    {
        struct ParsedSemVer
        {
            unsigned Major = 0;
            unsigned Minor = 0;
            unsigned Patch = 0;
            unsigned Build = 0;
            bool Valid = false;
        };

        [[nodiscard]] auto ParseSemVer(std::string_view Raw) noexcept -> ParsedSemVer
        {
            ParsedSemVer V{};
            if (!Raw.empty() && (Raw.front() == 'v' || Raw.front() == 'V'))
            {
                Raw.remove_prefix(1);
            }
            const auto Plus = Raw.find('+');
            std::string_view Main = Plus == std::string_view::npos ? Raw : Raw.substr(0, Plus);
            std::string_view BuildPart = Plus == std::string_view::npos ? std::string_view{} : Raw.substr(Plus + 1);
            const auto Dot1 = Main.find('.');
            if (Dot1 == std::string_view::npos)
            {
                return V;
            }
            const auto Dot2 = Main.find('.', Dot1 + 1);
            if (Dot2 == std::string_view::npos)
            {
                return V;
            }
            const auto ParsePart = [](std::string_view Part, unsigned& Out) noexcept -> bool
            {
                if (Part.empty())
                {
                    return false;
                }
                const auto [Ptr, Ec] = std::from_chars(Part.data(), Part.data() + Part.size(), Out);
                return Ec == std::errc{} && Ptr == Part.data() + Part.size();
            };
            if (!ParsePart(Main.substr(0, Dot1), V.Major) ||
                !ParsePart(Main.substr(Dot1 + 1, Dot2 - Dot1 - 1), V.Minor) ||
                !ParsePart(Main.substr(Dot2 + 1), V.Patch))
            {
                return V;
            }
            if (!BuildPart.empty() && !ParsePart(BuildPart, V.Build))
            {
                return V;
            }
            V.Valid = true;
            return V;
        }

        [[nodiscard]] auto IsValidSha256Hex(std::string_view Hex) noexcept -> bool
        {
            if (Hex.size() != 64)
            {
                return false;
            }
            return std::ranges::all_of(Hex,
                [](unsigned char Ch) { return std::isxdigit(Ch) != 0; });
        }

        [[nodiscard]] auto JsonEscape(std::string_view Text) -> std::string
        {
            std::string Out;
            for (const unsigned char Ch : Text)
            {
                if (Ch == '"') Out += "\\\"";
                else if (Ch == '\\') Out += "\\\\";
                else if (Ch == '\n') Out += "\\n";
                else if (Ch == '\r') Out += "\\r";
                else if (Ch >= 0x20) Out.push_back(static_cast<char>(Ch));
            }
            return Out;
        }

        [[nodiscard]] auto JsonReadStr(std::string_view Json, std::string_view Key)
            -> std::optional<std::string>
        {
            const std::string Needle = "\"" + std::string(Key) + "\":\"";
            const auto Pos = Json.find(Needle);
            if (Pos == std::string_view::npos)
            {
                return std::nullopt;
            }
            std::string Out;
            for (std::size_t I = Pos + Needle.size(); I < Json.size(); ++I)
            {
                if (Json[I] == '\\' && I + 1 < Json.size())
                {
                    const char Next = Json[++I];
                    Out.push_back(Next == 'n' ? '\n' : Next == 'r' ? '\r' : Next);
                    continue;
                }
                if (Json[I] == '"')
                {
                    return Out;
                }
                Out.push_back(Json[I]);
            }
            return std::nullopt;
        }

        [[nodiscard]] auto PhaseName(UpdatePhase Phase) noexcept -> const char*
        {
            switch (Phase)
            {
            case UpdatePhase::Staged:
                return "staged";
            case UpdatePhase::Applied:
                return "applied";
            case UpdatePhase::RolledBack:
                return "rolled_back";
            default:
                return "idle";
            }
        }

        [[nodiscard]] auto ParsePhase(std::string_view Name) noexcept -> UpdatePhase
        {
            if (Name == "staged") return UpdatePhase::Staged;
            if (Name == "applied") return UpdatePhase::Applied;
            if (Name == "rolled_back") return UpdatePhase::RolledBack;
            return UpdatePhase::Idle;
        }
    } // namespace

    auto CompareSemanticVersion(std::string_view A, std::string_view B) noexcept
        -> int
    {
        const auto Va = ParseSemVer(A);
        const auto Vb = ParseSemVer(B);
        if (!Va.Valid || !Vb.Valid)
        {
            return A < B ? -1 : (A > B ? 1 : 0);
        }
        const std::array<unsigned, 4> PartsA{Va.Major, Va.Minor, Va.Patch, Va.Build};
        const std::array<unsigned, 4> PartsB{Vb.Major, Vb.Minor, Vb.Patch, Vb.Build};
        for (std::size_t I = 0; I < PartsA.size(); ++I)
        {
            if (PartsA[I] < PartsB[I]) return -1;
            if (PartsA[I] > PartsB[I]) return 1;
        }
        return 0;
    }

    auto ParseUpdateManifestJson(std::string_view Json)
        -> std::optional<UpdateManifest>
    {
        const auto Version = JsonReadStr(Json, "version");
        const auto Url = JsonReadStr(Json, "downloadUrl");
        const auto Sha = JsonReadStr(Json, "sha256");
        if (!Version || !Url || !Sha)
        {
            return std::nullopt;
        }
        if (!ParseSemVer(*Version).Valid || !Url->starts_with("https://") || !IsValidSha256Hex(*Sha))
        {
            return std::nullopt;
        }
        UpdateManifest Out{};
        Out.Version = *Version;
        Out.DownloadUrl = *Url;
        Out.Sha256 = *Sha;
        Out.ReleaseNotes = JsonReadStr(Json, "releaseNotes").value_or("");
        return Out;
    }

    auto VerifyFileSha256(const std::filesystem::path& FilePath, std::string_view ExpectedHex)
        -> bool
    {
        if (!IsValidSha256Hex(ExpectedHex))
        {
            return false;
        }
        std::ifstream In(FilePath, std::ios::binary);
        if (!In)
        {
            return false;
        }
        SHA256_CTX Ctx{};
        SHA256_Init(&Ctx);
        char Buffer[65536];
        while (In)
        {
            In.read(Buffer, sizeof(Buffer));
            const auto Got = In.gcount();
            if (Got > 0)
            {
                SHA256_Update(&Ctx, Buffer, static_cast<std::size_t>(Got));
            }
        }
        unsigned char Digest[SHA256_DIGEST_LENGTH]{};
        SHA256_Final(Digest, &Ctx);
        std::ostringstream Actual;
        for (const unsigned char B : Digest)
        {
            Actual << std::hex << std::setw(2) << std::setfill('0') << static_cast<unsigned>(B);
        }
        const auto ActualStr = Actual.str();
        return std::equal(ActualStr.begin(), ActualStr.end(), ExpectedHex.begin(), ExpectedHex.end(),
            [](char L, char R)
            { return std::tolower(static_cast<unsigned char>(L)) ==
                     std::tolower(static_cast<unsigned char>(R)); });
    }

    auto SaveUpdateState(const std::filesystem::path& StatePath, const UpdateStateRecord& Record)
        -> bool
    {
        if (StatePath.has_parent_path())
        {
            std::error_code Ec;
            std::filesystem::create_directories(StatePath.parent_path(), Ec);
        }
        std::ofstream Out(StatePath, std::ios::binary | std::ios::trunc);
        if (!Out)
        {
            return false;
        }
        Out << "{\n"
            << "  \"status\":\"" << PhaseName(Record.Phase) << "\",\n"
            << "  \"previousVersion\":\"" << JsonEscape(Record.PreviousVersion) << "\",\n"
            << "  \"targetVersion\":\"" << JsonEscape(Record.TargetVersion) << "\",\n"
            << "  \"backupPath\":\"" << JsonEscape(Record.BackupPath) << "\",\n"
            << "  \"stagePath\":\"" << JsonEscape(Record.StagePath) << "\",\n"
            << "  \"lastError\":\"" << JsonEscape(Record.LastError) << "\"\n"
            << "}\n";
        return static_cast<bool>(Out);
    }

    auto LoadUpdateState(const std::filesystem::path& StatePath)
        -> UpdateStateRecord
    {
        UpdateStateRecord Record{};
        if (!std::filesystem::is_regular_file(StatePath))
        {
            return Record;
        }
        std::ifstream In(StatePath);
        std::ostringstream Buf;
        Buf << In.rdbuf();
        const std::string Json = Buf.str();
        Record.Phase = ParsePhase(JsonReadStr(Json, "status").value_or("idle"));
        Record.PreviousVersion = JsonReadStr(Json, "previousVersion").value_or("");
        Record.TargetVersion = JsonReadStr(Json, "targetVersion").value_or("");
        Record.BackupPath = JsonReadStr(Json, "backupPath").value_or("");
        Record.StagePath = JsonReadStr(Json, "stagePath").value_or("");
        Record.LastError = JsonReadStr(Json, "lastError").value_or("");
        return Record;
    }

    auto FetchUpdateManifestHttps(std::string_view ManifestUrl, std::string& OutError)
        -> std::optional<UpdateManifest>
    {
        OutError.clear();
        if (!ManifestUrl.starts_with("https://"))
        {
            OutError = "更新清单仅允许 HTTPS 协议。";
            return std::nullopt;
        }
        std::wstring WideUrl(ManifestUrl.begin(), ManifestUrl.end());
        URL_COMPONENTS Parts{};
        Parts.dwStructSize = sizeof(Parts);
        std::array<wchar_t, 256> Host{};
        std::array<wchar_t, 1024> Path{};
        Parts.lpszHostName = Host.data();
        Parts.dwHostNameLength = static_cast<DWORD>(Host.size());
        Parts.lpszUrlPath = Path.data();
        Parts.dwUrlPathLength = static_cast<DWORD>(Path.size());
        if (!WinHttpCrackUrl(WideUrl.c_str(), 0, 0, &Parts) || Parts.nScheme != INTERNET_SCHEME_HTTPS)
        {
            OutError = "无法解析 HTTPS 更新清单地址。";
            return std::nullopt;
        }
        HINTERNET Session = WinHttpOpen(L"PaperKite-Updater/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!Session)
        {
            OutError = "WinHTTP 初始化失败。";
            return std::nullopt;
        }
        WinHttpSetTimeouts(Session, 5000, 5000, 8000, 8000);
        HINTERNET Connect = WinHttpConnect(Session, Host.data(), Parts.nPort, 0);
        HINTERNET Request = Connect
            ? WinHttpOpenRequest(Connect, L"GET", Path.data(), nullptr, WINHTTP_NO_REFERER,
                  WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
            : nullptr;
        std::string Body;
        bool Ok = false;
        if (Request && WinHttpSendRequest(Request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                           WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(Request, nullptr))
        {
            DWORD Status = 0;
            DWORD StatusSize = sizeof(Status);
            if (WinHttpQueryHeaders(Request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                    WINHTTP_HEADER_NAME_BY_INDEX, &Status, &StatusSize, WINHTTP_NO_HEADER_INDEX) &&
                Status == 200)
            {
                DWORD Available = 0;
                while (WinHttpQueryDataAvailable(Request, &Available) && Available > 0)
                {
                    if (Body.size() + Available > 256u * 1024u)
                    {
                        break;
                    }
                    const auto Old = Body.size();
                    Body.resize(Old + Available);
                    DWORD Read = 0;
                    if (!WinHttpReadData(Request, Body.data() + Old, Available, &Read))
                    {
                        break;
                    }
                    Body.resize(Old + Read);
                }
                Ok = !Body.empty();
            }
        }
        if (Request) WinHttpCloseHandle(Request);
        if (Connect) WinHttpCloseHandle(Connect);
        WinHttpCloseHandle(Session);
        if (!Ok)
        {
            OutError = "HTTPS 拉取更新清单失败。";
            return std::nullopt;
        }
        auto Parsed = ParseUpdateManifestJson(Body);
        if (!Parsed)
        {
            OutError = "更新清单格式无效或缺少有效 SHA-256。";
        }
        return Parsed;
    }

} // namespace lr::windows
