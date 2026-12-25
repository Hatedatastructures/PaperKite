#pragma once

#include <base/FileProgress.hpp>
#include <base/Quality.hpp>
#include <media/Endpoint.hpp>
#include <platform/windows/Clipboard.hpp>
#include <platform/windows/ConnectionInfo.hpp>
#include <platform/windows/Display.hpp>
#include <platform/windows/Network.hpp>
#include <platform/windows/HostAudioControl.hpp>
#include <platform/windows/System.hpp>
#include <network/signaling/HubWorkspace.hpp>
#include <runtime/terminal/TerminalHost.hpp>

#include <functional>
#include <future>

namespace lr::windows
{

    class ReceiverFiles;
    enum class ConnectionOrigin
    {
        Paired,
        Account,
        Assistance
    };
    enum class PairingFormat
    {
        Legacy,
        NumericPreferred
    };

    /** @brief 当前批准或活动会话可以使用的功能。 */
    enum class SessionTool
    {
        Desktop,
        Files,
        Terminal,
        View,
        ClipboardRead,
        ClipboardWrite
    };

    struct Confirmation
    {
        std::uint64_t Id;
        bool Pairing;
        Peer Peer;
        ConnectionOrigin Origin = ConnectionOrigin::Paired;
        SessionTool Tool = SessionTool::Desktop;
        /** @brief 在本机批准前显示的项目目录。 */
        std::string Directory;
    };

    struct ExtensionAttempt
    {
        DisplayCommand Mode;
        bool Confirmed = false;
    };

    struct DisplayStreamInfo
    {
        unsigned Id = 0;
        media::Stats Video{};
        std::string Error;
    };

    struct SessionInfo
    {
        Phase Phase = Phase::Disconnected;
        std::uint64_t Generation = 0;
        bool Hosting = false;
        bool WirelessDisplay = false;
        SessionTool Tool = SessionTool::Desktop;
        bool SignalingViaHub = false;
        bool Proxied = false;
        ConnectionOrigin Origin = ConnectionOrigin::Paired;
        /** @brief 独立文件会话跟踪的远端证书指纹；非文件会话为空。 */
        std::optional<Digest> FilePeer;
        std::string Peer;
        std::string Encoder;
        media::Stats Video;
        unsigned TargetKbps = 0;
        unsigned TargetFps = 0;
        unsigned MediaBufferMs = 0;
        double SendFps = 0;
        double ReceiveFps = 0;
        double BitrateKbps = 0;
        double SignalingRttMs = 0;
        double InputRttMs = -1;
        bool FastInputActive = false;
        bool VoiceUplinkActive = false;
        bool FullFps = false;
        bool FullBitrate = false;
        bool DamageSupported = false;
        std::string VoiceOutputDevice;
        std::optional<std::int64_t> FirstVideoMs;
        unsigned ControlConnections = 0;

        struct
        {
            std::int64_t Authenticated = -1, HostReady = -1, ReceiverReady = -1, AnswerSent = -1;
        } SetupMs;

