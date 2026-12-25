/**
 * @file BridgeState.hpp
 * @brief WorkspaceBridge 私有 PIMPL 状态、唤醒器与跨单元内部接口声明。
 */

#pragma once

#include "../../windows/runner/ReceiverClient.hpp"
#include "../../windows/runner/ReceiverView.hpp"
#include "../../windows/runner/WorkspaceBridge.hpp"
#include "Codec.hpp"

#include <platform/windows/Desktop.hpp>
#include <platform/windows/detail/FilePicker.hpp>
#include <platform/windows/detail/ReceiverInterface.hpp>
#include <platform/windows/detail/WorkspacePreferences.hpp>
#include <platform/windows/detail/WindowMaterial.hpp>
#include <platform/windows/detail/runtime/LanRoute.hpp>
#include <platform/phonecontrol/PhoneControl.hpp>
#include <platform/windows/DevicePreferences.hpp>
#include <platform/windows/Discovery.hpp>
#include <platform/windows/HostAudioControl.hpp>
#include <platform/windows/System.hpp>
#include <platform/windows/TailnetDiscovery.hpp>

#include <flutter/event_channel.h>
#include <flutter/method_channel.h>

#include <atomic>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

class SessionQualityWindow;

namespace workspace
{

    /** @brief 串流时，这些控件状态的变化须立即通知工作区。长文本另行比较，避免逐帧复制。 */
    inline auto VisibleControls(const lr::windows::DesktopState& Current)
    {
        const auto& Session = Current.Session;
        return std::tuple{
            Session.Phase, Session.Generation, Session.Display, Session.Displays.size(),
            Session.DisplayStreams.size(), Session.InputBlocked,
            Session.PrivacyBlank, Session.Recording, Session.AudioMuted, Session.File.Id, Session.File.Phase,
            Session.ClipboardPending, Session.ClipboardAllowed,
            Current.Accepting, Current.Adding, Current.Confirmation.has_value(),
            Current.Confirmation ? Current.Confirmation->Id : 0, Current.Peers.size(), Current.Terminals.size(),
            Current.TrustedLanDirectEnabled, Current.UnattendedAccessEnabled, Current.SecureDesktopEnabled,
            Current.AccessLocked, Current.AccessPasswordEnabled};
    }

    using Controls = decltype(VisibleControls(std::declval<const lr::windows::DesktopState&>()));

    inline constexpr UINT WorkspaceChanged = WM_APP + 0x152;
    inline constexpr UINT OpenFilePicker = WM_APP + 0x153;
    // 避开 WorkspaceBridge::FinishClosing (+0x154)、FlutterWindow::TrayMessage (+0x155) 与 ReceiverNetworkChanged (+0x156)。
    inline constexpr UINT RunWorkspaceTask = WM_APP + 0x157;
    static_assert(RunWorkspaceTask != WorkspaceBridge::FinishClosing &&
        RunWorkspaceTask != WorkspaceBridge::ReceiverNetworkChanged);
    inline constexpr UINT_PTR DiscoveryTimer = 0x4c52;
    inline constexpr UINT_PTR PairingCountdown = 0x4c53;
    inline constexpr UINT_PTR ConnectionDeadline = 0x4c54;
    inline constexpr UINT_PTR ReceptionRetry = 0x4c55;
    inline constexpr UINT_PTR ReceiverNetworkRefresh = 0x4c56;
    inline constexpr UINT_PTR ReceiverStatusPoll = 0x4c57;

    /** @brief 将后台回调合并为单条主窗口唤醒消息。 */
    class WorkspaceWake final
    {
    public:
        explicit WorkspaceWake(HWND TargetWindow) noexcept
            : Window_(TargetWindow)
        {
        }

        /** @brief 投递一次工作区刷新唤醒，已排队时跳过重复投递。 */
        auto Post() noexcept
            -> void
        {
            const auto Target = Window_.load();
            if (Target && !Pending_.exchange(true) && !PostMessageW(Target, WorkspaceChanged, 0, 0))
            {
                Pending_ = false;
            }
        }

