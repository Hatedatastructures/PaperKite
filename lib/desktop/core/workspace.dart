import 'package:flutter/services.dart';

import '../features/devices/android_display_name.dart';

typedef Fields = Map<Object?, Object?>;

class RemoteDevice {
  RemoteDevice(Fields Data)
    : Id = Data['id'] as String,
      Name =
          Data['hasAlias'] != true &&
              (Data['system'] as String).toLowerCase().startsWith('android')
          ? AndroidDisplayName(Data['name'] as String)
          : Data['name'] as String,
      PhoneModel =
          Data['phoneModel'] as String? ??
          (Data['phoneHost'] == true ? Data['name'] as String : ''),
      System = Data['system'] as String,
      Address = Data['address'] as String,
      Trusted = Data['trusted'] as bool,
      Nearby = Data['nearby'] as bool,
      Tailnet =
          Data['tailnet'] == true &&
          Data['nearby'] == true &&
          Data['phoneHost'] != true,
      Hub = Data['hub'] as bool,
      Account = Data['account'] == true,
      AccountOnline = Data['accountOnline'] == true,
      TrustedLanDirect = Data['trustedLanDirect'] == true,
      PhoneHost = Data['phoneHost'] == true,
      LanShare = Data['lanShare'] == true,
      PhoneReady = Data['phoneReady'] == true,
      Pinned = Data['pinned'] as bool,
      Direct = Data['direct'] as bool,
      LastConnected = Data['lastConnected'] as int;

  final String Id;
  final String Name;
  final String PhoneModel;
  final String System;
  final String Address;
  final bool Trusted;
  final bool Nearby;

  /// 原生端收到纸鸢应答后才标为可用。同一设备同时在局域网可见时由宿主优先选择局域网。
  final bool Tailnet;
  final bool Hub;
  final bool Account, AccountOnline, TrustedLanDirect;
  final bool PhoneHost, LanShare, PhoneReady;
  final bool Pinned;
  final bool Direct;
  final int LastConnected;

  String get LastConnectionDate {
    if (LastConnected <= 0) return '尚未连接';
    // 旧记录可能混入毫秒或损坏的 64 位值，时间展示失败不能阻止打开详情。
    if (LastConnected > 253402300799) return '时间未知';
    final Time = DateTime.fromMillisecondsSinceEpoch(LastConnected * 1000);
    return '${Time.year}年${Time.month}月${Time.day}日';
  }

  bool get SupportsHardware =>
      Trusted &&
      !PhoneHost &&
      !IsMobile &&
      System.toLowerCase().startsWith('win');

  bool get SupportsWallpaper =>
      (Trusted || (Account && Nearby && !Tailnet)) &&
      !PhoneHost &&
      !IsMobile &&
      System.toLowerCase().startsWith('win');

  /// 连接和 USB 激活仍使用设备最初报告的型号，不用商品名或备注匹配设备。
  String get ActivationName => PhoneModel.isEmpty ? Name : PhoneModel;

  late final String _SearchText = '$Name $Address $System $PhoneModel'
      .toLowerCase();

  bool MatchesSearch(String Query) =>
      Query.isEmpty || _SearchText.contains(Query.toLowerCase());

  String get Availability {
    if (PhoneHost && Nearby) {
      if (!PhoneReady) return '待首次 USB 激活';
      if (Account) return '同账号 · 免批息屏';
      if (TrustedLanDirect) return '局域网直连 · 免批息屏';
      return '局域网共享 · 需手机确认';
    }
    if (Tailnet) return 'Tailscale 组网';
    if ((Account || TrustedLanDirect) && Nearby) return '局域网直连';
    if (Nearby) return '在附近';
    if (Account) return AccountOnline ? '在线' : '未开启接收或离线';
    if (Hub) return '异地设备';
    return '未在附近发现';
  }

  bool get _LanAvailable =>
      Nearby && (TrustedLanDirect || (PhoneHost && LanShare));

