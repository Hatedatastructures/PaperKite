// PaperKite Windows 安装器动作助手。MSI 只传入固定的 Stop 或 Start 动作。
// Stop：在 InstallValidate 前以当前用户身份请已安装的旧实例正常退出并等待其结束。
// Start：在 InstallFinalize 后以当前用户身份启动新版 --after-install，并确认主窗口就绪。
// 只处理同一会话、同一用户且可执行文件路径正好是安装目录 PaperKite.exe 的实例；
// 不按进程名结束进程，也不触碰同名的便携副本或其他用户的实例。

#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <iterator>
#include <string>
#include <vector>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")

namespace
{
    constexpr wchar_t DialogTitle[] = L"PaperKite";
    constexpr wchar_t InstallLeaf[] = L"LanRemote";
    constexpr wchar_t ClientFile[] = L"PaperKite.exe";
    constexpr wchar_t WorkspaceClass[] = L"FLUTTER_RUNNER_WIN32_WINDOW";
    constexpr wchar_t WorkspaceTitle[] = L"PaperKite";
    constexpr wchar_t LegacyWorkspaceTitle[] = L"LanRemote";
    constexpr UINT ExitWorkspaceCommand = 0x4e81;
    constexpr ULONGLONG DefaultTimeoutMs = 20000;
    constexpr DWORD PollMs = 50;
    constexpr DWORD SendTimeoutMs = 2000;
    bool ShowErrors = true;

    struct Target
    {
        std::wstring Directory;
        std::wstring Executable;
        DWORD Session = 0;
        std::vector<BYTE> User;
    };

    auto SamePath(const std::wstring& Left, const std::wstring& Right) -> bool
    {
        return CompareStringOrdinal(Left.c_str(), -1, Right.c_str(), -1, TRUE) == CSTR_EQUAL;
    }