        /** @brief 允许下一轮唤醒消息入队。 */
        auto AllowNext() noexcept
            -> void
        {
            Pending_ = false;
        }

        /** @brief 停止向主窗口投递唤醒消息。 */
        auto Stop() noexcept
            -> void
        {
            Window_ = nullptr;
        }

    private:
        std::atomic<HWND> Window_;
        std::atomic_bool Pending_{false};
    };

    /** @brief 当前或最近一次发起远控观看的目标描述。 */
    struct ViewerTarget
    {
        lr::Digest Peer;
        lr::Address Address;
        lr::windows::ConnectionOrigin Origin;
        std::optional<lr::Digest> AssistanceKey;
        std::string Name;
        lr::windows::runtime::ViewerPath Path = lr::windows::runtime::ViewerPath::Stored;
    };

} // namespace workspace

struct WorkspaceBridge::State
{
    /** @brief 正在进行中的自建中转连接码登记请求。 */
    struct RelayJoinRequest
    {
        lr::windows::InternetSettings Settings;
        std::future<std::string> Completion;
        std::unique_ptr<flutter::MethodResult<workspace::Value>> Result;
    };

    /** @brief 正在进行中的虚拟显示驱动管理员安装请求。 */
    struct VirtualInstallRequest
    {
        std::future<std::string> Completion;
        std::unique_ptr<flutter::MethodResult<workspace::Value>> Result;
    };

    /** @brief 封面和硬件查询分别保管自己的结果，只在主窗口线程交付。 */
    template<class T>
    struct DeviceRequest
    {
        lr::Digest Id;
        std::future<T> Completion;
        std::unique_ptr<flutter::MethodResult<workspace::Value>> Result;
        std::optional<lr::IPv4> ConfirmedRdp;
    };

    // --- 生命周期、发现与发布 (Bridge.cpp) ---
    explicit State(flutter::BinaryMessenger* Messenger, HWND Hwnd, bool InstalledWorker);
    ~State();

    auto Initialize()
        -> void;
    auto LoadPersistedSettings()
        -> void;
    auto StartMediaWarmup()
        -> void;
    [[nodiscard]] auto BuildDesktopOptions()
        -> lr::windows::DesktopOptions;
    [[nodiscard]] auto PollMachineReceiver()
        -> bool;
    /** @brief 按账号变更顺序同步接收代理。管道 I/O 在后台执行，确认成功前不能标记已同步。 */
    auto UpdateReceiverAccount() -> void;
    /** @brief 重读曾被锁定的偏好。只更新内存，不覆盖原件或自动开启监听。 */
    auto ReloadPreferences() -> void;
    auto UpdateInputPause()
        -> void;
    auto ShowReceiver(bool Visible, HWND Workspace = nullptr)
        -> void;
    auto RefreshDiscovery(const lr::windows::DesktopState& Current, bool Force = false, bool Sync = false)
        -> void;
    /** @brief 局域网在前。组网候选与广播缓存独立，退出组网或关闭设置立即丢弃。 */
    [[nodiscard]] auto NearbyDevices() const -> std::vector<lr::windows::DiscoveredDevice>;
    auto RefreshTailnet(const lr::windows::DesktopState& Current) -> void;
    /**
     * @brief 请求与交付时均核对当前工作区身份及其配对列表。
     * @param Id 远端设备指纹。
     * @param Current 当前服务的只读状态快照。
     * @return 当前用户仍有权读取此设备信息时返回 true。
     */
    [[nodiscard]] auto DeviceReadAllowed(const lr::Digest& Id, const lr::windows::DesktopState& Current,
        bool Wallpaper = false) const
        -> bool;
    /**
     * @brief 请求或取消硬件、壁纸、系统远程桌面的地址复核。
     * @param Call 主线程方法调用，系统远程桌面还须提供用户明确确认的地址。
     * @param Result 成功排队后由当前工作区接管，完成或取消时在主线程交付一次。
     * @throws std::runtime_error 参数、工作区身份或网络状态不允许查询。
     */
    auto HandleDeviceRead(const flutter::MethodCall<workspace::Value>& Call,
        std::unique_ptr<flutter::MethodResult<workspace::Value>>& Result)
        -> void;
    /** @brief 在提交和完成地址核验时都要求空闲、可信、同一地址且允许直连。 */
    auto CheckRdpTarget(const lr::Digest& Id, lr::IPv4 Address) const -> void;
    /**
     * @brief 在主线程以非阻塞方式提取结果，失去授权时丢弃迟到的响应。
     * @param Current 当前服务的只读状态快照。
     */
    auto FinishDeviceHardware(const lr::windows::DesktopState& Current)
        -> void;
    /** @brief 结束等待，通知服务关闭一次性通道，不影响远控会话。 */
    auto CancelDeviceHardware()
        -> void;
    auto CancelDeviceWallpaper() -> void;
    auto FinishDeviceWallpaper(const lr::windows::DesktopState& Current) -> void;
    auto Publish(bool Deadline = false)
        -> void;