  /// 用于选择配对或发起请求。共享手机仍可要求持有人确认本次连接。
  bool get NeedsPairing =>
      !Trusted && (Tailnet || (!Account && !_LanAvailable));

  bool get CanOpen =>
      Trusted || AccountOnline || (Account && Nearby) || _LanAvailable;

  /// 判断是否为移动端主控设备（Android / iOS 手机或平板，不当作被控电脑展示；开启被控的 PhoneHost 除外）。
  bool get IsMobile {
    if (PhoneHost) return false;
    final Sys = System.toLowerCase();
    if (Sys.contains('android') ||
        Sys.contains('ios') ||
        Sys.contains('iphone') ||
        Sys.contains('ipad') ||
        Sys.contains('tablet') ||
        Sys.contains('mobile') ||
        Sys.contains('harmony')) {
      return true;
    }
    final LowName = Name.trim().toLowerCase();
    // 旧配对记录可能只有设备名，无法依靠系统字段区分移动主控。
    return LowName == 'paperkite mobile' ||
        LowName.startsWith('paperkite mobile ') ||
        LowName == 'lanremote mobile' ||
        LowName.startsWith('lanremote mobile ') ||
        LowName.contains('(android)') ||
        LowName.contains('(ios)');
  }
}

/// 来自当前观看会话的测量。旧宿主缺少这组可选信息时仍然可以正常控制桌面。
class ViewerLink {
  ViewerLink._(Fields Data, this.Id, this.Route)
    : MediaRtt = _Rtt(Data['mediaRttMs']),
      InputRtt = Data['fastInput'] == true ? _Rtt(Data['inputRttMs']) : null,
      FastInput = Data['fastInput'] == true,
      Width = _Count(Data['width']),
      Height = _Count(Data['height']),
      Fps = _Count(Data['fps']);

  static ViewerLink? Parse(Object? Data) {
    if (Data is! Fields) return null;
    final Id = Data['id'], Route = Data['route'];
    if (Id is! String || Id.isEmpty || Route is! String || Route.isEmpty)
      return null;
    return ViewerLink._(Data, Id, Route);
  }

  static int _Count(Object? Value) => Value is int && Value >= 0 ? Value : 0;
  static double? _Rtt(Object? Value) =>
      Value is num && Value.isFinite && Value >= 0 ? Value.toDouble() : null;

  final String Id, Route;
  final int Width, Height, Fps;
  final bool FastInput;
  final double? MediaRtt, InputRtt;
}

class WorkspaceQuality {
  WorkspaceQuality(Fields Data)
    : Width = Data['width'] as int? ?? 1920,
      Height = Data['height'] as int? ?? 1080,
      Fps = Data['fps'] as int? ?? 60,
      MaxKbps = Data['maxKbps'] as int? ?? 1000000,
      BitrateKbps = Data['bitrateKbps'] as int? ?? 12000,
      JitterMs = Data['jitterMs'] as int? ?? 35,
      Codec = Data['codec'] as String? ?? 'h264',
      Mode = Data['mode'] as String?,
      ColorValue = Data['color'] as String? ?? 'sdr',
      Chroma = Data['chroma'] as String? ?? '420',
      VirtualDisplay = Data['virtualDisplay'] as bool? ?? false,
      Software = Data['software'] as bool? ?? false,
      SizeMode = switch (Data['sizeMode']) {
        'viewport' => 'viewport',
        'source' => 'source',
        _ => 'fixed',
      },
      AdaptFps = Data['adaptFps'] == true,
      AdaptSize = Data['adaptSize'] == true,
      AdaptBitrate = Data['adaptBitrate'] == true,
      DataSaver = Data['dataSaver'] as bool?,
      HasSizeMode = const {
        'fixed',
        'viewport',
        'source',
      }.contains(Data['sizeMode']),
      HasAdaptFps = Data['adaptFps'] is bool,
      HasAdaptSize = Data['adaptSize'] is bool,
      HasAdaptBitrate = Data['adaptBitrate'] is bool,
      HasChroma = Data['chroma'] is String;

