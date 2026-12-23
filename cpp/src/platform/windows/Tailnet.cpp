#include <platform/windows/Tailnet.hpp>

#include <boost/json.hpp>

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <map>
#include <memory>
#include <type_traits>
#include <utility>

namespace lr::windows
{
    namespace
    {
        constexpr std::size_t MaxInput = 3 * 1024 * 1024;
        constexpr std::size_t MaxNodes = 128;
        using Object = boost::json::object;

        auto Flag(const Object& Item, std::string_view Key)
            -> bool
        {
            const auto* Field = Item.if_contains(Key);
            return Field && Field->is_bool() && Field->as_bool();
        }

        auto Text(const Object& Item, std::string_view Key)
            -> std::string_view
        {
            const auto* Field = Item.if_contains(Key);
            if (!Field || !Field->is_string())
            {
                return {};
            }
            const auto& Value = Field->as_string();
            return {Value.data(), Value.size()};
        }

        auto NodeAddress(const Object& Node)
            -> std::optional<IPv4>
        {
            const auto* Addresses = Node.if_contains("TailscaleIPs");
            if (!Flag(Node, "Online") || !Addresses || !Addresses->is_array() ||
                Addresses->as_array().size() > 16 || Flag(Node, "Expired"))
            {
                return {};
            }
            std::optional<IPv4> Result;
            for (const auto& Item : Addresses->as_array())
            {
                if (!Item.is_string() || Item.as_string().size() > 15)
                {
                    continue;
                }
                const std::string_view Raw(Item.as_string().data(), Item.as_string().size());
                const auto Ip = IPv4::Parse(Raw);
                if (!Ip || Ip->Str() != Raw || (Ip->Value >> 22) != 0x191 ||
                    Ip->Value == 0x64400000 || Ip->Value == 0x64646464)
                {
                    continue;
                }
                if (Result && Result != Ip)
                {
                    return {};
                }
                Result = Ip;
            }
            return Result;
        }

        auto PathFor(const Object& Peer)
            -> std::string
        {
            if (!Flag(Peer, "Active"))
            {
                return "unknown";
            }
            if (!Text(Peer, "PeerRelay").empty())
            {
                return "peerRelay";
            }
            if (!Text(Peer, "CurAddr").empty())
            {
                return "direct";
            }
            // 空闲节点同样携带归属 DERP，只有活动连接且有明确中继信息时才显示中继。
            const auto* Address = Peer.if_contains("CurAddr");
            return Address && Address->is_string() && !Text(Peer, "Relay").empty() ? "relay" : "unknown";
        }

        using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;

