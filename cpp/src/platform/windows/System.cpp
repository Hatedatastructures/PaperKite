#include <platform/windows/System.hpp>
#include <platform/windows/detail/AdapterPolicy.hpp>

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <netfw.h>
#include <netlistmgr.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <mutex>
#include <span>
#include <utility>
#include <vector>

namespace lr::windows
{
    namespace
    {

        struct AdapterNetworkFlags
        {
            std::vector<GUID> BlockedInbound;
            std::vector<GUID> PrivateOrDomain;
        };

        AdapterNetworkFlags QueryAdapterNetworkFlags(bool CheckInboundFirewall)
        {
            using Microsoft::WRL::ComPtr;
            AdapterNetworkFlags Flags;
            ComPtr<INetworkListManager> Manager;
            ComPtr<IEnumNetworkConnections> Connections;
            if (FAILED(CoCreateInstance(CLSID_NetworkListManager, nullptr, CLSCTX_ALL,
                    IID_PPV_ARGS(Manager.GetAddressOf()))) ||
                FAILED(Manager->GetNetworkConnections(Connections.GetAddressOf())))
                return Flags;

            ComPtr<INetFwPolicy2> Firewall;
            if (CheckInboundFirewall)
            {
                (void)CoCreateInstance(__uuidof(NetFwPolicy2), nullptr, CLSCTX_INPROC_SERVER,
                    IID_PPV_ARGS(Firewall.GetAddressOf()));
            }

            ComPtr<INetworkConnection> Connection;
            while (Connections->Next(1, Connection.ReleaseAndGetAddressOf(), nullptr) == S_OK)
            {
                ComPtr<INetwork> Network;
                NLM_NETWORK_CATEGORY Category{};
                GUID Adapter{};
                if (FAILED(Connection->GetAdapterId(&Adapter)) ||
                    FAILED(Connection->GetNetwork(Network.GetAddressOf())) ||
                    FAILED(Network->GetCategory(&Category)))
                    continue;

                if (Category == NLM_NETWORK_CATEGORY_PRIVATE ||
                    Category == NLM_NETWORK_CATEGORY_DOMAIN_AUTHENTICATED)
                {
                    Flags.PrivateOrDomain.push_back(Adapter);
                }
                if (!Firewall)
                    continue;

                auto Profile = NET_FW_PROFILE2_PRIVATE;
                if (Category == NLM_NETWORK_CATEGORY_PUBLIC)
                    Profile = NET_FW_PROFILE2_PUBLIC;
                else if (Category == NLM_NETWORK_CATEGORY_DOMAIN_AUTHENTICATED)
                    Profile = NET_FW_PROFILE2_DOMAIN;

                VARIANT_BOOL Enabled = VARIANT_FALSE;
                VARIANT_BOOL Blocked = VARIANT_FALSE;
                if (SUCCEEDED(Firewall->get_FirewallEnabled(Profile, &Enabled)) && Enabled == VARIANT_TRUE &&
                    SUCCEEDED(Firewall->get_BlockAllInboundTraffic(Profile, &Blocked)) && Blocked == VARIANT_TRUE)
                {
                    Flags.BlockedInbound.push_back(Adapter);
                }
            }
            return Flags;
        }

        bool ContainsAnyLowerToken(const wchar_t* Raw, std::span<const std::wstring_view> Tokens)
        {
            if (!Raw || !*Raw)
                return false;
            std::wstring Lower(Raw);
            for (auto& Ch : Lower)
            {
                if (Ch >= L'A' && Ch <= L'Z')
                    Ch = static_cast<wchar_t>(Ch + (L'a' - L'A'));
            }
            for (const auto Token : Tokens)
            {
                if (Lower.find(Token) != std::wstring::npos)
                    return true;
            }
            return false;
        }