  final int Width, Height, Fps, MaxKbps, BitrateKbps, JitterMs;
  final String Codec, ColorValue, Chroma;
  final String? Mode;
  final bool? DataSaver;
  final bool VirtualDisplay, Software;
  final String SizeMode;
  final bool AdaptFps, AdaptSize, AdaptBitrate;
  final bool HasSizeMode, HasAdaptFps, HasAdaptSize, HasAdaptBitrate, HasChroma;

  String get Summary {
    final SizeValue = switch (SizeMode) {
      'viewport' => '跟随主控屏幕',
      'source' => '跟随源画面',
      _ => '$Width × $Height',
    };
    return '$SizeValue · ${AdaptFps ? '最高 ' : ''}$Fps 帧/秒';
  }

  Map<String, Object> get FieldsValue => {
    'width': Width,
    'height': Height,
    'fps': Fps,
    'maxKbps': MaxKbps,
    'bitrateKbps': BitrateKbps,
    'jitterMs': JitterMs,
    'codec': Codec,
    'color': ColorValue,
    if (HasChroma) 'chroma': Chroma,
    'virtualDisplay': VirtualDisplay,
    'software': Software,
    if (HasSizeMode) 'sizeMode': SizeMode,
    if (HasAdaptFps) 'adaptFps': AdaptFps,
    if (HasAdaptSize) 'adaptSize': AdaptSize,
    if (HasAdaptBitrate) 'adaptBitrate': AdaptBitrate,
  };
}

/// 可选的组网快照。开关是持久偏好，接收状态只由原生端的实际监听结果决定。
class WorkspaceTailnet {
  WorkspaceTailnet(Fields Data)
    : Enabled = Data['enabled'] == true,
      State = Data['state'] is String ? Data['state'] as String : 'unavailable',
      Count = switch (Data['count']) {
        int N when N > 0 => N,
        _ => 0,
      },
      Listening = Data['listening'] == true;

  final bool Enabled, Listening;
  final String State;
  final int Count;

  bool get Connected => Enabled && State == 'connected';
}

class WorkspaceNetwork {
  WorkspaceNetwork(Fields Data)
    : RouteMode = Data['routeMode'] as String?,
      ProxyKind = Data['proxyKind'] as String?,
      ProxyHost = Data['proxyHost'] as String?,
      ProxyPort = Data['proxyPort'] as int?,
      ProxyUser = Data['proxyUser'] as String?,
      ProxyHasPassword = Data['proxyHasPassword'] as bool?,
      PortMapping = Data['portMapping'] as String?,
      MappedAddress = Data['mappedAddress'] as String?;

  final String? RouteMode, ProxyKind, ProxyHost, ProxyUser, PortMapping;
  final String? MappedAddress;
  final int? ProxyPort;
  final bool? ProxyHasPassword;

  bool get HasOptions =>
      RouteMode != null || ProxyKind != null || PortMapping != null;
}

class WorkspaceFile {
  WorkspaceFile(Fields Data)
    : Id = Data['id'] as int? ?? 0,
      Name = Data['name'] as String? ?? '',
      SizeValue = Data['size'] as int? ?? 0,
      Completed = Data['completed'] as int? ?? 0,
      QueuedCount = Data['queuedCount'] as int? ?? 0,
      Kbps = Data['kbps'] as int?,
      Stage = Data['stage'] as String? ?? 'idle',
      Incoming = Data['incoming'] as bool? ?? false,
      Message = Data['message'] as String? ?? '';

  final int Id, SizeValue, Completed, QueuedCount;
  final int? Kbps;
  final String Name, Stage, Message;
  final bool Incoming;

