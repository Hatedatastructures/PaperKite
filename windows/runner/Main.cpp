#include <flutter/dart_project.h>
#include <flutter/flutter_view_controller.h>
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <timeapi.h>

#include <algorithm>
#include <cwchar>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>

#include <platform/windows/CrashHandler.hpp>
#include <platform/windows/InstalledReceiver.hpp>
#include <platform/windows/System.hpp>
#include "FlutterWindow.hpp"
#include "Utils.hpp"

namespace win = lr::windows;

namespace
{
    using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
    constexpr wchar_t LegacyGlobalMutex[] = L"Global\\LanRemote.DesktopClient.SingleInstance";
    constexpr wchar_t LegacyLocalMutex[] = L"Local\\LanRemote.DesktopClient.SingleInstance";
    constexpr wchar_t SingleInstanceActivateMessage[] = L"LanRemote.DesktopClient.Activate";
    constexpr wchar_t ScopedWorkspace[] = L"LanRemote.DesktopClient.ScopedWorkspace";

    struct WorkspaceInstance
    {
        Handle Guard{nullptr, CloseHandle};
        Handle LegacyGuard{nullptr, CloseHandle};
        std::wstring Tag;
    };

    /** @brief 标记只借用主窗口和启动栈中的配置名，在窗口销毁前撤下。 */
    LRESULT CALLBACK WorkspaceProc(HWND Window, UINT Message, WPARAM Param, LPARAM Value, UINT_PTR Id,
        DWORD_PTR Context)
    {
        if (Message == WM_NCDESTROY)
        {
            RemovePropW(Window, reinterpret_cast<const wchar_t*>(Context));
            RemovePropW(Window, ScopedWorkspace);
            RemoveWindowSubclass(Window, WorkspaceProc, Id);
        }
        return DefSubclassProc(Window, Message, Param, Value);
    }

    [[nodiscard]] auto MarkWorkspace(HWND Window, const std::wstring& Tag) noexcept
        -> bool
    {
        return SetWindowSubclass(Window, WorkspaceProc, 1, reinterpret_cast<DWORD_PTR>(Tag.c_str())) &&
            SetPropW(Window, ScopedWorkspace, Window) && SetPropW(Window, Tag.c_str(), Window);
    }