    auto InstallDirectory() -> std::wstring
    {
        PWSTR Raw = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_ProgramFilesX64, 0, nullptr, &Raw)))
        {
            return {};
        }
        std::wstring Directory = Raw;
        CoTaskMemFree(Raw);
        Directory += L"\\";
        Directory += InstallLeaf;
        return Directory;
    }

    auto CurrentUser() -> std::vector<BYTE>
    {
        HANDLE Token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &Token))
        {
            return {};
        }
        DWORD Size = 0;
        GetTokenInformation(Token, TokenUser, nullptr, 0, &Size);
        std::vector<BYTE> Storage(Size);
        const bool Ok = Size != 0 && GetTokenInformation(Token, TokenUser, Storage.data(), Size, &Size);
        CloseHandle(Token);
        if (!Ok)
        {
            return {};
        }
        return Storage;
    }

    auto SameUser(HANDLE Process, const std::vector<BYTE>& Expected) -> bool
    {
        if (Expected.empty())
        {
            return false;
        }
        HANDLE Token = nullptr;
        if (!OpenProcessToken(Process, TOKEN_QUERY, &Token))
        {
            return false;
        }
        BYTE Storage[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]{};
        DWORD Size = static_cast<DWORD>(sizeof(Storage));
        const bool Ok = GetTokenInformation(Token, TokenUser, Storage, Size, &Size) != FALSE;
        CloseHandle(Token);
        if (!Ok)
        {
            return false;
        }
        const auto Current = reinterpret_cast<const TOKEN_USER*>(Expected.data());
        const auto Other = reinterpret_cast<const TOKEN_USER*>(Storage);
        return EqualSid(const_cast<PSID>(Current->User.Sid), Other->User.Sid) != FALSE;
    }

    auto QueryImagePath(HANDLE Process) -> std::wstring
    {
        std::wstring Path(32768, L'\0');
        DWORD Length = static_cast<DWORD>(Path.size());
        if (!QueryFullProcessImageNameW(Process, 0, Path.data(), &Length))
        {
            return {};
        }
        Path.resize(Length);
        return Path;
    }

    auto MatchesTarget(const Target& TargetState, DWORD ProcessId) -> bool
    {
        if (!ProcessId || ProcessId == GetCurrentProcessId())
        {
            return false;
        }
        DWORD Session = 0;
        if (!ProcessIdToSessionId(ProcessId, &Session) || Session != TargetState.Session)
        {
            return false;
        }
        const HANDLE Process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, ProcessId);
        if (!Process)
        {
            return false;
        }
        const auto Image = QueryImagePath(Process);
        const bool Match = !Image.empty() && SamePath(Image, TargetState.Executable) &&
            SameUser(Process, TargetState.User);
        CloseHandle(Process);
        return Match;
    }

    auto FindInstalledProcesses(const Target& TargetState) -> std::vector<DWORD>
    {
        std::vector<DWORD> Result;
        const HANDLE Snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (Snapshot == INVALID_HANDLE_VALUE)
        {
            return Result;
        }
        PROCESSENTRY32W Entry{};
        Entry.dwSize = sizeof(Entry);
        for (BOOL More = Process32FirstW(Snapshot, &Entry); More; More = Process32NextW(Snapshot, &Entry))
        {
            if (MatchesTarget(TargetState, Entry.th32ProcessID))
            {
                Result.push_back(Entry.th32ProcessID);
            }
        }
        CloseHandle(Snapshot);
        return Result;
    }

    struct WindowSearch
    {
        const Target* TargetState = nullptr;
        std::vector<HWND> Windows;
    };

    BOOL CALLBACK InspectWorkspaceWindow(HWND Window, LPARAM Value)
    {
        auto& Search = *reinterpret_cast<WindowSearch*>(Value);
        wchar_t Class[64]{};
        if (!GetClassNameW(Window, Class, static_cast<int>(std::size(Class))) ||
            lstrcmpW(Class, WorkspaceClass) != 0)
        {
            return TRUE;
        }
        wchar_t Title[128]{};
        if (!GetWindowTextW(Window, Title, static_cast<int>(std::size(Title))) ||
            (lstrcmpW(Title, WorkspaceTitle) != 0 && lstrcmpW(Title, LegacyWorkspaceTitle) != 0))
        {
            return TRUE;
        }
        if (GetWindow(Window, GW_OWNER) != nullptr)
        {
            return TRUE;
        }
        DWORD ProcessId = 0;
        GetWindowThreadProcessId(Window, &ProcessId);
        if (MatchesTarget(*Search.TargetState, ProcessId))
        {
            Search.Windows.push_back(Window);
        }
        return TRUE;
    }

    auto FindWorkspaceWindows(const Target& TargetState) -> std::vector<HWND>
    {
        WindowSearch Search{&TargetState};
        EnumWindows(InspectWorkspaceWindow, reinterpret_cast<LPARAM>(&Search));
        return Search.Windows;
    }

    auto RequestExit(HWND Window) -> void
    {
        DWORD_PTR Result = 0;
        SendMessageTimeoutW(Window, WM_COMMAND, ExitWorkspaceCommand, 0,
            SMTO_ABORTIFHUNG | SMTO_BLOCK, SendTimeoutMs, &Result);
    }

    auto Report(const wchar_t* Message) -> int
    {
        if (ShowErrors)
        {
            MessageBoxW(nullptr, Message, DialogTitle, MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
        }
        return 1;
    }

    [[nodiscard]] auto StopInstalled(const Target& TargetState, ULONGLONG TimeoutMs) -> int
    {
        const ULONGLONG Deadline = GetTickCount64() + TimeoutMs;
        std::vector<HWND> Requested;
        for (;;)
        {
            for (const auto Window : FindWorkspaceWindows(TargetState))
            {
                if (std::find(Requested.begin(), Requested.end(), Window) == Requested.end())
                {
                    RequestExit(Window);
                    Requested.push_back(Window);
                }
            }
            if (FindInstalledProcesses(TargetState).empty())
            {
                return 0;
            }
            if (GetTickCount64() >= Deadline)
            {
                return Report(L"PaperKite 未正常退出，升级已取消。请关闭远控会话后重试。");
            }
            Sleep(PollMs);
        }
    }

    [[nodiscard]] auto StartInstalled(const Target& TargetState, ULONGLONG TimeoutMs) -> int
    {
        if (!FindInstalledProcesses(TargetState).empty())
        {
            return Report(L"旧版 PaperKite 仍在运行，无法启动新版。");
        }
        std::wstring CommandLine = L"\"" + TargetState.Executable + L"\" --after-install";
        STARTUPINFOW Startup{};
        Startup.cb = sizeof(Startup);
        PROCESS_INFORMATION Process{};
        if (!CreateProcessW(TargetState.Executable.c_str(), CommandLine.data(), nullptr, nullptr, FALSE, 0,
                nullptr, TargetState.Directory.c_str(), &Startup, &Process))
        {
            return Report(L"安装完成后无法启动 PaperKite。请从开始菜单重新打开。");
        }
        CloseHandle(Process.hThread);
        const ULONGLONG Deadline = GetTickCount64() + TimeoutMs;
        for (;;)
        {
            DWORD ExitCode = 0;
            if (GetExitCodeProcess(Process.hProcess, &ExitCode) && ExitCode != STILL_ACTIVE)
            {
                CloseHandle(Process.hProcess);
                return Report(L"PaperKite 在显示主窗口前退出。请从开始菜单重新打开。");
            }
            for (const auto Window : FindWorkspaceWindows(TargetState))
            {
                DWORD WindowProcess = 0;
                GetWindowThreadProcessId(Window, &WindowProcess);
                if (WindowProcess == Process.dwProcessId && IsWindowVisible(Window))
                {
                    CloseHandle(Process.hProcess);
                    return 0;
                }
            }
            if (GetTickCount64() >= Deadline)
            {
                CloseHandle(Process.hProcess);
                return Report(L"PaperKite 安装后未能显示主窗口。请从开始菜单重新打开。");
            }
            Sleep(PollMs);
        }
    }

    auto ParseTimeout(const wchar_t* Value) -> ULONGLONG
    {
        wchar_t* End = nullptr;
        const unsigned long long Parsed = wcstoull(Value, &End, 10);
        if (!End || *End != L'\0' || Parsed < 100 || Parsed > 120000)
        {
            return 0;
        }
        return Parsed;
    }
} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    int ArgumentCount = 0;
    LPWSTR* Arguments = CommandLineToArgvW(GetCommandLineW(), &ArgumentCount);
    if (!Arguments)
    {
        CoUninitialize();
        return 1;
    }
    std::wstring Action;
    std::wstring Directory;
    ULONGLONG TimeoutMs = DefaultTimeoutMs;
    bool Valid = true;
    for (int Index = 1; Index < ArgumentCount; ++Index)
    {
        if (lstrcmpW(Arguments[Index], L"--install-dir") == 0 && Index + 1 < ArgumentCount)
        {
            Directory = Arguments[++Index];
        }
        else if (lstrcmpW(Arguments[Index], L"--timeout-ms") == 0 && Index + 1 < ArgumentCount)
        {
            TimeoutMs = ParseTimeout(Arguments[++Index]);
            Valid = TimeoutMs != 0;
        }
        else if (lstrcmpW(Arguments[Index], L"--quiet") == 0)
        {
            ShowErrors = false;
        }
        else if (Action.empty())
        {
            Action = Arguments[Index];
        }
        else
        {
            Valid = false;
        }
    }
    LocalFree(Arguments);
    if (!Valid || (Action != L"Stop" && Action != L"Start"))
    {
        CoUninitialize();
        return 1;
    }
    if (Directory.empty())
    {
        Directory = InstallDirectory();
    }
    if (Directory.empty() || Directory.back() == L'\\')
    {
        CoUninitialize();
        return 1;
    }
    Target TargetState;
    TargetState.Directory = Directory;
    TargetState.Executable = Directory + L"\\" + ClientFile;
    TargetState.User = CurrentUser();
    if (TargetState.User.empty() || !ProcessIdToSessionId(GetCurrentProcessId(), &TargetState.Session))
    {
        CoUninitialize();
        return 1;
    }
    const int Result = Action == L"Stop" ? StopInstalled(TargetState, TimeoutMs)
                                         : StartInstalled(TargetState, TimeoutMs);
    CoUninitialize();
    return Result;
}
