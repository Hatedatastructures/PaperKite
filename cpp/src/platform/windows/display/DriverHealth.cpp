#include <platform/windows/DriverHealth.hpp>
#include <platform/windows/Display.hpp>
#include <platform/windows/System.hpp>
#include <platform/windows/detail/display/CcdTopology.hpp>

#include <windows.h>
#include <cfgmgr32.h>
#include <setupapi.h>
#include <softpub.h>
#include <wintrust.h>

#include <algorithm>
#include <array>
#include <sstream>
#include <string>
#include <string_view>

namespace lr::windows
{
    namespace
    {
        // SudoVDA 0.2 IddCx device interface
        constexpr GUID SudoVdaInterface{0xe5bcc234, 0x1e0c, 0x418a,
            {0xa0, 0xd4, 0xef, 0x8b, 0x75, 0x01, 0x41, 0x4d}};
        constexpr GUID VigemBusInterface{
            0x96e42b22, 0xf5e9, 0x42f8, {0xb0, 0x43, 0xed, 0x0f, 0x93, 0x2f, 0x01, 0x4f}};

        [[nodiscard]] auto JsonEsc(std::string_view Text) -> std::string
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

        [[nodiscard]] auto ReadPnpStringProp(HDEVINFO InfoSet, SP_DEVINFO_DATA* Data, DWORD Prop)
            -> std::string
        {
            DWORD Type = 0;
            DWORD Size = 0;
            SetupDiGetDeviceRegistryPropertyW(InfoSet, Data, Prop, &Type, nullptr, 0, &Size);
            if (Size < sizeof(wchar_t))
            {
                return {};
            }
            std::wstring Buf(Size / sizeof(wchar_t), L'\0');
            if (!SetupDiGetDeviceRegistryPropertyW(InfoSet, Data, Prop, &Type,
                    reinterpret_cast<PBYTE>(Buf.data()), Size, nullptr))
            {
                return {};
            }
            while (!Buf.empty() && Buf.back() == L'\0')
            {
                Buf.pop_back();
            }
            return Utf8(Buf);
        }

        [[nodiscard]] auto ReadDriverKeyValue(HDEVINFO InfoSet, SP_DEVINFO_DATA* Data,
            const wchar_t* Name) -> std::string
        {
            HKEY Key = SetupDiOpenDevRegKey(InfoSet, Data, DICS_FLAG_GLOBAL, 0, DIREG_DRV, KEY_READ);
            if (Key == INVALID_HANDLE_VALUE)
            {
                return {};
            }
            DWORD Size = 0;
            std::string Out;
            if (RegGetValueW(Key, nullptr, Name, RRF_RT_REG_SZ, nullptr, nullptr, &Size) ==
                    ERROR_SUCCESS &&
                Size >= sizeof(wchar_t))
            {
                std::wstring Buf(Size / sizeof(wchar_t), L'\0');
                if (RegGetValueW(Key, nullptr, Name, RRF_RT_REG_SZ, nullptr, Buf.data(), &Size) ==
                    ERROR_SUCCESS)
                {
                    while (!Buf.empty() && Buf.back() == L'\0')
                    {
                        Buf.pop_back();
                    }
                    Out = Utf8(Buf);
                }
            }
            RegCloseKey(Key);
            return Out;
        }

        [[nodiscard]] auto HasDeviceInterface(const GUID& InterfaceGuid) noexcept -> bool
        {
            GUID Guid = InterfaceGuid;
            ULONG Size = 0;
            return CM_Get_Device_Interface_List_SizeW(&Size, &Guid, nullptr,
                       CM_GET_DEVICE_INTERFACE_LIST_PRESENT) == CR_SUCCESS &&
                Size > 1;
        }

        [[nodiscard]] auto ProbeVigemClientAvailable() noexcept -> bool
        {
            if (!HasDeviceInterface(VigemBusInterface))
            {
                return false;
            }
            HMODULE Module = LoadLibraryExW(L"ViGEmClient.dll", nullptr,
                LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!Module)
            {
                return false;
            }
            const bool HasSymbols = GetProcAddress(Module, "vigem_alloc") != nullptr &&
                GetProcAddress(Module, "vigem_connect") != nullptr;
            FreeLibrary(Module);
            return HasSymbols;
        }