        auto Program() -> std::filesystem::path
        {
#ifdef LR_TAILNET_FIXTURE
            // 仅测试目标重新编译本单元，子进程始终是测试自身。发布版无路径覆盖开关。
            std::array<wchar_t, 32768> Path{};
            const auto Size = GetModuleFileNameW(nullptr, Path.data(), static_cast<DWORD>(Path.size()));
            return Size && Size < Path.size() ? std::filesystem::path(Path.data()) : std::filesystem::path{};
#else
            PWSTR Folder = nullptr;
            if (FAILED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, KF_FLAG_DEFAULT_PATH, nullptr, &Folder)))
            {
                return {};
            }
            const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> Base(Folder, CoTaskMemFree);
            return std::filesystem::path(Folder) / L"Tailscale" / L"tailscale.exe";
#endif
        }

        auto OrdinaryUser() -> bool
        {
            HANDLE Raw{};
            if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &Raw))
            {
                return false;
            }
            const Handle Token(Raw, CloseHandle);
            TOKEN_ELEVATION Elevation{};
            DWORD Size{};
            alignas(TOKEN_MANDATORY_LABEL) std::array<BYTE, sizeof(TOKEN_MANDATORY_LABEL) + SECURITY_MAX_SID_SIZE> Label{};
            if (!GetTokenInformation(Token.get(), TokenElevation, &Elevation, sizeof(Elevation), &Size) ||
                Elevation.TokenIsElevated || !GetTokenInformation(Token.get(), TokenIntegrityLevel,
                    Label.data(), static_cast<DWORD>(Label.size()), &Size))
            {
                return false;
            }
            const auto Sid = reinterpret_cast<const TOKEN_MANDATORY_LABEL*>(Label.data())->Label.Sid;
            return IsValidSid(Sid) && *GetSidSubAuthorityCount(Sid) == 1 &&
                *GetSidSubAuthority(Sid, 0) < SECURITY_MANDATORY_HIGH_RID;
        }

        // 匿名管道只传 stdout。父进程不保留写端，不向子进程泄漏工作区、媒体或身份句柄。
        auto RunStatus(const std::filesystem::path& Executable, std::stop_token Stop)
            -> std::string
        {
            HANDLE Read{}, Write{};
            SECURITY_ATTRIBUTES Inherit{sizeof(Inherit), nullptr, TRUE};
            if (!CreatePipe(&Read, &Write, nullptr, 65536))
            {
                return {};
            }
            const Handle Input(Read, CloseHandle);
            Handle Output(Write, CloseHandle);
            if (!SetHandleInformation(Write, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT))
            {
                return {};
            }
            auto Null = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                &Inherit, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (Null == INVALID_HANDLE_VALUE)
            {
                return {};
            }
            Handle Discard(Null, CloseHandle);
            const Handle Job(CreateJobObjectW(nullptr, nullptr), CloseHandle);
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION Limits{};
            Limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_ACTIVE_PROCESS;
            Limits.BasicLimitInformation.ActiveProcessLimit = 1;
            if (!Job || !SetInformationJobObject(Job.get(), JobObjectExtendedLimitInformation, &Limits, sizeof(Limits)))
            {
                return {};
            }
            SIZE_T Size = 0;
            InitializeProcThreadAttributeList(nullptr, 2, 0, &Size);
            std::vector<BYTE> Buffer(Size);
            const auto Attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(Buffer.data());
            if (!Size || !InitializeProcThreadAttributeList(Attributes, 2, 0, &Size))
            {
                return {};
            }
            const std::unique_ptr<std::remove_pointer_t<LPPROC_THREAD_ATTRIBUTE_LIST>, decltype(&DeleteProcThreadAttributeList)>
                Guard(Attributes, DeleteProcThreadAttributeList);
            std::array<HANDLE, 2> Inherited{Write, Null};
            auto Group = Job.get();
            if (!UpdateProcThreadAttribute(Attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                    Inherited.data(), sizeof(Inherited), nullptr, nullptr) ||
                !UpdateProcThreadAttribute(Attributes, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST,
                    &Group, sizeof(Group), nullptr, nullptr) || Stop.stop_requested())
            {
                return {};
            }
            STARTUPINFOEXW Startup{};
            Startup.StartupInfo.cb = sizeof(Startup);
            Startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
            Startup.StartupInfo.hStdInput = Null;
            Startup.StartupInfo.hStdOutput = Write;
            Startup.StartupInfo.hStdError = Null;
            Startup.lpAttributeList = Attributes;
            auto Command = L"\"" + Executable.wstring() + L"\" status --json";
            PROCESS_INFORMATION Child{};
            if (!CreateProcessW(Executable.c_str(), Command.data(), nullptr, nullptr, TRUE,
                    EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW,
                    nullptr, Executable.parent_path().c_str(),
                    &Startup.StartupInfo, &Child))
            {
                return {};
            }
            const Handle Process(Child.hProcess, CloseHandle), Thread(Child.hThread, CloseHandle);
            Output.reset();
            Discard.reset();
            std::string Data;
            const auto Deadline = GetTickCount64() + 4000;
            while (!Stop.stop_requested() && GetTickCount64() < Deadline)
            {
                DWORD Available{};
                if (!PeekNamedPipe(Read, nullptr, 0, nullptr, &Available, nullptr))
                {
                    if (GetLastError() != ERROR_BROKEN_PIPE)
                    {
                        break;
                    }
                    DWORD Code{};
                    if (WaitForSingleObject(Process.get(), 500) == WAIT_OBJECT_0 &&
                        GetExitCodeProcess(Process.get(), &Code) && Code == EXIT_SUCCESS)
                    {
                        return Data;
                    }
                    break;
                }
                if (!Available)
                {
                    WaitForSingleObject(Process.get(), 15);
                    continue;
                }
                if (Available > MaxInput - Data.size())
                {
                    break;
                }
                std::array<char, 16384> Chunk{};
                DWORD Count{};
                if (!ReadFile(Read, Chunk.data(), (std::min)(Available, static_cast<DWORD>(Chunk.size())),
                        &Count, nullptr) || !Count)
                {
                    break;
                }
                Data.append(Chunk.data(), Count);
            }
            TerminateJobObject(Job.get(), 1);
            WaitForSingleObject(Process.get(), 250);
            return {};
        }
    } // namespace

    auto ParseTailnetStatus(std::string_view Json) -> TailnetStatus
    {
        const TailnetStatus Invalid{"unavailable", {}, {}};
        if (Json.empty() || Json.size() > MaxInput)
        {
            return Invalid;
        }
        boost::system::error_code Error;
        boost::json::parse_options Options;
        Options.max_depth = 24;
        const auto Value = boost::json::parse(Json, Error, {}, Options);
        const auto* Status = Value.if_object();
        if (Error || !Status)
        {
            return Invalid;
        }
        const auto State = Text(*Status, "BackendState");
        if (State == "NeedsLogin" || State == "NeedsMachineAuth")
        {
            return {"signedOut", {}, {}};
        }
        if (State == "Starting" || State == "Stopped")
        {
            return {State == "Starting" ? "starting" : "stopped", {}, {}};
        }
        const auto* Self = Status->if_contains("Self");
        const auto Local = Self && Self->is_object() ? NodeAddress(Self->as_object()) : std::nullopt;
        if (State != "Running" || !Local)
        {
            return Invalid;
        }
        TailnetStatus Result{"connected", *Local, {}};
        const auto* Peers = Status->if_contains("Peer");
        if (!Peers || Peers->is_null())
        {
            return Result;
        }
        if (!Peers->is_object())
        {
            return Invalid;
        }
        std::map<IPv4, std::string> Paths;
        for (const auto& Pair : Peers->as_object())
        {
            const auto* Peer = Pair.value().if_object();
            if (!Peer || Flag(*Peer, "ShareeNode"))
            {
                continue;
            }
            const auto Address = NodeAddress(*Peer);
            if (!Address || Address == Local)
            {
                continue;
            }
            const auto Path = PathFor(*Peer);
            const auto [It, Added] = Paths.emplace(*Address, Path);
            if (!Added && It->second != Path)
            {
                It->second = "unknown";
            }
            if (Paths.size() > MaxNodes)
            {
                return Invalid;
            }
        }
        for (auto& [Address, Path] : Paths)
        {
            Result.Peers.push_back({Address, std::move(Path)});
        }
        return Result;
    }

    auto ReadTailnetStatus(std::stop_token Stop) -> TailnetStatus
    {
        const TailnetStatus Invalid{"unavailable", {}, {}};
        try
        {
            if (Stop.stop_requested() || !OrdinaryUser())
            {
                return Invalid;
            }
            const auto Executable = Program();
            if (Executable.empty())
            {
                return Invalid;
            }
            const auto Flags = GetFileAttributesW(Executable.c_str());
            if (Flags == INVALID_FILE_ATTRIBUTES)
            {
                const auto Error = GetLastError();
                return Error == ERROR_FILE_NOT_FOUND || Error == ERROR_PATH_NOT_FOUND
                    ? TailnetStatus{"missing", {}, {}} : Invalid;
            }
            if (Flags & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
            {
                return Invalid;
            }
            const auto Json = RunStatus(Executable, Stop);
            return Stop.stop_requested() ? Invalid : ParseTailnetStatus(Json);
        }
        catch (...)
        {
            return Invalid;
        }
    }
} // namespace lr::windows