    // --- 快照构建与会话详情格式化 (Snapshot.cpp) ---
    [[nodiscard]] auto WithMachineReceiver(lr::windows::DesktopState Current) const
        -> lr::windows::DesktopState;
    [[nodiscard]] auto LanPairingRestricted(const lr::windows::DesktopState& Current) const
        -> bool;
    [[nodiscard]] static auto FindNearby(const std::vector<lr::windows::DiscoveredDevice>& Devices,
        lr::Digest Id, std::optional<lr::Address> LegacyAddress = {})
        -> std::vector<lr::windows::DiscoveredDevice>::const_iterator;
    [[nodiscard]] auto Devices(const lr::windows::DesktopState& Current) const
        -> workspace::List;
    [[nodiscard]] auto WorkspaceSnapshot(const lr::windows::DesktopState& Current) const
        -> workspace::Value;
    [[nodiscard]] auto QualitySnapshot() const
        -> workspace::Value;
    [[nodiscard]] auto BuildSessionDetails() const
        -> std::wstring;

    // --- 设置持久化、外观、网络与虚拟屏操作 (SettingsOps.cpp) ---
    auto HandleAppearanceCall(const flutter::MethodCall<workspace::Value>& Call,
        std::unique_ptr<flutter::MethodResult<workspace::Value>>& Result)
        -> void;
    auto NotifySystemAppearanceChanged() noexcept
        -> void;
    auto RestoreReception(bool Refresh = false, bool NetworkChanged = false)
        -> void;
    auto UpdateKeepAwake(const lr::windows::DesktopState& Current)
        -> void;
    auto ConfigureHub(const workspace::Map& Args)
        -> void;
    auto SaveNetwork(lr::windows::InternetSettings Updated)
        -> void;
    auto JoinRelay(const workspace::Value* Payload,
        std::unique_ptr<flutter::MethodResult<workspace::Value>>& Result)
        -> void;
    auto FinishRelayJoin()
        -> void;
    auto InstallVirtualDisplay(std::unique_ptr<flutter::MethodResult<workspace::Value>>& Result)
        -> void;
    auto FinishVirtualInstall()
        -> void;
    auto ConfigureQuality(const workspace::Map& Args)
        -> void;
    auto SaveSessionUi(const lr::windows::SessionPreferences& NextPreferences) const
        -> void;
    auto ApplySessionPreferences(const workspace::Map& Args)
        -> void;
    auto SetHostAudio(bool Enabled)
        -> void;
    auto AllowVirtual(bool Enabled)
        -> void;
    auto ConfigureReception(const workspace::Map& Args)
        -> void;
    auto SetUnattendedAccess(const workspace::Map& Args)
        -> void;
    auto SetTrustedLanDirect(const workspace::Map& Args)
        -> void;
    auto UpdateDevicePreference(std::string_view Action, lr::Digest Id, const workspace::Map& Args)
        -> void;