  bool get Offered => Stage == 'incoming';
  bool get Moving => Stage == 'sending' || Stage == 'receiving';
  bool get Cancellable =>
      Moving || Stage == 'queued' || Stage == 'awaitingPeer';
  bool get CanSend => const {
    'idle',
    'complete',
    'declined',
    'cancelled',
    'failed',
  }.contains(Stage);
}

class WorkspaceDisplay {
  const WorkspaceDisplay(this.Fields);
  final Map<Object?, Object?> Fields;

  int get Id => Fields['id'] as int? ?? 0;
  int get Width => Fields['width'] as int? ?? 0;
  int get Height => Fields['height'] as int? ?? 0;
  int get Refresh => Fields['refresh'] as int? ?? 0;
  bool get Primary => Fields['primary'] == true;
  bool get Virtual => Fields['virtual'] == true;
}

enum WorkspaceDisplayStatus {
  Available,
  Denied,
  DriverMissing,
  ModeRejected,
  SwitchFirst,
  AlreadyCreated,
  DriverBusy,
  DriverIncompatible,
  DriverUnavailable,
}

String? VirtualDriverNotice(WorkspaceDisplayStatus? Status) => switch (Status) {
  WorkspaceDisplayStatus.DriverMissing =>
    '未检测到兼容的 SudoVDA 0.2 虚拟显示驱动。可使用现有显示器。',
  WorkspaceDisplayStatus.DriverBusy => '兼容驱动已在使用或检测到多个实例。请使用现有显示器，或释放兼容驱动后重试。',
  WorkspaceDisplayStatus.DriverIncompatible =>
    '虚拟显示驱动的接口或看门狗不兼容。请检查 SudoVDA 版本和设置。',
  WorkspaceDisplayStatus.DriverUnavailable => '暂时无法访问驱动或确认显示状态。请检查驱动状态后重试。',
  _ => null,
};