        bool IsSecondaryOrTetherAdapter(const wchar_t* Description, const wchar_t* FriendlyName)
        {
            static constexpr std::wstring_view Tokens[] = {
                L"remote ndis", L"rndis", L"usb", L"tether", L"cellular", L"mobile broadband",
                L"hyper-v", L"wsl", L"vmware", L"virtualbox", L"bluetooth", L"tap-windows"
            };
            // 降权手机 USB 共享网络 (Remote NDIS) 与本地虚拟化桥接网卡，防止其抢占真实家庭/办公局域网主网卡。
            return ContainsAnyLowerToken(Description, Tokens) ||
                ContainsAnyLowerToken(FriendlyName, Tokens);
        }

    } // namespace

    std::string Utf8(std::wstring_view Text)
    {
        if (Text.empty())
            return {};
        const auto Length = static_cast<int>(Text.size());
        const int Size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, Text.data(), Length, nullptr, 0,
            nullptr, nullptr);
        if (Size <= 0)
            return {};
        std::string Result(static_cast<std::size_t>(Size), '\0');
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, Text.data(), Length, Result.data(), Size, nullptr,
            nullptr);
        return Result;
    }

    std::wstring Wide(std::string_view Text)
    {
        if (Text.empty())
            return {};
        const auto Length = static_cast<int>(Text.size());
        const int Size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, Text.data(), Length, nullptr, 0);
        if (Size <= 0)
            return {};
        std::wstring Result(static_cast<std::size_t>(Size), L'\0');
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, Text.data(), Length, Result.data(), Size);
        return Result;
    }

    std::string ComputerName()
    {
        wchar_t Name[MAX_COMPUTERNAME_LENGTH + 1]{};
        DWORD Size = static_cast<DWORD>(std::size(Name));
        if (!GetComputerNameW(Name, &Size))
            return "Windows";
        return CleanName(Utf8(std::wstring_view(Name, Size)));
    }

    bool Interface::Allows(IPv4 Peer) const
    {
        if (Index == 0)
            return Address.Value == 0x7f000001 && Peer == Address;
        if (!Peer.IsLocalRange() || Peer == Address)
            return false;
        // 只对已识别的组网点对点接口处理 /32，调用方仍须核对系统最佳路由的源地址和接口。
        if (Prefix == 32)
        {
            if (!Mesh)
                return false;
            if ((Address.Value >> 22) == 0x191 && (Peer.Value >> 22) == 0x191)
                return true;
            return Address.SharesPrefix(Peer, 16);
        }
        if (!Address.SharesPrefix(Peer, Prefix))
            return false;
        if (Prefix < 31)
        {
            const auto HostMask = (std::uint32_t{1} << (32 - Prefix)) - 1;
            const auto HostPart = Peer.Value & HostMask;
            if (HostPart == 0 || HostPart == HostMask)
                return false;
        }
        return true;
    }

    std::vector<Interface> LanInterfaces(bool CheckInboundFirewall)
    {
        constexpr auto Flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
        ULONG Size = 16384;
        std::vector<std::uint8_t> Storage(Size);
        DWORD Status = ERROR_BUFFER_OVERFLOW;
        for (int Attempt = 0; Attempt < 3 && Status == ERROR_BUFFER_OVERFLOW; ++Attempt)
        {
            Storage.resize(Size);
            Status = GetAdaptersAddresses(AF_INET, Flags, nullptr,
                reinterpret_cast<IP_ADAPTER_ADDRESSES*>(Storage.data()), &Size);
        }
        if (Status != NO_ERROR)
            return {};
        const auto NetFlags = QueryAdapterNetworkFlags(CheckInboundFirewall);
        struct RankedInterface
        {
            Interface Entry;
            int Rank = 0;
        };
        std::vector<RankedInterface> Ranked;
        for (auto* Adapter = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(Storage.data()); Adapter;
            Adapter = Adapter->Next)
        {
            const bool PhysicalIfType =
                Adapter->IfType == IF_TYPE_ETHERNET_CSMACD || Adapter->IfType == IF_TYPE_IEEE80211;
            const bool TunnelIfType =
                Adapter->IfType == IF_TYPE_PROP_VIRTUAL || Adapter->IfType == IF_TYPE_TUNNEL ||
                Adapter->IfType == IF_TYPE_PPP;
            if (Adapter->OperStatus != IfOperStatusUp || (!PhysicalIfType && !TunnelIfType))
                continue;
            MIB_IF_ROW2 Record{};
            Record.InterfaceLuid = Adapter->Luid;
            if (GetIfEntry2(&Record) != NO_ERROR)
                continue;
            const bool IsHardware = Record.InterfaceAndOperStatusFlags.HardwareInterface != FALSE;
            const auto Kind = detail::ClassifyAdapter(IsHardware && PhysicalIfType,
                Adapter->Description, Adapter->FriendlyName);
            const bool IsMeshVpn = Kind == detail::AdapterKind::Mesh;
            if (Kind == detail::AdapterKind::Excluded)
                continue;
            static constexpr std::wstring_view TailNames[]{L"tailscale"};
            const bool IsTailscale = IsMeshVpn && !IsHardware &&
                (ContainsAnyLowerToken(Adapter->Description, TailNames) ||
                    ContainsAnyLowerToken(Adapter->FriendlyName, TailNames));
            const auto InboundFirewallBlocked = std::ranges::any_of(NetFlags.BlockedInbound,
                [&](const GUID& Id) { return IsEqualGUID(Id, Record.InterfaceGuid); });
            const auto IsPrivateOrDomain = std::ranges::any_of(NetFlags.PrivateOrDomain,
                [&](const GUID& Id) { return IsEqualGUID(Id, Record.InterfaceGuid); });
            const auto IsSecondary = IsSecondaryOrTetherAdapter(Adapter->Description, Adapter->FriendlyName);
            const auto IsWired = Adapter->IfType == IF_TYPE_ETHERNET_CSMACD;
            // 物理有线/Wi-Fi 优先，Tailscale/WireGuard/ZeroTier 组网隧道 (+25) 次之，USB 共享/WSL (+40) 最低。
            const int Rank = (InboundFirewallBlocked ? 100 : 0) + (IsSecondary ? 40 : 0) +
                (IsMeshVpn ? 25 : 0) + (IsPrivateOrDomain ? 0 : 10) + (IsWired ? 0 : 2);
            for (auto* Address = Adapter->FirstUnicastAddress; Address; Address = Address->Next)
            {
                if (!Address->Address.lpSockaddr || Address->Address.lpSockaddr->sa_family != AF_INET ||
                    Address->DadState != IpDadStatePreferred || !Address->OnLinkPrefixLength ||
                    Address->OnLinkPrefixLength > 32)
                    continue;
                const auto* Ipv4 = reinterpret_cast<const sockaddr_in*>(Address->Address.lpSockaddr);
                IPv4 Ip{ntohl(Ipv4->sin_addr.S_un.S_addr)};
                if (Address->OnLinkPrefixLength == 32 && !IsMeshVpn)
                    continue;
                if (Ip.IsLocalRange())
                {
                    Ranked.push_back({{Ip, Address->OnLinkPrefixLength, Adapter->IfIndex,
                        Utf8(Adapter->FriendlyName ? Adapter->FriendlyName : L"LAN"),
                        InboundFirewallBlocked, IsMeshVpn, IsTailscale && (Ip.Value >> 22) == 0x191},
                        Rank});
                }
            }
        }
        std::stable_sort(Ranked.begin(), Ranked.end(),
            [](const RankedInterface& A, const RankedInterface& B) { return A.Rank < B.Rank; });
        std::vector<Interface> Result;
        Result.reserve(Ranked.size());
        for (auto& Item : Ranked)
            Result.push_back(std::move(Item.Entry));
        return Result;
    }

    namespace
    {
        struct LinkRoute
        {
            unsigned Index;
            IPv4 Source;
        };

        [[nodiscard]] auto BestLinkRoute(IPv4 Peer) noexcept
            -> std::optional<LinkRoute>
        {
            SOCKADDR_INET Target{};
            Target.Ipv4.sin_family = AF_INET;
            Target.Ipv4.sin_addr.S_un.S_addr = htonl(Peer.Value);
            MIB_IPFORWARD_ROW2 Route{};
            SOCKADDR_INET Source{};
            if (GetBestRoute2(nullptr, 0, nullptr, &Target, 0, &Route, &Source) != NO_ERROR ||
                Route.NextHop.si_family != AF_INET || Route.NextHop.Ipv4.sin_addr.S_un.S_addr != 0 ||
                Source.si_family != AF_INET)
            {
                return {};
            }
            return LinkRoute{Route.InterfaceIndex, IPv4{ntohl(Source.Ipv4.sin_addr.S_un.S_addr)}};
        }
    } // namespace

    auto RouteMatches(const Interface& Network, IPv4 Peer) noexcept
        -> bool
    {
        const auto Route = BestLinkRoute(Peer);
        return Route && Network.Index == Route->Index && Network.Address == Route->Source &&
            Network.Allows(Peer);
    }

    std::optional<Interface> RouteTo(IPv4 Peer)
    {
        const auto Route = BestLinkRoute(Peer);
        if (!Route)
        {
            return {};
        }
        for (const auto& Network : LanInterfaces())
        {
            if (Network.Index == Route->Index && Network.Address == Route->Source && Network.Allows(Peer))
            {
                return Network;
            }
        }
        return {};
    }

    std::filesystem::path AppDataDirectory()
    {
        const auto Size = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
        if (Size == 0)
            throw std::runtime_error("LOCALAPPDATA is unavailable");
        std::wstring Path(Size, L'\0');
        const auto Written = GetEnvironmentVariableW(L"LOCALAPPDATA", Path.data(), Size);
        if (!Written || Written >= Size)
            throw std::runtime_error("LOCALAPPDATA changed during startup");
        Path.resize(Written);
        return std::filesystem::path(Path) / L"LanRemote";
    }

    auto ReadActiveDesktop() -> ActiveDesktop
    {
        const auto Desktop = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
        if (!Desktop)
        {
            return ActiveDesktop::Unavailable;
        }
        wchar_t Name[64]{};
        const auto Available = GetUserObjectInformationW(Desktop, UOI_NAME, Name, sizeof(Name), nullptr);
        CloseDesktop(Desktop);
        if (Available)
        {
            const std::wstring_view DesktopName(Name);
            if (DesktopName == L"Default")
            {
                return ActiveDesktop::Default;
            }
            if (DesktopName == L"Winlogon")
            {
                return ActiveDesktop::Winlogon;
            }
        }
        return ActiveDesktop::Unavailable;
    }

    auto InputDesktopIsDefault() -> bool
    {
        return ReadActiveDesktop() == ActiveDesktop::Default;
    }

    bool UserDesktopActive()
    {
        // 热路径每次鼠标移动都会校验当前输入桌面；20ms 单调时钟缓存把每秒 1000+ 次内核对象开关压到 <=50 次。
        static std::atomic<std::int64_t> CachedTick{0};
        static std::atomic<bool> CachedResult{true};
        const auto NowTick = static_cast<std::int64_t>(GetTickCount64());
        const auto LastTick = CachedTick.load(std::memory_order_relaxed);
        if (LastTick != 0 && (NowTick - LastTick) >= 0 && (NowTick - LastTick) < 20)
        {
            return CachedResult.load(std::memory_order_relaxed);
        }
        const auto Active = InputDesktopIsDefault();
        CachedResult.store(Active, std::memory_order_relaxed);
        CachedTick.store(NowTick, std::memory_order_relaxed);
        return Active;
    }

    ScopedSleepInhibitor::ScopedSleepInhibitor(bool Enable, bool KeepDisplayOn) noexcept
    {
        if (!Enable)
        {
            return;
        }
        REASON_CONTEXT Context{};
        Context.Version = POWER_REQUEST_CONTEXT_VERSION;
        Context.Flags = POWER_REQUEST_CONTEXT_SIMPLE_STRING;
        Context.Reason.SimpleReasonString = const_cast<wchar_t*>(
            KeepDisplayOn ? L"PaperKite active remote desktop session"
                          : L"PaperKite unattended remote access");
        HANDLE Req = PowerCreateRequest(&Context);
        if (Req != INVALID_HANDLE_VALUE && Req != nullptr)
        {
            const BOOL SysOk = PowerSetRequest(Req, PowerRequestSystemRequired);
            const BOOL DispOk = !KeepDisplayOn || PowerSetRequest(Req, PowerRequestDisplayRequired);
            if (SysOk && DispOk)
            {
                PowerRequest_ = Req;
                KeepDisplayOn_ = KeepDisplayOn;
                Active_ = true;
                return;
            }
            if (DispOk && KeepDisplayOn)
            {
                (void)PowerClearRequest(Req, PowerRequestDisplayRequired);
            }
            if (SysOk)
            {
                (void)PowerClearRequest(Req, PowerRequestSystemRequired);
            }
            CloseHandle(Req);
        }
        const DWORD Flags = ES_CONTINUOUS | ES_SYSTEM_REQUIRED |
            (KeepDisplayOn ? ES_DISPLAY_REQUIRED : 0u);
        Active_ = SetThreadExecutionState(Flags) != 0;
        KeepDisplayOn_ = Active_ && KeepDisplayOn;
    }

    void ScopedSleepInhibitor::Release() noexcept
    {
        if (PowerRequest_ != nullptr)
        {
            auto* Req = static_cast<HANDLE>(PowerRequest_);
            if (KeepDisplayOn_)
            {
                (void)PowerClearRequest(Req, PowerRequestDisplayRequired);
            }
            (void)PowerClearRequest(Req, PowerRequestSystemRequired);
            CloseHandle(Req);
            PowerRequest_ = nullptr;
        }
        else if (Active_)
        {
            (void)SetThreadExecutionState(ES_CONTINUOUS);
        }
        KeepDisplayOn_ = false;
        Active_ = false;
    }

    ScopedSleepInhibitor::~ScopedSleepInhibitor() noexcept
    {
        Release();
    }

    ScopedSleepInhibitor::ScopedSleepInhibitor(ScopedSleepInhibitor&& Other) noexcept
        : PowerRequest_(std::exchange(Other.PowerRequest_, nullptr)),
          KeepDisplayOn_(std::exchange(Other.KeepDisplayOn_, false)),
          Active_(std::exchange(Other.Active_, false))
    {
    }

    ScopedSleepInhibitor& ScopedSleepInhibitor::operator=(ScopedSleepInhibitor&& Other) noexcept
    {
        if (this != &Other)
        {
            Release();
            PowerRequest_ = std::exchange(Other.PowerRequest_, nullptr);
            KeepDisplayOn_ = std::exchange(Other.KeepDisplayOn_, false);
            Active_ = std::exchange(Other.Active_, false);
        }
        return *this;
    }

    namespace
    {
        constexpr std::array<DWORD, 14> StandardCursorIds{{
            32512u, // OCR_NORMAL (IDC_ARROW)
            32513u, // OCR_IBEAM
            32514u, // OCR_WAIT
            32515u, // OCR_CROSS
            32516u, // OCR_UP
            32642u, // OCR_SIZENWSE
            32643u, // OCR_SIZENESW
            32644u, // OCR_SIZEWE
            32645u, // OCR_SIZENS
            32646u, // OCR_SIZEALL
            32648u, // OCR_NO
            32649u, // OCR_HAND
            32650u, // OCR_APPSTARTING
            32651u, // OCR_HELP
        }};

        std::atomic<int> HiddenCursorGuardCount{0};
        std::once_flag CursorExitHookOnce;

        [[nodiscard]] auto IsLocalSystem() noexcept -> bool
        {
            HANDLE Token = nullptr;
            if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &Token))
            {
                return false;
            }
            std::uint8_t Buffer[SECURITY_MAX_SID_SIZE + sizeof(TOKEN_USER)]{};
            DWORD Needed = 0;
            const bool Ok = GetTokenInformation(Token, TokenUser, Buffer, sizeof(Buffer), &Needed) != FALSE;
            CloseHandle(Token);
            if (!Ok)
            {
                return false;
            }
            const auto* Info = reinterpret_cast<const TOKEN_USER*>(Buffer);
            return Info->User.Sid && IsWellKnownSid(Info->User.Sid, WinLocalSystemSid) != FALSE;
        }

        void RestoreActiveUserSystemCursors() noexcept
        {
            if (IsLocalSystem())
            {
                HMODULE Wts = LoadLibraryExW(L"wtsapi32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
                if (Wts)
                {
                    using WtsQueryUserTokenFn = BOOL(WINAPI*)(DWORD, PHANDLE);
                    const auto QueryUserToken = reinterpret_cast<WtsQueryUserTokenFn>(
                        GetProcAddress(Wts, "WTSQueryUserToken"));
                    const DWORD SessionId = WTSGetActiveConsoleSessionId();
                    if (QueryUserToken && SessionId != 0xFFFFFFFFu)
                    {
                        HANDLE UserToken = nullptr;
                        if (QueryUserToken(SessionId, &UserToken) && UserToken)
                        {
                            if (ImpersonateLoggedOnUser(UserToken))
                            {
                                (void)SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
                                (void)RevertToSelf();
                                CloseHandle(UserToken);
                                FreeLibrary(Wts);
                                return;
                            }
                            CloseHandle(UserToken);
                        }
                    }
                    FreeLibrary(Wts);
                }
            }
            (void)SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
        }

        void RestoreCursorsOnProcessExit() noexcept
        {
            if (HiddenCursorGuardCount.load(std::memory_order_acquire) > 0)
            {
                RestoreActiveUserSystemCursors();
            }
        }

        [[nodiscard]] auto MakeTransparentCursor() noexcept -> HCURSOR
        {
            int W = GetSystemMetrics(SM_CXCURSOR);
            int H = GetSystemMetrics(SM_CYCURSOR);
            if (W <= 0 || W > 64 || (W % 8) != 0)
            {
                W = 32;
            }
            if (H <= 0 || H > 64)
            {
                H = 32;
            }
            const std::size_t Bytes = static_cast<std::size_t>(W / 8) * static_cast<std::size_t>(H);
            std::vector<BYTE> AndMask(Bytes, 0xFFu);
            std::vector<BYTE> XorMask(Bytes, 0x00u);
            return CreateCursor(nullptr, 0, 0, W, H, AndMask.data(), XorMask.data());
        }
    } // namespace

    auto RecoverHiddenHostCursors(const std::filesystem::path& SentinelPath) noexcept -> void
    {
        std::error_code Ec;
        if (SentinelPath.empty() || !std::filesystem::exists(SentinelPath, Ec) || Ec)
        {
            return;
        }
        RestoreActiveUserSystemCursors();
        (void)std::filesystem::remove(SentinelPath, Ec);
    }

    ScopedHostCursorHider::ScopedHostCursorHider(std::filesystem::path SentinelPath) noexcept
        : SentinelPath_(std::move(SentinelPath))
    {
    }

    ScopedHostCursorHider::~ScopedHostCursorHider() noexcept
    {
        Restore();
    }

    ScopedHostCursorHider::ScopedHostCursorHider(ScopedHostCursorHider&& Other) noexcept
        : SentinelPath_(std::move(Other.SentinelPath_)),
          Hidden_(std::exchange(Other.Hidden_, false))
    {
    }

    ScopedHostCursorHider& ScopedHostCursorHider::operator=(ScopedHostCursorHider&& Other) noexcept
    {
        if (this != &Other)
        {
            Restore();
            SentinelPath_ = std::move(Other.SentinelPath_);
            Hidden_ = std::exchange(Other.Hidden_, false);
        }
        return *this;
    }

    auto ScopedHostCursorHider::SetHidden(bool Hide) noexcept -> bool
    {
        if (Hide == Hidden_)
        {
            return true;
        }
        if (!Hide)
        {
            Restore();
            return true;
        }
        if (!UserDesktopActive())
        {
            return false;
        }
        if (!SentinelPath_.empty())
        {
            HANDLE Flag = CreateFileW(SentinelPath_.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (Flag != INVALID_HANDLE_VALUE)
            {
                CloseHandle(Flag);
            }
        }
        bool AnyReplaced = false;
        for (std::size_t I = 0; I < StandardCursorIds.size(); ++I)
        {
            HCURSOR Blank = MakeTransparentCursor();
            if (!Blank)
            {
                continue;
            }
            if (SetSystemCursor(Blank, StandardCursorIds[I]))
            {
                AnyReplaced = true;
            }
            else
            {
                DestroyCursor(Blank);
            }
        }
        if (!AnyReplaced)
        {
            std::error_code Ec;
            if (!SentinelPath_.empty())
            {
                (void)std::filesystem::remove(SentinelPath_, Ec);
            }
            return false;
        }
        std::call_once(CursorExitHookOnce, [] { (void)std::atexit(RestoreCursorsOnProcessExit); });
        HiddenCursorGuardCount.fetch_add(1, std::memory_order_acq_rel);
        Hidden_ = true;
        return true;
    }

    void ScopedHostCursorHider::Restore() noexcept
    {
        if (!Hidden_)
        {
            return;
        }
        Hidden_ = false;
        HiddenCursorGuardCount.fetch_sub(1, std::memory_order_acq_rel);
        RestoreActiveUserSystemCursors();
        std::error_code Ec;
        if (!SentinelPath_.empty())
        {
            (void)std::filesystem::remove(SentinelPath_, Ec);
        }
    }

    auto SetPortableAutoStart(bool Enabled, const std::filesystem::path& Executable)
        -> bool
    {
        constexpr wchar_t SubKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
        constexpr wchar_t ValueName[] = L"PaperKitePortable";
        HKEY Key = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, SubKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &Key,
                nullptr) != ERROR_SUCCESS)
        {
            return false;
        }
        LSTATUS Status = ERROR_SUCCESS;
        if (Enabled)
        {
            const std::wstring Cmd = L"\"" + Executable.wstring() + L"\" --auto-run";
            Status = RegSetValueExW(Key, ValueName, 0, REG_SZ,
                reinterpret_cast<const BYTE*>(Cmd.c_str()),
                static_cast<DWORD>((Cmd.size() + 1) * sizeof(wchar_t)));
        }
        else
        {
            Status = RegDeleteValueW(Key, ValueName);
            if (Status == ERROR_FILE_NOT_FOUND)
            {
                Status = ERROR_SUCCESS;
            }
        }
        RegCloseKey(Key);
        return Status == ERROR_SUCCESS;
    }

    auto QueryPortableAutoStart()
        -> bool
    {
        constexpr wchar_t SubKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
        constexpr wchar_t ValueName[] = L"PaperKitePortable";
        DWORD Type = 0;
        DWORD Size = 0;
        return RegGetValueW(HKEY_CURRENT_USER, SubKey, ValueName, RRF_RT_REG_SZ, &Type, nullptr,
                   &Size) == ERROR_SUCCESS &&
            Size > sizeof(wchar_t);
    }

} // namespace lr::windows