    // --- 命令分发与机器管道翻译 (Commands.cpp) ---
    auto HandleWorkspaceCall(const flutter::MethodCall<workspace::Value>& Call,
        std::unique_ptr<flutter::MethodResult<workspace::Value>>& Result)
        -> void;
    [[nodiscard]] auto RequireStreaming(std::uint64_t Requested) const
        -> lr::windows::SessionInfo;
    [[nodiscard]] auto Command(std::string_view Action, const workspace::Value* Payload)
        -> bool;
    [[nodiscard]] auto MachineCommand(std::string_view Action, const workspace::Map& Args)
        -> bool;
    auto HandlePairingCommand(std::string_view Action, const workspace::Map& Args)
        -> void;
    auto HandleAccountCommand(std::string_view Action, const workspace::Map& Args)
        -> void;
    auto HandleAssistanceCommand(std::string_view Action, const workspace::Map& Args)
        -> void;
    auto HandleClipboardCommand(std::string_view Action, const workspace::Map& Args)
        -> void;
    auto HandleFileCommand(std::string_view Action, const workspace::Map& Args)
        -> void;
    auto HandleDeviceCommand(std::string_view Action, const workspace::Map& Args)
        -> void;

    // --- 模态文件选择与工作区唤醒 (FilePicker.cpp) ---
    auto ShowWorkspace()
        -> void;
    auto DismissFilePicker() noexcept
        -> void;
    [[nodiscard]] auto DeferCloseForFilePicker() noexcept
        -> bool;
    auto QueueFilePicker(const lr::windows::SessionInfo& Info, bool Receiving)
        -> void;
    auto OpenPendingFilePicker()
        -> void;

    // --- 主控会话窗口、拖放队列与画质/显示器子窗 (ViewerHost.cpp) ---
    auto ShowSessionTool(bool Displays)
        -> void;
    auto HandleSessionToolCommand(bool Displays, std::uint64_t OpenedGeneration, std::string_view Action,
        const workspace::Value* Payload)
        -> void;
    auto ApplySessionToolPane(bool Displays, HWND Pane, bool Restore)
        -> void;
    /** @brief 主窗口与独立屏幕共用的会话操作，不捕获显示器标识。 */
    [[nodiscard]] auto CommonViewerCallbacks()
        -> lr::windows::SessionCallbacks;
    auto StartViewer(const lr::Peer& Peer, lr::Address Address,
        lr::windows::ConnectionOrigin Origin = lr::windows::ConnectionOrigin::Paired,
        std::optional<lr::Digest> AssistanceKey = {},
        lr::windows::runtime::ViewerPath Path = lr::windows::runtime::ViewerPath::Stored)
        -> void;
    auto ConnectViewer(lr::Clock::time_point RequestedAt = lr::Clock::now())
        -> void;
    auto UpdateViewer(const lr::windows::DesktopState& Current, bool Deadline)
        -> void;
    auto EnqueueDroppedFile(std::filesystem::path Path)
        -> void;
    auto PumpDroppedFiles(const lr::windows::SessionInfo& Info)
        -> void;
    auto ApplyQuickQuality(std::optional<unsigned> FrameRate, std::optional<unsigned> Bitrate)
        -> void;
    auto CaptureViewerScreenshot()
        -> void;
    auto ToggleViewerRecording()
        -> void;
    auto ApplyTrueColor(bool Enabled)
        -> void;
    auto RegisterCursorWindow(lr::windows::SessionWindow* Target)
        -> void;
    auto UnregisterCursorWindow(lr::windows::SessionWindow* Target)
        -> void;
    auto DispatchRemoteCursor(lr::CursorShapeId Shape)
        -> void;
    auto PostWorkspaceTask(std::function<void()> Task)
        -> void;
    auto DrainWorkspaceTasks()
        -> void;

    // --- 多显示器内嵌切换、扩展虚拟屏与独立副窗 (MultiDisplay.cpp) ---
    [[nodiscard]] auto ResolveLocalRefresh()
        -> unsigned;
    auto CreateExtendedDisplayFromViewer()
        -> void;
    auto RemoveExtendedDisplayFromViewer(unsigned DisplayId = 0)
        -> void;
    auto SelectDisplayFromViewer(unsigned Display)
        -> void;
    auto OpenDetachedDisplay(unsigned DisplayId)
        -> void;
    auto CloseAllDetachedWindows()
        -> void;
    auto SyncEmbeddedParallelDesktops(const lr::windows::SessionInfo& Info)
        -> void;
    auto SyncDetachedWindows(const lr::windows::SessionInfo& Info)
        -> void;