        bool InputBlocked = false;
        bool InputCovered = false;
        bool InputPaused = false;
        bool InputIntegrityBlocked = false;
        std::optional<bool> ManagedReceiverInput;
        std::uint64_t InputMoves = 0, InputButtons = 0;
        bool MediaRecovering = false;
        bool DisplayStreamsSupported = false;
        std::vector<DisplayStreamInfo> DisplayStreams;
        std::vector<unsigned> ClosedDisplayStreams;
        std::optional<ScreenModes> ScreenModeOptions;
        std::optional<ScreenScales> ScreenScaleOptions;
        std::map<unsigned, ScreenModes> DisplayScreenModes;
        std::map<unsigned, ScreenScales> DisplayScreenScales;
        bool ScreenModeChanged = false;
        bool RelativePointer = false;
        bool SasAvailable = false;
        VideoConfig Requested;
        VideoConfig ConfiguredVideo;
        QualityPolicy ConfiguredPolicy;
        unsigned EncoderLimitKbps = 0;
        unsigned AvailableKbps = 0;
        MediaRoute Route = MediaRoute::Lan;
        bool LocalQualityPath = false;
        unsigned TurnUdpPort = 0;
        VideoColor Color = VideoColor::Sdr;
        bool ToneMapped = false;
        bool HdrOutput = false;
        bool ClipboardSupported = false;
        bool ClipboardAllowed = false;
        bool ClipboardPending = false;
        bool ClipboardSync = false;
        std::optional<ClipboardResult> ClipboardResult;
        std::uint64_t ClipboardRevision = 0;
        bool AudioShared = false;
        bool AudioMuted = false;
        HostMuteIsolationStatus HostAudioIsolation = HostMuteIsolationStatus::Disabled;
        std::uint64_t AudioHotplugCount = 0;
        std::uint8_t GamepadMask = 0;
        bool PrivacyBlank = false;
        bool Recording = false;
        unsigned Display = 0;
        unsigned SourceWidth = 0, SourceHeight = 0;

        struct
        {
            unsigned Width = 0, Height = 0;
            std::uint64_t Frames = 0;
            double Fps = 0;
        } Capture;

        unsigned SourceRefresh = 0;
        bool SourceHdr = false;
        std::optional<bool> HostAv1;
        std::string VideoTransition;
        std::shared_ptr<const media::VideoStill> TransitionStill;
        std::optional<std::int64_t> VideoChangeMs;
        bool ManagedDisplays = false;
        bool DisplayCommandPending = false;
        std::optional<DisplayInventory> DisplayDevices;
        std::vector<ExtensionAttempt> ExtensionAttempts;
        std::vector<DisplayMode> Displays;
        FileProgress File;
        std::string QualityFallback;
        std::string AutomaticAdjustment;
        std::string MappingStatus;
        /** @brief 当前实际直连链路使用的组网对端 IPv4；非组网或仅经 Hub 时为零。 */
        IPv4 TailnetPeer{};
        /** @brief 本次连接的分网累计和动态速率，切换画质或链路不清零。 */
        TrafficSnapshot Traffic;
        /** @brief 当前有效统计周期，远端媒体计数是否确实在增长。 */
        bool SendingMedia = false;
    };

    struct AccountState
    {
        std::string User, Status;
        std::vector<AccountDevice> Devices;
        bool Busy = false, Online = false;
        /** @brief 同账号局域网离线发现使用的 16 字节单向标签。 */
        std::optional<std::array<std::uint8_t, 16>> LanTag;
    };

    struct AssistanceState
    {
        std::optional<Digest> Key;
        Clock::time_point Until{};
        std::string Status;
        bool Busy = false, Enabled = false, Fixed = false;
    };

    struct DesktopState
    {
        bool Accepting = false;
        bool LanListening = false;
        bool HubOnline = false;
        std::string HubStatus;
        std::optional<Interface> Network;
        std::optional<PairCode> Pairing;
        std::string ShortPairingCode;
        bool PublishingShortPairingCode = false;
        Clock::time_point PairUntil{};
        bool PairingPermanent = false;
        bool PairingReusable = false;
        std::optional<Confirmation> Confirmation;
        std::vector<Peer> Peers;
        SessionInfo Session;
        std::vector<terminal::TerminalInfo> Terminals;
        std::string Status;
        bool Adding = false;
        std::string StatusCode;
        std::string PairedDevice;
        /** @brief 仅用于本机工作区关联主动配对和后续点击。成功写入信任表后才提供对端指纹。 */
        std::int64_t PairRequestId = 0;
        std::string PairedId;
        AccountState Account;
        AssistanceState Assistance;