class WorkspaceSnapshot {
  WorkspaceSnapshot(Fields Data)
    : Machine = Data['machine'] as String,
      Devices = (Data['devices'] as List<Object?>)
          .map((Item) => RemoteDevice(Item as Fields))
          .toList(growable: false),
      Interfaces = List<String>.from(Data['interfaces'] as List<Object?>),
      MeshInterfaces = Set<String>.from(
        Data['meshInterfaces'] as List<Object?>? ?? const [],
      ),
      Interface = Data['interface'] as String,
      LanListening = Data['lanListening'] as bool?,
      Accepting = Data['accepting'] as bool,
      ReceiverStateAvailable = Data['receiverStateAvailable'] != false,
      CanManageReceiver = Data['canManageReceiver'] != false,
      InstalledReception = Data['installedReception'] == true,
      InstalledReceiverAvailable = Data['installedReceiverAvailable'] == true,
      SupportsUnattendedAccess = Data['supportsUnattendedAccess'] == true,
      UnattendedAccessEnabled = Data['unattendedAccessEnabled'] == true,
      TrustedLanDirectEnabled = Data['trustedLanDirectEnabled'] == true,
      SupportsSecureDesktop = Data['supportsSecureDesktop'] == true,
      SecureDesktopEnabled = Data['secureDesktopEnabled'] == true,
      LanPairingRestricted = Data['lanPairingRestricted'] == true,
      CanChooseLanCodeDuration = Data['canChooseLanCodeDuration'] != false,
      AutoApprovesPairing = Data['autoApprovesPairing'] == true,
      PairingCode = Data['pairingCode'] as String,
      PairingCodePending = Data['pairingCodePending'] == true,
      PairingSeconds = Data['pairingSeconds'] as int,
      PairingPermanent =
          Data['pairingPermanent'] == true ||
          (Data['pairingSeconds'] as int) < 0,
      PairingReusable = Data['pairingReusable'] == true,
      Approval = Data['approval'] as Fields?,
      Active = Data['active'] as bool,
      Hosting = Data['hosting'] as bool,
      FilesOnly = Data['filesOnly'] == true,
      SupportsFileSessions = Data['supportsFileSessions'] == true,
      FileReceiving = Data['fileReceiving'] as bool?,
      FileReceiveOnly = Data['fileReceiveOnly'] == true,
      ReportAllowed = Data['reportAllowed'] == true,
      SupportsConnectionHistory = Data['supportsConnectionHistory'] == true,
      ViewOnly = Data['viewOnly'] == true,
      Terminals = List<Fields>.from(Data['terminals'] as List? ?? const []),
      Session = Data['session'] as String,
      Status = Data['status'] as String,
      RecoveredPreferences = List<String>.from(
        Data['recoveredPreferences'] as List? ?? const [],
      ),
      NetworkUnavailable = Data['networkUnavailable'] == true,
      NetworkReadOnly = Data['networkReadOnly'] == true,
      InterfaceNeedsSetup = Data['interfaceNeedsSetup'] == true,
      InterfaceReadOnly = Data['interfaceReadOnly'] == true,
      PreferencesLocked = Data['preferencesLocked'] == true,
      PersonalControl = Data['personalControl'] == true,
      ReceiverManaged = Data['receiverManaged'] == true,
      AccountSyncPending = Data['accountSyncPending'] == true,
      Hub = Data['hub'] as Fields,
      Tailnet = Data['tailnet'] is Fields
          ? WorkspaceTailnet(Data['tailnet'] as Fields)
          : null,
      Account = Data['account'] as Fields?,
      Assistance = Data['assistance'] as Fields?,
      Network = Data['network'] is Fields
          ? WorkspaceNetwork(Data['network'] as Fields)
          : null,
      SupportsHosting = Data['supportsHosting'] as bool? ?? true,
      SupportsDeviceWallpaper = Data['supportsDeviceWallpaper'] == true,
      SupportsHub = Data['supportsHub'] as bool? ?? true,
      SupportsDevicePreferences =
          Data['supportsDevicePreferences'] as bool? ?? true,
      SupportsEvents =
          Data.containsKey('generation') && Data.containsKey('phase'),
      Generation = Data['generation'] as int? ?? 0,
      Phase =
          Data['phase'] as String? ??
          (Data['active'] == true ? 'streaming' : 'disconnected'),
      Adding = Data['adding'] as bool? ?? false,
      PairedDevice = Data['pairedDevice'] as String?,
      PairRequestId = Data['pairRequestId'] as int?,
      PairedId = Data['pairedId'] as String?,
      ErrorCode = Data['errorCode'] as String?,
      HostAudio = Data['hostAudio'] as bool? ?? false,
      MuteHostAudio = Data['muteHostAudio'] == true,
      HostAudioIsolation = Data['hostAudioIsolation'] as String? ?? 'disabled',
      GamepadDeadzone = Data['gamepadDeadzone'] as int? ?? 0,
      PortableAutoStart = Data['portableAutoStart'] == true,
      CanTogglePortableAutoStart = Data['canTogglePortableAutoStart'] == true,
      ScreenModes = Data['screenModes'] as bool?,
      VirtualDisplay = Data['virtualDisplay'] as bool? ?? false,
      VirtualAvailable = Data['virtualAvailable'] as bool? ?? false,
      VirtualInstallerAvailable = Data['virtualInstallerAvailable'] == true,
      VirtualStatus = WorkspaceDisplayStatus.values
          .asMap()[Data['virtualStatus']],
      Quality = WorkspaceQuality(Data['quality'] as Fields? ?? const {}),
      LocalQualityPath = Data['localQualityPath'] == true,
      Link = ViewerLink.Parse(Data['viewerLink']),
      _LegacySession = !Data.containsKey('viewerLink'),
      SessionQuality = WorkspaceQuality(
        Data['sessionQuality'] as Fields? ??
            Data['quality'] as Fields? ??
            const {},
      ),
      OpenPanel = Data['openPanel'] as String?,
      OpenPanelRevision = Data['openPanelRevision'] as int? ?? 0,
      ViewerWidth = Data['viewerWidth'] as int? ?? 0,
      ViewerHeight = Data['viewerHeight'] as int? ?? 0,
      SourceWidth = Data['sourceWidth'] as int? ?? 0,
      SourceHeight = Data['sourceHeight'] as int? ?? 0,
      SourceRefresh = Data['sourceRefresh'] as int? ?? 0,
      SourceHdr = Data['sourceHdr'] as bool?,
      ViewerHdr = Data['viewerHdr'] as bool?,
      HostAv1 = Data['hostAv1'] as bool?,
      VideoTransition = Data['videoTransition'] as String? ?? '',
      DamageSupported = Data['damageSupported'] as bool?,
      Recording = Data['recording'] == true,
      ManagedDisplays = Data['managedDisplays'] == true,
      DisplayPending = Data['displayPending'] == true,
      DisplayStatus = WorkspaceDisplayStatus.values
          .asMap()[Data['displayStatus']],
      ActiveDisplay = Data['activeDisplay'] as int? ?? 0,
      OwnedDisplay = Data['ownedDisplay'] as int? ?? 0,
      DisplayModes = (Data['displayModes'] as List<Object?>? ?? const [])
          .whereType<Fields>()
          .map(WorkspaceDisplay.new)
          .toList(growable: false),
      ExtensionAttempts = {
        for (final Entry
            in (Data['extensionAttempts'] as List<Object?>? ?? const [])
                .whereType<Fields>())
          (
            Entry['width'] as int,
            Entry['height'] as int,
            Entry['refresh'] as int,
          ): Entry['confirmed'] == true,
      },
      SessionPreferences = Data['sessionPreferences'] as Fields?,
      PanelCloseF9 = Data['panelCloseF9'] == true,
      QualityCodecs = (Data['qualityCodecs'] as List<Object?>?)
          ?.whereType<String>()
          .toList(growable: false),
      QualityFallback = Data['qualityFallback'] as String? ?? '',
      AutomaticAdjustment = Data['automaticAdjustment'] as String? ?? '',
      WirelessDisplay = Data['wirelessDisplay'] == true,
      ClipboardItem = Data['clipboardItem'] as String?,
      ClipAllowed = Data['clipAllowed'] as bool? ?? false,
      ClipSupported = Data['clipSupported'] as bool? ?? false,
      FileEnabled = Data['fileEnabled'] as bool? ?? false,
      File = WorkspaceFile(Data['file'] as Fields? ?? const {});