    /** @brief 以实际目录标识配置，路径别名、大小写和目录联接共用一把锁。 */
    [[nodiscard]] auto WorkspaceTag(const std::filesystem::path& Profile)
        -> std::wstring
    {
        std::filesystem::create_directories(Profile);
        const auto Directory = CreateFileW(Profile.c_str(), FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (Directory == INVALID_HANDLE_VALUE)
        {
            throw std::runtime_error("cannot open workspace directory");
        }
        const Handle CloseDirectory(Directory, CloseHandle);
        FILE_ID_INFO Id{};
        constexpr wchar_t Prefix[] = L"LanRemote.DesktopClient.SingleInstance.";
        if (!GetFileInformationByHandleEx(CloseDirectory.get(), FileIdInfo, &Id, sizeof(Id)))
        {
            // 部分可移动卷只支持旧的 64 位文件索引。
            BY_HANDLE_FILE_INFORMATION Info{};
            if (!GetFileInformationByHandle(CloseDirectory.get(), &Info))
            {
                throw std::runtime_error("cannot identify workspace directory");
            }
            return Prefix + std::to_wstring(Info.dwVolumeSerialNumber) + L"." +
                std::to_wstring(Info.nFileIndexHigh) + L"." + std::to_wstring(Info.nFileIndexLow);
        }
        auto Tag = Prefix + std::to_wstring(Id.VolumeSerialNumber) + L".";
        constexpr wchar_t Hex[] = L"0123456789abcdef";
        for (const auto Byte : Id.FileId.Identifier)
        {
            Tag += Hex[Byte >> 4];
            Tag += Hex[Byte & 15];
        }
        return Tag;
    }

    [[nodiscard]] auto DefaultProfile(const std::filesystem::path& Profile)
        -> bool
    {
        PWSTR Raw = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DONT_VERIFY, nullptr, &Raw)))
        {
            return false;
        }
        const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> Folder(Raw, CoTaskMemFree);
        std::error_code Error;
        return std::filesystem::equivalent(Profile, std::filesystem::path(Folder.get()) / L"LanRemote", Error);
    }

    /** @brief 仅探测旧运行时是否独占本配置。真正的设备配置锁仍由 LockStore 持有。 */
    [[nodiscard]] auto ProfileInUse(const std::filesystem::path& Profile)
        -> bool
    {
        const auto File = CreateFileW((Profile / L"running.lock").c_str(), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL, nullptr);
        if (File == INVALID_HANDLE_VALUE)
        {
            return GetLastError() == ERROR_SHARING_VIOLATION;
        }
        CloseHandle(File);
        return false;
    }

    struct ProcessUser
    {
        alignas(TOKEN_USER) BYTE Storage[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]{};

        [[nodiscard]] auto Read(HANDLE Process) noexcept -> PSID
        {
            HANDLE Token = nullptr;
            if (!OpenProcessToken(Process, TOKEN_QUERY, &Token))
            {
                return nullptr;
            }
            const Handle CloseToken(Token, CloseHandle);
            DWORD Size = 0;
            return GetTokenInformation(CloseToken.get(), TokenUser, Storage, sizeof(Storage), &Size)
                ? reinterpret_cast<TOKEN_USER*>(Storage)->User.Sid : nullptr;
        }
    };

    struct WindowSearch
    {
        const wchar_t* Tag = nullptr;
        HWND Window = nullptr;
    };

    BOOL CALLBACK InspectTopWindow(HWND Window, LPARAM Context)
    {
        auto& Search = *reinterpret_cast<WindowSearch*>(Context);
        wchar_t Class[64]{};
        wchar_t Title[64]{};
        if (!GetClassNameW(Window, Class, static_cast<int>(std::size(Class))) ||
            wcscmp(Class, win::WorkspaceWindowClass) != 0 ||
            !GetWindowTextW(Window, Title, static_cast<int>(std::size(Title))))
        {
            return TRUE;
        }
        const bool OldName = wcscmp(Title, win::LegacyWorkspaceWindowTitle) == 0;
        const bool Matches = Search.Tag ? GetPropW(Window, Search.Tag) == Window
                                        : GetPropW(Window, ScopedWorkspace) == nullptr;
        if (!Matches || (!OldName && wcscmp(Title, win::WorkspaceWindowTitle) != 0))
        {
            return TRUE;
        }
        DWORD Pid = 0;
        DWORD Session = 0;
        DWORD CurrentSession = 0;
        GetWindowThreadProcessId(Window, &Pid);
        if (!Pid || Pid == GetCurrentProcessId() || !ProcessIdToSessionId(Pid, &Session) ||
            !ProcessIdToSessionId(GetCurrentProcessId(), &CurrentSession) || Session != CurrentSession)
        {
            return TRUE;
        }
        const Handle Process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, Pid), CloseHandle);
        ProcessUser Current;
        ProcessUser Other;
        const auto User = Current.Read(GetCurrentProcess());
        const auto Owner = Process ? Other.Read(Process.get()) : nullptr;
        if (!User || !Owner || !EqualSid(User, Owner))
        {
            return TRUE;
        }
        if (!Search.Tag)
        {
            wchar_t Image[32768]{};
            DWORD Length = static_cast<DWORD>(std::size(Image));
            if (!QueryFullProcessImageNameW(Process.get(), 0, Image, &Length))
            {
                return TRUE;
            }
            const auto Slash = wcsrchr(Image, L'\\');
            if (!Slash || _wcsicmp(Slash + 1, OldName ? L"LanRemote.exe" : L"PaperKite.exe") != 0)
            {
                return TRUE;
            }
        }
        Search.Window = Window;
        return FALSE;
    }

    [[nodiscard]] auto FindWorkspaceWindow(const wchar_t* Tag) noexcept -> HWND
    {
        WindowSearch Search{Tag};
        EnumWindows(InspectTopWindow, reinterpret_cast<LPARAM>(&Search));
        return Search.Window;
    }

    auto ActivateExistingClient(HWND Existing) noexcept -> void
    {
        DWORD Pid = 0;
        if (!GetWindowThreadProcessId(Existing, &Pid) || !Pid)
        {
            return;
        }
        AllowSetForegroundWindow(Pid);
        const UINT ActivateMsg = RegisterWindowMessageW(SingleInstanceActivateMessage);
        if (ActivateMsg)
        {
            PostMessageW(Existing, ActivateMsg, 0, 0);
        }
        // 兼容尚未处理激活消息的旧版，避免同步等待其他进程的消息循环。
        ShowWindowAsync(Existing, IsIconic(Existing) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(Existing);
    }

    /** @brief 用命名对象的存续期互斥。发现已有对象时立即释放借用的句柄。 */
    [[nodiscard]] auto TryAcquire(WorkspaceInstance& Instance)
        -> bool
    {
        const auto Name = L"Local\\" + Instance.Tag;
        SetLastError(ERROR_SUCCESS);
        const auto Mutex = CreateMutexExW(nullptr, Name.c_str(), 0, SYNCHRONIZE);
        const auto Error = GetLastError();
        if (!Mutex)
        {
            throw std::runtime_error("cannot create workspace mutex");
        }
        if (Error == ERROR_ALREADY_EXISTS)
        {
            CloseHandle(Mutex);
            return false;
        }
        Instance.Guard.reset(Mutex);
        return true;
    }

    /** @brief 仅新建配置锁的进程继续启动。旧互斥名用于告知旧客户端，不作为新版退出依据。 */
    [[nodiscard]] auto AcquireSingleInstanceGuard(WorkspaceInstance& Instance, bool AutoRun, bool AfterInstall)
        -> bool
    {
        const auto Profile = win::AppDataDirectory();
        Instance.Tag = WorkspaceTag(Profile);
        if (!TryAcquire(Instance))
        {
            if (AutoRun)
            {
                return false;
            }
            // 冷启动尚未创建主窗口时，只等同一配置，不回退到任意同名窗口。
            for (int Attempt = 0; Attempt < 40; ++Attempt)
            {
                if (const auto Existing = FindWorkspaceWindow(Instance.Tag.c_str()))
                {
                    ActivateExistingClient(Existing);
                    return false;
                }
                Sleep(50);
            }
            // 旧进程可能正退出；只有真正重新取得锁才允许继续。
            if (!TryAcquire(Instance))
            {
                MessageBoxW(nullptr, L"此配置已有 PaperKite 实例正在启动或退出。请稍后重试。",
                    win::WorkspaceWindowTitle, MB_OK | MB_ICONINFORMATION);
                return false;
            }
        }

        const bool Default = DefaultProfile(Profile);
        if (Default)
        {
            Instance.LegacyGuard.reset(CreateMutexW(nullptr, FALSE, LegacyGlobalMutex));
            if (!Instance.LegacyGuard)
            {
                Instance.LegacyGuard.reset(CreateMutexW(nullptr, FALSE, LegacyLocalMutex));
            }
        }
        // 旧版在偏好加载异常时还未拿到运行时锁。默认配置也要识别这种托盘实例。
        if (Default || ProfileInUse(Profile))
        {
            if (const auto Existing = FindWorkspaceWindow(nullptr))
            {
                Instance.LegacyGuard.reset();
                Instance.Guard.reset();
                if (AfterInstall || !AutoRun)
                {
                    MessageBoxW(nullptr,
                        L"旧版 PaperKite 或 LanRemote 仍在运行。请右键单击任务栏通知区域中的旧版图标，"
                        L"选择“退出界面”或“退出”，然后重新打开 PaperKite。关闭窗口只会将它隐藏到托盘。",
                        win::WorkspaceWindowTitle, MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
                }
                return false;
            }
        }
        return true;
    }
} // namespace

int APIENTRY wWinMain(_In_ HINSTANCE Instance, _In_opt_ HINSTANCE Prev, _In_ wchar_t* CommandLine,
    _In_ int ShowCommand)
{
    {
        PROCESS_POWER_THROTTLING_STATE PowerState{};
        PowerState.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
        PowerState.ControlMask = 0x1u | 0x4u; // EXECUTION_SPEED | IGNORE_TIMER_RESOLUTION
        PowerState.StateMask = 0;
        ::SetProcessInformation(::GetCurrentProcess(), ProcessPowerThrottling, &PowerState, sizeof(PowerState));
    }
    struct ScopedTimerResolution
    {
        bool Active = false;
        ScopedTimerResolution() noexcept { Active = (timeBeginPeriod(1) == TIMERR_NOERROR); }
        ~ScopedTimerResolution() noexcept { if (Active) timeEndPeriod(1); }
    } const HighResTimer;
    ::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto Arguments = GetCommandLineArguments();
    std::unique_ptr<void, decltype(&CloseHandle)> Stop(nullptr, CloseHandle);
    std::unique_ptr<void, decltype(&CloseHandle)> NetworkChanged(nullptr, CloseHandle);
    const bool Worker = Arguments.size() == 1 && Arguments.front().starts_with(win::ReceiverWorkerOption);
    const bool AutoRun = !Worker && std::erase(Arguments, "--auto-run") != 0;
    const bool AfterInstall = !Worker && std::erase(Arguments, "--after-install") != 0;
    if (Worker)
    {
        const auto Name =
            win::Wide(std::string_view(Arguments.front()).substr(win::ReceiverWorkerOption.size()));
        DWORD Session = 0;
        if (!win::IsLocalSystem() || !win::IsInstalledReceiverDirectory(ExecutableDirectory()) ||
            !ProcessIdToSessionId(GetCurrentProcessId(), &Session) || !Session ||
            !Name.starts_with(win::ReceiverStopPrefix))
            return ERROR_ACCESS_DENIED;
        Stop.reset(OpenEventW(SYNCHRONIZE, FALSE, Name.c_str()));
        if (!Stop)
            return ERROR_ACCESS_DENIED;
        const auto ChangedName = Name + win::ReceiverNetworkSuffix;
        NetworkChanged.reset(OpenEventW(SYNCHRONIZE, FALSE, ChangedName.c_str()));
        Arguments = {"--installed-receiver"};
    }
    else if (win::IsLocalSystem() || std::ranges::find(Arguments, "--installed-receiver") != Arguments.end())
    {
        return ERROR_ACCESS_DENIED;
    }
    if (Worker &&
        !SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32))
        return ERROR_ACCESS_DENIED;

    TraceStartup("main.enter");
    try
    {
        win::InstallCrashHandler(win::AppDataDirectory() / L"crashes", "0.6.65+7");
    }
    catch (...)
    {
    }
    // Attach to console when present (e.g., 'flutter run') or create a
    // new console when running with a debugger.
    if (!::AttachConsole(ATTACH_PARENT_PROCESS) && ::IsDebuggerPresent())
    {
        CreateAndAttachConsole();
    }
    TraceStartup("main.console.done");

    // Initialize COM, so that it is available for use in the library and/or
    // plugins.
    ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    TraceStartup("main.com.done");

    WorkspaceInstance SingleInstance;
    if (!Worker)
    {
        try
        {
            if (!AcquireSingleInstanceGuard(SingleInstance, AutoRun, AfterInstall))
            {
                ::CoUninitialize();
                return EXIT_SUCCESS;
            }
        }
        catch (const std::exception&)
        {
            if (!AutoRun)
            {
                MessageBoxW(nullptr, L"无法锁定本地配置目录。请检查当前账户对该目录的访问权限后重试。",
                    win::WorkspaceWindowTitle, MB_OK | MB_ICONERROR);
            }
            ::CoUninitialize();
            return EXIT_FAILURE;
        }
    }

    flutter::DartProject Project((ExecutableDirectory() / L"data").wstring());

    Project.set_dart_entrypoint_arguments(std::move(Arguments));

    FlutterWindow Window(Project, Worker, AutoRun);
    TraceStartup("main.window.begin");
    if (!Window.CreateWorkspace(Worker ? win::ReceiverWindowTitle : win::WorkspaceWindowTitle))
    {
        ::CoUninitialize();
        return EXIT_FAILURE;
    }
    if (!Worker && !MarkWorkspace(Window.GetHandle(), SingleInstance.Tag))
    {
        // 配置锁仍然有效；保留已建好的工作区，避免因无法注册激活标记而退出。
        TraceStartup("window.instance.tag.failed");
    }
    Window.SetQuitOnClose(true);
    TraceStartup("main.pump.ready");

    ::MSG Msg{};
    if (Worker)
    {
        const HANDLE Events[]{Stop.get(), NetworkChanged.get()};
        const DWORD Count = NetworkChanged ? 2 : 1;
        for (;;)
        {
            const DWORD Ready = MsgWaitForMultipleObjectsEx(Count, Events, INFINITE,
                QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            if (Ready == WAIT_OBJECT_0 + 1 && NetworkChanged)
            {
                SendMessageW(Window.GetHandle(), WorkspaceBridge::ReceiverNetworkChanged, 0, 0);
                continue;
            }
            if (Ready != WAIT_OBJECT_0 + Count)
            {
                break;
            }
            while (PeekMessageW(&Msg, nullptr, 0, 0, PM_REMOVE))
            {
                if (Msg.message == WM_QUIT)
                    break;
                TranslateMessage(&Msg);
                DispatchMessage(&Msg);
                if (WaitForSingleObject(Stop.get(), 0) == WAIT_OBJECT_0)
                    break;
            }
            if (Msg.message == WM_QUIT)
                break;
        }
    }
    else
    {
        while (::GetMessage(&Msg, nullptr, 0, 0) > 0)
        {
            ::TranslateMessage(&Msg);
            ::DispatchMessage(&Msg);
        }
    }
    Window.Destroy();

    ::CoUninitialize();
    return EXIT_SUCCESS;
}