        /** @brief 记录安装版接收端已生效的无人值守开关，默认关闭。 */
        bool UnattendedAccessEnabled = false;
        bool SecureDesktopEnabled = false;
        /** @brief 是否允许同局域网未配对设备免批准直连（默认关闭，仅在私人可信局域网由用户显式开启）。 */
        bool TrustedLanDirectEnabled = false;
        /** @brief 被控端是否设置了独立访问密码（二次安全验证）。 */
        bool AccessPasswordEnabled = false;
        /** @brief 被控端是否处于临时锁定状态（锁定期间拒绝所有新远控连接）。 */
        bool AccessLocked = false;
        /** @brief 当前实际可用的组网接收接口；未启用、未监听或断网时为空，可与主接口复用。 */
        std::optional<Interface> TailnetNetwork;
    };

    struct DesktopOptions
    {
        std::uint16_t Control = ControlPort;
        std::uint16_t Pair = PairingPort;
        std::optional<Interface> TestInterface;
        bool TestPattern = false;
        std::function<void(Input)> TestInput;
        std::function<bool()> TestLinkLost;
        InternetSettings Internet;
        bool AllowVirtualDisplay = false;
        bool AllowScreenModes = false;
        bool AllowScreenScaling = false;
        bool TestInternet = false;
        bool TestHdr = false;
        MediaRoute TestFirstRoute = MediaRoute::Internet;
        void* ClipboardOwner = nullptr;
        std::function<ClipboardContent()> TestReadClipboard;
        std::function<ClipboardResult(std::span<const std::uint8_t>)> TestWriteClipboard;
        bool ShareAudio = false;
        bool MuteHostAudio = false;
        std::uint16_t GamepadDeadzone = 0;
        bool ReceiveAudio = false;
        bool MuteAudio = false;
        bool ListDisplays = false;
        bool PreferUnifiedNvenc = false;
        std::vector<DisplayInfo> TestDisplays{};
        bool FileTransfer = false;
        bool TestPublicCandidatesOnly = false;
        std::function<void()> StateChanged;
        /** @brief 远端操作系统硬件光标形状变更回调（来自 FastInput UDP 快通道，可能在后台 I/O 线程触发）。 */
        std::function<void(CursorShapeId)> CursorChanged;
        bool AdaptiveFallback = false;
        unsigned FileLimitKbps = 0;
        std::function<std::unique_ptr<DisplayExtension>(const DisplayCommand&)> TestCreateDisplay;
        std::function<bool(const VideoConfig&)> TestRejectVideoStart;
        unsigned TestPatternFps = 0;
        decltype(media::Options::TestPixels) TestPixels;
        bool RequireLocalConsent = false;
        bool ManagedReceiver = false;
        /** @brief 只由托管会话代理启用，并要求每台已配对设备被重新授权。 */
        bool SecureDesktop = false;
        /** @brief 由托管会话代理提交已授权的 SAS 请求。 */
        std::function<void()> SendSas;
        /** @brief 安装版主控使用代理持有的同一设备证书。 */
        std::optional<Identity> MachineIdentity;
        std::vector<Peer> MachinePeers;
        std::function<bool(const Peer&)> StoreMachinePeer;
        /** @brief 默认始终共享剪贴板（文本、图片与文件），无需会话内开关。 */
        bool DefaultClipboardShare = true;
        /** @brief 新配对的设备默认开启直连权限，避免每次连接弹出被控端审批。 */
        bool AutoDirectNewPeers = false;
        /** @brief 已信任设备或携带有效添加码的连接直接放行，无需被控端弹窗确认。 */
        bool AutoApproveDirectSessions = false;
        /** @brief 剪贴板文件暂存根目录，空时自动按权限选择安全目录。 */
        std::filesystem::path ClipboardStagingRoot;
        /** @brief 合成模式的主机规格数据源。未设置时只返回空载荷，不探测本机设备。 */
        std::function<Bytes()> TestHostInfo;
        /** @brief 回环夹具的完整壁纸帧。合成模式缺少此项时不查询用户桌面。 */
        std::function<Bytes()> TestWallpaper;
        /** @brief 仅回环合成画面可启用实际局域网视频收发，或模拟独立视频端口不通。 */
        bool TestDirectVideo = false;
        bool TestDropDirectVideo = false;
        /** @brief 允许显示接收请求，逐文件确认仍然必需。 */
        bool FileReceiving = true;
        /** @brief 安装代理只转交数据，不接收目标路径。 */
        std::shared_ptr<ReceiverFiles> FileRelay;
        /** @brief 仅合成会话用于标记普通移动送入媒体通道的时刻。回调必须无阻塞且不得抛出。 */
        std::function<void(std::uint16_t)> TestMotionDispatch;
    };