        [[nodiscard]] auto VerifyCatalogTrust(const std::wstring& Path) noexcept -> bool
        {
            WINTRUST_FILE_INFO FileInfo{};
            FileInfo.cbStruct = sizeof(FileInfo);
            FileInfo.pcwszFilePath = Path.c_str();
            WINTRUST_DATA Data{};
            Data.cbStruct = sizeof(Data);
            Data.dwUIChoice = WTD_UI_NONE;
            Data.fdwRevocationChecks = WTD_REVOKE_NONE;
            Data.dwUnionChoice = WTD_CHOICE_FILE;
            Data.pFile = &FileInfo;
            Data.dwStateAction = WTD_STATEACTION_VERIFY;
            GUID Policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
            const LONG Status = WinVerifyTrust(nullptr, &Policy, &Data);
            Data.dwStateAction = WTD_STATEACTION_CLOSE;
            (void)WinVerifyTrust(nullptr, &Policy, &Data);
            return Status == ERROR_SUCCESS;
        }

        auto ProbeSudoVdaDetails(DriverHealthReport& Report) -> void
        {
            bool FoundNode = false;
            bool RebootPending = false;
            HDEVINFO InfoSet = SetupDiGetClassDevsW(nullptr, nullptr, nullptr,
                DIGCF_ALLCLASSES | DIGCF_PRESENT);
            if (InfoSet != INVALID_HANDLE_VALUE)
            {
                SP_DEVINFO_DATA Dev{};
                Dev.cbSize = sizeof(Dev);
                for (DWORD Index = 0; SetupDiEnumDeviceInfo(InfoSet, Index, &Dev); ++Index)
                {
                    const auto Friendly = ReadPnpStringProp(InfoSet, &Dev, SPDRP_FRIENDLYNAME);
                    const auto Desc = ReadPnpStringProp(InfoSet, &Dev, SPDRP_DEVICEDESC);
                    const auto HwId = ReadPnpStringProp(InfoSet, &Dev, SPDRP_HARDWAREID);
                    const bool IsSudo = HwId.find("SUDOVDA") != std::string::npos ||
                        HwId.find("sudovda") != std::string::npos ||
                        Friendly.find("SudoMaker") != std::string::npos ||
                        Desc.find("SudoMaker") != std::string::npos;
                    const bool IsVigem = HwId.find("ViGEm") != std::string::npos ||
                        Friendly.find("ViGEm") != std::string::npos ||
                        Friendly.find("Virtual Gamepad Emulation") != std::string::npos;
                    if (IsVigem)
                    {
                        Report.GamepadBusPresent = true;
                        Report.GamepadDriverName = !Friendly.empty() ? Friendly : Desc;
                    }
                    if (!IsSudo)
                    {
                        continue;
                    }
                    FoundNode = true;
                    Report.VirtualDriverName = !Friendly.empty() ? Friendly : Desc;
                    Report.VirtualDriverVersion = ReadDriverKeyValue(InfoSet, &Dev, L"DriverVersion");
                    Report.VirtualSigner = ReadDriverKeyValue(InfoSet, &Dev, L"ProviderName");
                    ULONG Status = 0;
                    ULONG Problem = 0;
                    if (CM_Get_DevNode_Status(&Status, &Problem, Dev.DevInst, 0) == CR_SUCCESS)
                    {
                        if ((Status & DN_NEED_RESTART) != 0 || Problem == CM_PROB_NEED_RESTART)
                        {
                            RebootPending = true;
                        }
                    }
                    wchar_t InstId[256]{};
                    if (SetupDiGetDeviceInstanceIdW(InfoSet, &Dev, InstId,
                            static_cast<DWORD>(std::size(InstId)), nullptr))
                    {
                        Report.VirtualDeviceName = Utf8(InstId);
                    }
                }
                SetupDiDestroyDeviceInfoList(InfoSet);
            }

            // 检查 DriverStore 下是否存在 sudovda.cat 并验签
            WIN32_FIND_DATAW Fd{};
            const std::wstring RepoRoot = L"C:\\Windows\\System32\\DriverStore\\FileRepository\\";
            HANDLE Find = FindFirstFileW((RepoRoot + L"sudovda.inf_*").c_str(), &Fd);
            bool FoundCatalog = false;
            if (Find != INVALID_HANDLE_VALUE)
            {
                do
                {
                    if ((Fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
                    {
                        const std::wstring Cat = RepoRoot + Fd.cFileName + L"\\sudovda.cat";
                        if (GetFileAttributesW(Cat.c_str()) != INVALID_FILE_ATTRIBUTES)
                        {
                            FoundCatalog = true;
                            Report.VirtualTrustedSignature = VerifyCatalogTrust(Cat);
                        }
                    }
                } while (FindNextFileW(Find, &Fd));
                FindClose(Find);
            }

            const auto Probe = ProbeVirtualDisplay();
            if (!FoundNode && !FoundCatalog)
            {
                Report.VirtualState = VirtualDriverState::NotInstalled;
                Report.VirtualNextStep = "未安装 SudoVDA 虚拟显示驱动；点击一键安装或使用 -VirtualDriverDirectory 打包。";
            }
            else if (RebootPending)
            {
                Report.VirtualState = VirtualDriverState::RebootRequired;
                Report.VirtualNextStep = "SudoVDA 驱动需要重启系统后完成绑定。";
            }
            else if (!FoundNode && FoundCatalog)
            {
                Report.VirtualState = Report.VirtualTrustedSignature
                    ? VirtualDriverState::TrustedNotBound
                    : VirtualDriverState::SelfSignedUntrusted;
                Report.VirtualNextStep = Report.VirtualTrustedSignature
                    ? "驱动包已在 DriverStore 注册，但未创建根枚举设备节点。"
                    : "驱动目录为自签名（非 WHQL），无法直接随正式安装包分发。";
            }
            else if (Probe == DisplayStatus::Available)
            {
                Report.VirtualState = VirtualDriverState::Ready;
                Report.VirtualNextStep = Report.VirtualTrustedSignature
                    ? "SudoVDA 0.2 虚拟显示驱动已就绪。"
                    : "本机 SudoVDA 可工作，但当前目录为自签名（仅限本机使用，正式发布需受信任签名包）。";
            }
            else if (Probe == DisplayStatus::DriverBusy)
            {
                Report.VirtualState = VirtualDriverState::Busy;
                Report.VirtualNextStep = "虚拟显示驱动正被其他会话或进程占用。";
            }
            else if (Probe == DisplayStatus::DriverIncompatible)
            {
                Report.VirtualState = VirtualDriverState::Outdated;
                Report.VirtualNextStep = "SudoVDA 接口版本低于 0.2，请升级驱动。";
            }
            else if (!HasDeviceInterface(SudoVdaInterface))
            {
                Report.VirtualState = VirtualDriverState::Error;
                Report.VirtualNextStep = "已找到显示适配器节点，但 SudoVDA 0.2 控制接口未暴露。";
            }
            else
            {
                Report.VirtualState = VirtualDriverState::Error;
                Report.VirtualNextStep = "虚拟显示驱动探测失败，请检查设备管理器状态。";
            }
        }

        auto CollectQueryDisplayConfigTopology() -> std::vector<CcdPathSnapshot>
        {
            std::vector<CcdPathSnapshot> Out;
            const auto Config = detail::QueryConfiguration(
                QDC_ONLY_ACTIVE_PATHS | QDC_VIRTUAL_MODE_AWARE);
            if (!Config)
            {
                return Out;
            }
            for (const auto& Path : Config->Paths)
            {
                CcdPathSnapshot Snap{};
                Snap.Active = (Path.flags & DISPLAYCONFIG_PATH_ACTIVE) != 0;
                const auto SourceName = detail::SourceName(Path.sourceInfo);
                Snap.SourceDevice = Utf8(SourceName);
                Snap.AdapterInstance = Utf8(detail::DisplayAdapterInstance(Path.targetInfo.adapterId));

                DISPLAYCONFIG_TARGET_DEVICE_NAME TargetName{};
                TargetName.header = {DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof(TargetName),
                    Path.targetInfo.adapterId, Path.targetInfo.id};
                if (DisplayConfigGetDeviceInfo(&TargetName.header) == ERROR_SUCCESS &&
                    TargetName.monitorFriendlyDeviceName[0] != L'\0')
                {
                    Snap.FriendlyName = Utf8(TargetName.monitorFriendlyDeviceName);
                }

                const auto ModeIdx = (Path.flags & DISPLAYCONFIG_PATH_SUPPORT_VIRTUAL_MODE)
                    ? Path.sourceInfo.sourceModeInfoIdx
                    : Path.sourceInfo.modeInfoIdx;
                if (ModeIdx < Config->Modes.size() &&
                    Config->Modes[ModeIdx].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE)
                {
                    const auto& Sm = Config->Modes[ModeIdx].sourceMode;
                    Snap.Width = Sm.width;
                    Snap.Height = Sm.height;
                    Snap.Primary = Sm.position.x == 0 && Sm.position.y == 0;
                }
                if (Path.targetInfo.refreshRate.Denominator > 0)
                {
                    Snap.RefreshHz = (Path.targetInfo.refreshRate.Numerator +
                                         Path.targetInfo.refreshRate.Denominator / 2u) /
                        Path.targetInfo.refreshRate.Denominator;
                }
                switch (Path.targetInfo.rotation)
                {
                case DISPLAYCONFIG_ROTATION_ROTATE90:
                    Snap.RotationDeg = 90;
                    break;
                case DISPLAYCONFIG_ROTATION_ROTATE180:
                    Snap.RotationDeg = 180;
                    break;
                case DISPLAYCONFIG_ROTATION_ROTATE270:
                    Snap.RotationDeg = 270;
                    break;
                default:
                    Snap.RotationDeg = 0;
                    break;
                }
                Snap.IsVirtual = Snap.AdapterInstance.find("DISPLAY") != std::string::npos ||
                    Snap.FriendlyName.find("Virtual") != std::string::npos;
                Out.push_back(std::move(Snap));
            }
            return Out;
        }
    } // namespace

    auto VirtualDriverStateName(VirtualDriverState State) noexcept
        -> const char*
    {
        switch (State)
        {
        case VirtualDriverState::NotInstalled:
            return "not_installed";
        case VirtualDriverState::SelfSignedUntrusted:
            return "self_signed_untrusted";
        case VirtualDriverState::TrustedNotBound:
            return "trusted_not_bound";
        case VirtualDriverState::Outdated:
            return "outdated";
        case VirtualDriverState::RebootRequired:
            return "reboot_required";
        case VirtualDriverState::Busy:
            return "busy";
        case VirtualDriverState::Ready:
            return "ready";
        default:
            return "error";
        }
    }

    auto ProbeDriverHealth()
        -> DriverHealthReport
    {
        DriverHealthReport Report{};
        ProbeSudoVdaDetails(Report);
        if (!Report.GamepadBusPresent && HasDeviceInterface(VigemBusInterface))
        {
            Report.GamepadBusPresent = true;
            Report.GamepadDriverName = "ViGEmBus";
        }
        Report.GamepadClientDllAvailable = ProbeVigemClientAvailable();
        if (Report.GamepadBusPresent && Report.GamepadClientDllAvailable)
        {
            Report.GamepadNextStep = "ViGEmBus 虚拟 Xbox 手柄已就绪。";
        }
        else if (Report.GamepadBusPresent)
        {
            Report.GamepadNextStep = "已检测到 ViGEmBus 内核驱动，但缺少用户态 ViGEmClient.dll。";
        }
        else
        {
            Report.GamepadNextStep = "未安装 ViGEmBus 驱动；如需手柄模拟可运行 Install-GamepadDriver.ps1。";
        }
        Report.DisplayTopology = CollectQueryDisplayConfigTopology();
        return Report;
    }

    auto SerializeDriverHealthJson(const DriverHealthReport& Report)
        -> std::string
    {
        std::ostringstream Out;
        Out << "{\n";
        Out << "  \"virtualDisplay\":{\n"
            << "    \"state\":\"" << VirtualDriverStateName(Report.VirtualState) << "\",\n"
            << "    \"name\":\"" << JsonEsc(Report.VirtualDriverName) << "\",\n"
            << "    \"version\":\"" << JsonEsc(Report.VirtualDriverVersion) << "\",\n"
            << "    \"signer\":\"" << JsonEsc(Report.VirtualSigner) << "\",\n"
            << "    \"trustedSignature\":" << (Report.VirtualTrustedSignature ? "true" : "false") << ",\n"
            << "    \"deviceName\":\"" << JsonEsc(Report.VirtualDeviceName) << "\",\n"
            << "    \"nextStep\":\"" << JsonEsc(Report.VirtualNextStep) << "\"\n"
            << "  },\n";
        Out << "  \"gamepad\":{\n"
            << "    \"busPresent\":" << (Report.GamepadBusPresent ? "true" : "false") << ",\n"
            << "    \"clientDllAvailable\":" << (Report.GamepadClientDllAvailable ? "true" : "false") << ",\n"
            << "    \"name\":\"" << JsonEsc(Report.GamepadDriverName) << "\",\n"
            << "    \"nextStep\":\"" << JsonEsc(Report.GamepadNextStep) << "\"\n"
            << "  },\n";
        Out << "  \"displayTopology\":[\n";
        for (std::size_t I = 0; I < Report.DisplayTopology.size(); ++I)
        {
            const auto& D = Report.DisplayTopology[I];
            Out << "    {\"source\":\"" << JsonEsc(D.SourceDevice) << "\",\"friendly\":\""
                << JsonEsc(D.FriendlyName) << "\",\"adapter\":\"" << JsonEsc(D.AdapterInstance)
                << "\",\"width\":" << D.Width << ",\"height\":" << D.Height
                << ",\"refreshHz\":" << D.RefreshHz << ",\"rotation\":" << D.RotationDeg
                << ",\"active\":" << (D.Active ? "true" : "false")
                << ",\"primary\":" << (D.Primary ? "true" : "false")
                << ",\"virtual\":" << (D.IsVirtual ? "true" : "false") << "}"
                << (I + 1 < Report.DisplayTopology.size() ? "," : "") << "\n";
        }
        Out << "  ]\n";
        Out << "}\n";
        return Out.str();
    }

} // namespace lr::windows