    // --- 窗口句柄、通道与运行身份 ---
    HWND Window_;
    const bool Receiver_;
    const bool HasInstalledReceiver_;
    const bool InstalledReception_;
    const bool MachineAgent_;
    bool MachineIdentity_ = false;
    bool PersonalMode_ = false;
    bool OfferPersonalMode_ = false;
    std::future<std::optional<ReceiverStartup>> StartupPoll_;
    std::optional<ReceiverStartup> Startup_;
    std::future<std::optional<ReceiverSnapshot>> ReceiverPoll_;
    bool DiscardReceiverPoll_ = false;
    std::future<std::vector<lr::windows::Interface>> LanInterfacesPoll_;
    lr::Clock::time_point LastFlutterPush_{};
    workspace::Controls LastControls_{};
    std::string LastFlutterStatus_;
    std::string LastFlutterTransition_;
    std::optional<ReceiverSnapshot> Managed_;
    ReceiverView ReceiverPage_;
    std::uint64_t ShownConfirmation_ = 0;
    std::shared_ptr<workspace::WorkspaceWake> Wake_;
    flutter::MethodChannel<workspace::Value> Channel_;
    flutter::MethodChannel<workspace::Value> Appearance_;
    flutter::EventChannel<workspace::Value> Events_;
    std::unique_ptr<flutter::EventSink<workspace::Value>> Sink_;
    std::optional<workspace::Value> LastSnapshot_;

    // --- 配置、服务与异步操作 ---
    std::filesystem::path Profile_;
    lr::windows::PreferenceFile DeviceFile_;
    lr::windows::PreferenceFile SessionFile_;
    lr::windows::PreferenceFile AppearanceFile_;
    lr::windows::PreferenceFile NetworkFile_;
    bool NetworkUnavailable_ = false;
    std::string Machine_;
    lr::windows::InternetSettings Internet_;
    std::optional<RelayJoinRequest> RelayJoin_;
    std::optional<VirtualInstallRequest> VirtualInstall_;
    std::optional<DeviceRequest<lr::windows::DeviceHardwareResult>> DeviceHardware_;
    std::optional<DeviceRequest<std::optional<lr::Bytes>>> DeviceWallpaper_;
    lr::windows::DevicePreferences Preferences_;
    std::unique_ptr<lr::windows::DiscoveryService> Discovery_;
    std::unique_ptr<lr::windows::DesktopService> Service_;
    lr::windows::TailnetBrowser TailnetBrowser_;
    lr::windows::TailnetResponder TailnetResponder_;
    lr::windows::TailnetSnapshot Tailnet_;
    lr::phone::PhoneController PhoneControl_;

    // --- 会话窗口与多显示器状态 ---
    std::shared_ptr<std::atomic_bool> Alive_ = std::make_shared<std::atomic_bool>(true);
    std::mutex WorkspaceTaskMutex_;
    std::deque<std::function<void()>> WorkspaceTasks_;
    mutable std::mutex CachedDetailsMutex_;
    std::wstring CachedDetails_;
    std::mutex CursorWindowsMutex_;
    std::vector<lr::windows::SessionWindow*> CursorWindows_;
    std::unique_ptr<lr::windows::SessionWindow> Viewer_;
    std::map<unsigned, std::unique_ptr<lr::windows::SessionWindow>> DetachedWindows_;
    std::map<unsigned, std::shared_ptr<std::atomic<unsigned>>> DetachedTargetIds_;
    std::map<unsigned, std::unique_ptr<lr::windows::SessionWindow>> ClosingDetachedWindows_;
    std::set<unsigned> EmbeddedDisplays_;
    std::set<unsigned> ClosingEmbeddedDisplays_;
    std::set<unsigned> FailedEmbeddedDisplays_;
    std::uint64_t FailedEmbeddedGeneration_ = 0;
    unsigned PendingEmbeddedDisplay_ = 0;
    unsigned ResizingEmbeddedDisplay_ = 0;
    lr::Clock::time_point ResizingEmbeddedUntil_{};
    std::set<unsigned> KnownVirtualDisplayIds_;
    bool AutoSelectCreatedVirtual_ = false;
    std::map<unsigned, lr::Clock::time_point> ResizingDetachedUntil_;
    HMONITOR CachedLocalMonitor_ = nullptr;
    unsigned CachedLocalRefresh_ = 60u;
    bool VirtualInstallerAvailable_ = workspace::FindVirtualDriverFiles().has_value();
    bool BackdropActive_ = false;
    std::optional<bool> LastSystemTransparent_;
    std::optional<lr::windows::detail::WindowAccents> LastSystemAccents_;
    std::deque<std::filesystem::path> DroppedFiles_;
    bool DropOfferInFlight_ = false;
    lr::Clock::time_point DropOfferSentAt_{};
    std::unique_ptr<SessionQualityWindow> QualityWindow_;
    Microsoft::WRL::ComPtr<IFileDialog> FilePicker_;
    lr::windows::detail::FilePickerState Picker_;