    /** @brief 一次已配对主机的硬件查询结果，成功和失败字段互斥。 */
    struct DeviceHardwareResult
    {
        /** @brief 成功时为已验证的 HostInfoReply UTF-8 JSON 对象。 */
        std::string Json;
        /** @brief 失败或取消时可向用户展示的原因，不包含设备数据。 */
        std::string Error;
        /** @brief 仅成功直连且证书匹配时填充。中继回复不证明发现地址属于该设备。 */
        std::optional<IPv4> VerifiedAddress;
    };

    class DesktopService
    {
    public:
        DesktopService(std::filesystem::path Directory, std::string Name, DesktopOptions Options = {});
        ~DesktopService();

        void Listen(std::optional<Interface> Network);
        /**
         * @brief 提交已识别并核验的本机 Tailscale 接收接口，或传入空值关闭自动组网入口。
         * @param Network 建议的接口；与 Listen、配置及网络变化以 I/O 线程顺序处理，不更改主网卡选择。
         * @note 仅当原接收启用、设置开启且当前路由允许 LAN 时打开同一 Control/Pair 端口。
         * @details 接口失效或关闭时只结束组网接收；新组网入口不继承同网直连、账号或自动批准。
         */
        void SetTailnetInterface(std::optional<Interface> Network);
        /** @brief 异步重建中继接收登记，保留已建立的远控会话。 */
        void RefreshHubRegistration();
        void StartPairing(std::chrono::seconds Duration = std::chrono::seconds(120), bool PublicCode = false,
            PairingFormat Format = PairingFormat::Legacy, bool Reusable = false);
        void CancelPairing();
        /** @brief RequestId 为工作区单次请求编号，不上网、不写入信任表，不替代授权。 */
        void Pair(PairCode Code, std::int64_t RequestId = 0);
        void Pair(std::string NumericCode, std::int64_t RequestId = 0);
        void CancelPairRequest();
        void Confirm(std::uint64_t Id, bool Allow);
        /**
         * @brief 在服务 I/O 线程查询一台已配对电脑，后一次查询会取消前一次。
         * @param Id 信任表中的远端证书指纹。
          * @param Nearby 同指纹发现记录提供的局域网地址提示，不改变信任或路由策略。
         * @param DirectOnly 核实系统远程桌面地址时要求直连指定候选，禁止回退到中继。
         * @return 立即返回独占结果，查询结束时先兑现结果再通知 StateChanged。销毁结果不阻塞。
         * @details 局域网连接失败时至多回退一次到允许的中继。总时限 9 秒，服务析构会关闭查询通道。
         */
        [[nodiscard]] auto QueryDeviceHardware(Digest Id, std::optional<Address> Nearby = {}, bool DirectOnly = false)
            -> std::future<DeviceHardwareResult>;
        /** @brief 在 I/O 线程取消当前硬件查询，未完成的结果以取消原因返回。 */
        auto CancelDeviceHardware()
            -> void;
        /** @brief 单独请求授权设备的壁纸。Cached 为本机已有 JPEG 的摘要，命中时返回单字节 1。
         *  空字节表示拒绝或无图，传输中断返回 nullopt。未支持新版的接收端可降级至单帧壁纸。 */
        [[nodiscard]] auto QueryDeviceWallpaper(Digest Id, std::optional<Address> Nearby = {},
            std::optional<Digest> Cached = {})
            -> std::future<std::optional<Bytes>>;
        /** @brief 仅结束封面读取，硬件详情、视频及文件会话不受影响。 */
        auto CancelDeviceWallpaper() -> void;
        /** @brief 已配对的观看请求。TailnetHint 为同指纹的组网候选，只允许在 LAN 建连失败、TLS 开始前切换。 */
        void Connect(Digest Peer, Address Address, VideoConfig Quality, void* Window,
            Clock::time_point RequestedAt = Clock::now(), QualityPolicy Policy = {}, bool DiscoveredLan = false,
            IPv4 TailnetHint = {});
        /**
         * @brief 向已配对设备发起只传输文件的独立会话，不申请桌面、显示或输入权限。
         * @param Peer 信任表中的远端证书指纹。
         * @param Nearby 同指纹发现记录提供的局域网地址提示，不改变信任或路由策略。
         * @note 不等待对方确认；进度经快照发布，Disconnect 或改写信任表立即终止通道。
         * @details 仅使用实际可用的同网路由或原证书绑定的自建服务。对端拒绝后本次会话结束，不会自动重连。
         */
        void ConnectFiles(Digest Peer, std::optional<Address> Nearby = {});
        /** @brief 使用本机账号凭据向局域网同账号设备发起连接，保留被控端的确认策略。 */
        void ConnectLanAccount(Digest Peer, Address Address, std::string PeerName, VideoConfig Quality,
            void* Window, Clock::time_point RequestedAt = Clock::now(), QualityPolicy Policy = {});
        /** @brief 通过可信局域网免配对码直连开启了局域网直连的同网段设备。 */
        void ConnectTrustedLan(Digest Peer, Address Address, std::string PeerName, VideoConfig Quality,
            void* Window, Clock::time_point RequestedAt = Clock::now(), QualityPolicy Policy = {});
        void Disconnect();
        void LoginAccount(std::string User, std::string Password, std::optional<Digest> Invite = {});
        void LogoutAccount();
        void RemoveAccountDevice(Digest Peer);
        void RefreshAccountDirectory();
        /**
         * @brief 异步保存或清除接收代理的同账号局域网凭据。
         * @param User 账号名，清除时传空字符串。
         * @param Secret 已派生的凭据，清除时传空值。
         * @param ExplicitLogin 仅用户本次明确登录时为 true，启动及重试同步不得替换损坏的缓存。
         * @return 本次持久化的结果。丢弃回执不阻塞调用线程。
         */
        auto SetAccountLanCredentials(std::string User, std::optional<Digest> Secret,
            bool ExplicitLogin = false)
            -> std::future<bool>;
        /** @brief 读取当前缓存的离线局域网同账号凭据（用户名与派生密钥）。 */
        [[nodiscard]] auto AccountLanCredentials() const
            -> std::pair<std::string, std::optional<Digest>>;
        void StartAssistance(std::optional<Digest> Admission, bool Fixed, bool Rotate);
        void StopAssistance();
        void ConnectWorkspace(Digest Peer, VideoConfig Quality, void* Window, Clock::time_point RequestedAt,
            QualityPolicy Policy, std::optional<Digest> AssistanceKey = {});
        void ConfigureInternet(InternetSettings Settings);
        void VerifyRelayEnrollment(InternetSettings Settings, std::optional<Digest> Invitation,
            std::function<void(std::string)> Finished);
        void AllowVirtualDisplay(bool Enabled);
        void AllowScreenModes(bool Enabled);
        void ChangeQuality(VideoConfig Quality, std::uint64_t Generation = 0, QualityPolicy Policy = {});
        /**
         * @brief 异步更新已配对设备的直连许可。
         * @param Peer 远端证书指纹。
         * @param Allow 是否允许直连。
         * @return 本次更新结果。工作区可直接丢弃回执，代理在信任表写入后收到成功结果。
         */
        auto SetDirect(Digest Peer, bool Allow)
            -> std::future<bool>;