  final String Machine;
  final List<RemoteDevice> Devices;
  final List<String> Interfaces;
  final Set<String> MeshInterfaces;
  final String Interface;

  /// null 代表旧宿主，不能根据接收偏好推断本地监听已启动。
  final bool? LanListening;
  final bool Accepting;
  final bool ReceiverStateAvailable;
  final bool CanManageReceiver;
  final bool InstalledReception;
  final bool InstalledReceiverAvailable;
  final bool SupportsUnattendedAccess;
  final bool UnattendedAccessEnabled;
  final bool TrustedLanDirectEnabled;
  final bool SupportsSecureDesktop;
  final bool SecureDesktopEnabled;
  final bool LanPairingRestricted;
  final bool CanChooseLanCodeDuration;
  final bool AutoApprovesPairing;
  final String PairingCode;
  final bool PairingCodePending;
  final int PairingSeconds;
  final bool PairingPermanent;
  final bool PairingReusable;
  final Fields? Approval;
  final bool Active;
  final bool Hosting;
  final bool FilesOnly;
  final bool SupportsFileSessions;
  final bool? FileReceiving;
  final bool FileReceiveOnly, ReportAllowed, SupportsConnectionHistory;
  final bool ViewOnly;
  final List<Fields> Terminals;
  final String Session;
  final String Status;
  final List<String> RecoveredPreferences;
  final bool NetworkUnavailable;
  final bool NetworkReadOnly,
      InterfaceNeedsSetup,
      InterfaceReadOnly,
      PreferencesLocked;
  final bool PersonalControl, ReceiverManaged, AccountSyncPending;
  final Fields Hub;
  final WorkspaceTailnet? Tailnet;
  final Fields? Account, Assistance;
  final String? ClipboardItem;
  final WorkspaceNetwork? Network;
  final bool SupportsHosting, SupportsHub, SupportsDevicePreferences;
  final bool SupportsDeviceWallpaper;
  final bool SupportsEvents,
      Adding,
      HostAudio,
      MuteHostAudio,
      PortableAutoStart,
      CanTogglePortableAutoStart,
      VirtualDisplay,
      VirtualAvailable,
      VirtualInstallerAvailable;
  final String HostAudioIsolation;
  final int GamepadDeadzone;
  final WorkspaceDisplayStatus? VirtualStatus;
  final bool ClipAllowed, ClipSupported, FileEnabled;
  final bool LocalQualityPath;
  final ViewerLink? Link;
  final bool _LegacySession;
  final int Generation, OpenPanelRevision, ViewerWidth, ViewerHeight;
  final int SourceWidth, SourceHeight;
  final int SourceRefresh;
  final bool? SourceHdr, ViewerHdr, HostAv1, ScreenModes;
  final String VideoTransition;
  final bool? DamageSupported;
  final bool Recording;
  final bool ManagedDisplays, DisplayPending;
  final WorkspaceDisplayStatus? DisplayStatus;
  final int ActiveDisplay, OwnedDisplay;
  final List<WorkspaceDisplay> DisplayModes;
  final Map<(int, int, int), bool> ExtensionAttempts;
  final Fields? SessionPreferences;
  final bool PanelCloseF9;
  final List<String>? QualityCodecs;
  final String QualityFallback, AutomaticAdjustment;
  final bool WirelessDisplay;
  final String Phase;
  final String? PairedDevice, ErrorCode, OpenPanel;