    // --- 发现、接收与会话运行时状态 ---
    std::vector<lr::windows::Interface> Networks_;
    std::optional<lr::windows::ReceiverInterfacePreference> ReceptionPreference_;
    bool ReceptionPreferenceRead_ = false;
    lr::windows::ScopedSleepInhibitor KeepAwake_{false, false};
    bool NetworkRefreshPending_ = false;
    std::optional<lr::IPv4> Advertised_;
    std::optional<lr::windows::AccountTagDigest> AdvertisedAccountTag_;
    bool AdvertisedTrustedLanDirect_ = false;
    std::jthread MediaWarmup_;
    using AccountIdentity = std::pair<std::string, std::optional<lr::Digest>>;
    AccountIdentity SyncedAccount_;
    AccountIdentity SendingAccount_;
    std::future<bool> AccountDelivery_;
    std::string ExplicitAccount_;
    bool SignOutRequested_ = false;
    bool AccountSyncPending_ = false;
    lr::Clock::time_point NextAccountRetry_{};
    lr::Clock::time_point NextDiscovery_{};
    lr::Clock::time_point ViewerStarted_{};
    std::optional<workspace::ViewerTarget> Target_;
    std::uint64_t ClipboardPreviewGeneration_ = 0;
    DWORD ClipboardSequence_ = 0;
    std::string ClipboardPreview_;
    lr::VideoConfig DefaultQuality_ = lr::AutomaticVideo;
    lr::VideoConfig Quality_ = lr::AutomaticVideo;
    lr::QualityPolicy DefaultPolicy_ = lr::AutomaticQuality;
    lr::QualityPolicy QualityPolicy_ = lr::AutomaticQuality;
    std::string LocalStatus_;
    bool FileReceiving_ = true;
    bool ReportAllowed_ = false;
    std::uint64_t SeenFile_ = 0;
    std::uint64_t SeenFileGeneration_ = 0;
    std::uint64_t OpenedFileSession_ = 0;
    std::jthread MachineDownload_;
    std::shared_ptr<std::atomic_int> DownloadResult_ = std::make_shared<std::atomic_int>(0);
    std::string OpenPanel_;
    std::int64_t PanelRevision_ = 0;
    std::atomic<std::uint64_t> Generation_{0};
    std::uint64_t ClipboardRevision_ = 0;
    std::wstring ClipboardNotice_;
    lr::Clock::time_point ClipboardNoticeUntil_{};
    bool HostAudio_ = true;
    bool MuteHostAudio_ = false;
    std::uint16_t GamepadDeadzone_ = 0;
    bool DarkMode_ = false;
    bool LocalAv1_ = false;
    bool ToolShowsDisplays_ = false;
    lr::windows::SessionPreferences SessionUi_;
    bool VirtualAllowed_ = true;
    bool ScreenModesAllowed_ = true;
    bool ScreenScalingAllowed_ = true;
    lr::DisplayStatus VirtualStatus_ = lr::DisplayStatus::DriverMissing;
    bool FlutterDialog_ = false;
    bool Countdown_ = false;
    bool SeenViewer_ = false;
    bool Closing_ = false;
    bool ViewerEnded_ = false;
};