        /**
     * @brief 由本机调用方设置安装版接收端的无人值守授权。
     * @param Enabled 开启时，已在本机配对且允许直连的证书可免确认发起新会话。
     * @note 在运行时线程异步生效，由快照和 StateChanged 发布。普通接收端忽略该设置。
     * @note 设置仅在内存中有效，只用于后续新会话的授权判断。
     */
        void SetUnattendedAccess(bool Enabled);
        /** @brief 由托管代理在无活动会话时设置安全桌面授权。 */
        void AllowSecureDesktop(bool Enabled);
        /** @brief 控制是否允许同局域网设备免配对、免本机批准直连（默认关闭，仅作用于本机监听子网）。 */
        void SetTrustedLanDirect(bool Enabled);
        /** @brief 动态控制文件接收与邀请确认，不更改出站文件能力或信任。 */
        void SetFileReceiving(bool Enabled);

        /**
         * @brief 异步撤销配对并结束相关授权。
         * @param Peer 被撤销设备的证书指纹。
         * @return 本次撤销结果。工作区可直接丢弃回执，代理在信任表写入后收到成功结果。
         */
        auto Revoke(Digest Peer)
            -> std::future<bool>;
        /**
         * @brief 安装版代理异步保存本机授权的配对记录。
         * @param Peer 经管道授权和校验的设备记录。新记录不能随请求获得直连许可。
         * @return 本次写入结果，拒绝无效身份或未提交的记录。
         */
        auto RememberMachinePeer(Peer Peer)
            -> std::future<bool>;
        /**
         * @brief 仅供接收代理的管道线程在回复前等待一次写入，最长一秒。
         * @param Completion 由本服务的配对、直连、撤销或账号变更操作返回的回执。
         * @return 已确认成功才返回 true。工作区、服务 I/O 线程、关闭、异常和超时均返回 false。
         * @details 过期的排队请求不会执行。已经开始的写入可能在超时后结束，不自动重发。
         */
        [[nodiscard]] auto AwaitReceiverChange(std::future<bool> Completion) const noexcept
            -> bool;
        /** @brief 安装版主控更新代理拥有的信任记录的只读副本。 */
        void RefreshMachinePeers(std::vector<Peer> Peers);
        /** @brief 本机用户按代次标识结束对应的已授权终端。 */
        void EndTerminal(std::uint64_t Id);
        void SendInputEvent(Input Event, std::uint64_t Generation, unsigned Display = 0);
        /** @brief 在当前会话协商支持 SAS 时提交一次用户请求。 */
        void SendSas(std::uint64_t Generation);
        void SetPrivacyScreen(bool Enabled, std::uint64_t Generation);
        [[nodiscard]] std::shared_ptr<const media::VideoStill> CaptureScreenshot() const;
        bool StartRecording(std::filesystem::path OutputPath, std::uint64_t Generation);
        void StopRecording();
        void AllowClipboard(bool Allowed, std::uint64_t Generation);
        void RequestClipboard(bool ReadRemote, std::uint64_t Generation);
        void SyncClipboard(bool Enabled, std::uint64_t Generation);
        /** @brief 通知本机剪贴板发生变化或会话切回前台，立即唤醒后台富剪贴板同步（支持 Win+V 与文件秒传）。 */
        void NotifyClipboardChanged(std::uint64_t Generation);
        /** @brief 仅供已聚焦的会话窗口调用。空回调表示刚复制，非空回调表示等待粘贴。 */
        void ClipboardShortcut(std::uint64_t Generation, std::function<void(bool)> ResumePaste);
        void AllowSystemAudio(bool Enabled);
        void SetMuteHostAudio(bool Enabled);
        void SetGamepadDeadzone(std::uint16_t Threshold);
        void MuteSystemAudio(bool Muted, std::uint64_t Generation);
        void SelectDisplay(unsigned Display, std::uint64_t Generation);
        void OpenDisplayStream(unsigned Display, void* RenderWindow, std::uint64_t Generation);
        void CloseDisplayStream(unsigned Display);
        /** @brief 实时调整主屏或并行副屏流的前后台目标帧率（0 表示恢复全速 144Hz，5 表示后台低开销保活）。 */
        void SetDisplayStreamFps(unsigned Display, unsigned Fps, std::uint64_t Generation);
        /** @brief 实时切换普通模式 / 帧率实时打满 / 码率实时打满（零断连热生效）。 */
        void SetStreamPerformance(bool FullFps, bool FullBitrate, std::uint64_t Generation);
        /** @brief 立即请求主屏或副屏视频渲染器重绘最近一帧（消除窗口缩放或遮挡恢复时的短暂黑边）。 */
        void ExposeVideo(std::uint64_t Generation, unsigned Display = 0);
        /** @brief 同步文档模式 1:1 原始像素缩放至主屏与并行副屏呈现器。 */
        void SetZoomOneToOne(bool Enabled, std::uint64_t Generation = 0);
        /** @brief 开启或关闭双向语音（主控麦克风上行至被控端虚拟麦克风/扬声器）。 */
        void SetVoiceUplinkEnabled(bool Enabled, std::uint64_t Generation);
        /** @brief 设置或清除本机作为被控端时的独立安全访问密码（空字符串表示关闭）。 */
        void SetAccessPassword(std::string Password);
        /** @brief 临时锁定或解锁本机远控接入（锁定期间拒绝所有新会话）。 */
        void SetAccessLocked(bool Locked);
        /** @brief 设置本机作为主控发起连接时用于应答对端安全密码挑战的临时口令。 */
        void SetClientAccessPassword(std::string Password);
        void SetScreenSize(ScreenSize Size, std::uint64_t Generation, unsigned DisplayId = 0);
        void SetScreenScale(unsigned Percent, std::uint64_t Generation, unsigned DisplayId = 0);
        void RequestDisplayScreenOptions(unsigned DisplayId, std::uint64_t Generation);
        void ManageDisplay(DisplayCommand Command, std::uint64_t Generation);
        void OfferFile(std::filesystem::path Source, std::uint64_t Generation);
        void OfferFiles(std::vector<std::filesystem::path> Sources, std::uint64_t Generation);
        void OfferClipboardBitmap(Bytes Bitmap, std::uint64_t Generation);
        void ApproveFile(std::optional<std::filesystem::path> Destination, std::uint64_t Generation,
            std::uint64_t Id);
        void CancelFile(std::uint64_t Generation, std::uint64_t Id);
        void SetFileLimit(unsigned Kbps);
        void SetLocalInteraction(bool Engaged);
        void Interrupted();
        void DisplayChanged();
        [[nodiscard]] DesktopState Snapshot() const;

        /** @brief 本机发起的连接记录，按新到旧返回。省略设备指纹时仅供本机诊断页查询。 */
        [[nodiscard]] auto Connections(std::optional<Digest> Device = {}) const -> ConnectionHistory;

        /**
     * @brief 从任意调用线程读取最近一次发布的无人值守设置。
     * @return 安装版接收端已开启时返回 true，其余情况返回 false。
     */
        [[nodiscard]] auto UnattendedAccessEnabled() const -> bool;
        [[nodiscard]] auto TrustedLanDirectEnabled() const -> bool;

        [[nodiscard]] Digest Fingerprint() const;

    private:
        struct State;
        /** @brief 排除工作区身份、服务工作线程和本机窗口线程，仅代理管道调用使用回执等待时限。 */
        [[nodiscard]] auto CanAwaitReceiverChange() const noexcept
            -> bool;
        /**
         * @brief 在服务线程按序执行并发布变更，不另外创建线程。
         * @param Apply 拥有操作参数的回调，返回本次提交结果。
         * @return 由服务线程交付的单次结果。
         */
        [[nodiscard]] auto PostReceiverChange(std::function<bool()> Apply)
            -> std::future<bool>;
        std::unique_ptr<State> Implementation;
    };

} // namespace lr::windows