  /// 旧宿主没有请求编号，只允许手动继续。新版只使用本次核实过的设备身份。
  final int? PairRequestId;
  final String? PairedId;

  RemoteDevice? get PairedDesktop {
    if (ErrorCode != 'paired' || Adding) return null;
    final Legacy = PairRequestId == null;
    final Id = Legacy ? PairedDevice : PairedId;
    if (Id == null || Id.isEmpty) return null;
    final Matches = DesktopDevices.where(
      (D) => D.Trusted && (D.Id == Id || (Legacy && D.Name == Id)),
    );
    return Matches.length == 1 ? Matches.first : null;
  }

  final WorkspaceQuality Quality, SessionQuality;
  final WorkspaceFile File;

  bool get Ready => Active && Phase == 'streaming' && Generation > 0;
  bool Viewing(RemoteDevice Device) {
    if (!Ready || Hosting || Adding || Approval != null) return false;
    if (Link != null) return Link!.Id == Device.Id;
    if (!_LegacySession) return false;
    // 较早的宿主只报告名称。重名时不将操作附在任一封面。
    final Name = Session.split(' · ').skip(1).join(' · ').trim();
    return Name.isNotEmpty &&
        Device.Name == Name &&
        DesktopDevices.where((Item) => Item.Name == Name).length == 1;
  }

  bool get CanConnect => !Active && !Adding && Approval == null;

  bool get RelayOnly => const {'relay', 'proxy'}.contains(Network?.RouteMode);

  bool get ReceivingTailnet =>
      Accepting &&
      ReceiverStateAvailable &&
      !RelayOnly &&
      Tailnet?.Connected == true &&
      Tailnet!.Listening;

  /// 可被远程控制的桌面电脑列表（排除仅作为主控端的手机/平板，单快照只过滤一次）。
  late final List<RemoteDevice> DesktopDevices = Devices.where(
    (Device) => !Device.IsMobile,
  ).toList(growable: false);

  bool IsOnline(RemoteDevice Device) =>
      Device.Nearby || Device.AccountOnline || Viewing(Device);

  String Presence(RemoteDevice Device) => IsOnline(Device) ? '在线' : '离线';

  late final int OnlineDesktops = DesktopDevices.where(IsOnline).length;

  // 旧广播可在同一 IP 上使用不同端口，快照的 Id 此时只有 IP。只为冲突的行分配额外的界面标识。
  late final _Repeated = _RepeatedRows();

  Map<RemoteDevice, Object> _RepeatedRows() {
    final First = <String, RemoteDevice>{};
    final Keys = <RemoteDevice, Object>{};
    final Seen = <(String, String, String, String), int>{};
    void Mark(RemoteDevice Item) {
      final Fields = (Item.Id, Item.Name, Item.Address, Item.System);
      final Index = Seen[Fields] ?? 0;
      Keys[Item] = (Fields, Index);
      Seen[Fields] = Index + 1;
    }

    for (final Item in DesktopDevices) {
      final Previous = First[Item.Id];
      if (Previous == null) {
        First[Item.Id] = Item;
      } else {
        if (!Keys.containsKey(Previous)) Mark(Previous);
        Mark(Item);
      }
    }
    return Keys;
  }

  /// 只用于当前目录的选择、焦点和重排。平台命令仍使用原始设备 Id。
  Object DirectoryKey(RemoteDevice Device) => _Repeated[Device] ?? Device.Id;

  String _Query = '';
  List<RemoteDevice> _Matches = const [];

  /// 侧栏和目录观察同一个搜索框。只保留当前快照的最后一个查询，换快照时重新匹配。
  List<RemoteDevice> SearchDesktops(String Text) {
    final Query = Text.trim().toLowerCase();
    if (Query.isEmpty) return DesktopDevices;
    if (Query != _Query) {
      _Matches = DesktopDevices.where(
        (Device) => Device._SearchText.contains(Query),
      ).toList(growable: false);
      _Query = Query;
    }
    return _Matches;
  }

  /// 已配对或同账号的移动主控设备（在「本机接收」中管理授权，不作为被控电脑展示，单快照只过滤一次）。
  late final List<RemoteDevice> MobileControllers = Devices.where(
    (Device) => Device.IsMobile && (Device.Trusted || Device.Account),
  ).toList(growable: false);
}

class Workspace {
  const Workspace();

  static const Channel = MethodChannel('lanremote/workspace');
  static const Events = EventChannel('lanremote/workspace/events');

  Future<WorkspaceSnapshot> SnapshotValue() async {
    final Data = await Channel.invokeMapMethod<Object?, Object?>('snapshot');
    if (Data == null) throw const FormatException('Empty workspace snapshot');
    return WorkspaceSnapshot(Data);
  }

  Future<String?> ReadDeviceHardware(String Id) =>
      Channel.invokeMethod<String>('deviceHardware', {'id': Id});

  Future<Fields?> Connections([String? Id]) =>
      Channel.invokeMapMethod<Object?, Object?>(
        'connections',
        Id == null ? null : {'id': Id},
      );

  Future<Fields?> QueryMap(String Method, [Fields? Arguments]) =>
      Channel.invokeMapMethod<Object?, Object?>(Method, Arguments);

  Future<Uint8List?> ReadDeviceWallpaper(String Id, String? Cached) =>
      Channel.invokeMethod<Uint8List>('deviceWallpaper', {
        'id': Id,
        if (Cached != null) 'cached': Cached,
      });

  Future<void> Command(String Name, [Fields? Arguments]) =>
      Channel.invokeMethod<void>(Name, Arguments);
}
