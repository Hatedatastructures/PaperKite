# PaperKite 仓库目录说明

## 先看这张图

仓库根目录也是 Flutter 工程入口。`lib/` 放客户端界面，`cpp/` 放原生引擎、Windows 桥接与测试，`servers/` 放可选的自建中继。

```text
PaperKite/
├─ lib/                          工作区入口（main.dart）、desktop/ 与 mobile/
├─ assets/icons/                 纸鸢矢量图标与工作区图标字体
├─ windows/runner/               Windows 启动、窗口材质与托盘
├─ android/                      Android 原生桥接与手机被控进程
├─ ios/                          iOS 平台入口、图标和权限说明
├─ linux/runner/                 Linux 启动、附近设备发现和原生视频窗口
├─ test/                         Flutter 界面与互操作测试
├─ cpp/client/                   Windows 工作区的平台通道和原生会话桥接
├─ cpp/include/                  C++ 公开头文件与各模块的 detail/ 私有头
├─ cpp/src/                      C++ 实现文件
│  ├─ base/                      控制协议、授权、FEC、输入和画质规则
│  ├─ network/signaling/         设备证书、TLS、控制连接、TURN-TLS 与中继客户端
│  ├─ media/                     画面采集、编码、WebRTC 与直连媒体
│  ├─ runtime/controller/        便携主控会话，供 Linux 客户端使用
│  ├─ runtime/terminal/          终端会话主机和输出回放
│  └─ platform/                  Windows、Linux 与手机控制平台实现
├─ servers/                      单独部署的中继服务器
│  ├─ Hub/                       设备登记、账号、数字添加码和连接会合
│  └─ Turn/                      中转直连困难的 WebRTC 流量
├─ cpp/tests/lanremote/               原生单元测试与双端回环（登记于 `cpp/tests/CMakeLists.txt`）
├─ cpp/tests/performance/             手机延迟和 Windows 会话性能测试
├─ cpp/tests/servers/                 Hub、TURN 和服务互操作测试
├─ scripts/                      按 Build、Measure、Package、Deploy、Verify 分组
├─ packaging/                    Windows 安装包定义以及 Servers 部署脚本和模板
├─ docs/                         架构、编码规范、使用说明和验收记录
├─ .deps/                        本机准备的 SDK、第三方库、工具和缓存
├─ out/                          本地构建目录、测试结果和候选包
├─ dist/                         发布包输出目录
└─ CMakeLists.txt                 登记 C++ 源文件、编译目标和原生测试
```

## 想改某个功能，先打开这里

| 想改什么 | 从哪份文件入手 |
| --- | --- |
| 「本机接收」页面上的开关、按钮和提示 | [receive_controls.dart](../lib/desktop/features/workspace/receive_controls.dart) |
| 「添加设备」输入框或「连接中转服务」弹窗 | [workspace_dialogs.dart](../lib/desktop/features/workspace/workspace_dialogs.dart) |
| Windows 设备目录、搜索、重排和选择 | [workspace.dart](../lib/desktop/core/workspace.dart) 与 [device_cards.dart](../lib/desktop/features/devices/device_cards.dart) |
| 手机和平板的附近设备与分组列表 | [udp_lan_discovery.dart](../lib/mobile/core/udp_lan_discovery.dart) 与 [home_devices_tab.dart](../lib/mobile/home/home_devices_tab.dart) |
| Android 本机媒体进程的就绪状态与备用队列 | [DaemonIpc.kt](../android/app/src/main/kotlin/org/lanremote/lanremote/phonehost/DaemonIpc.kt) 与 [FrameRelay.kt](../android/app/src/main/kotlin/org/lanremote/lanremote/phonehost/FrameRelay.kt) |
| Flutter 点下按钮后，Windows 实际调用什么 | [Commands.cpp](../cpp/client/Commands.cpp) 与 [Bridge.cpp](../cpp/client/Bridge.cpp) |
| 纸鸢标记和双层图标 | [纸鸢原图](../assets/icons/paperkite.svg)、[Flutter 图标](../lib/desktop/widgets/winui3/icons.dart) 与 [Win32 会话图标](../cpp/include/platform/windows/detail/SessionIcons.hpp) |
| 主窗口与被控端管理窗口之间怎么切换 | [ReceiverView.cpp](../windows/runner/ReceiverView.cpp) |
| 安装版接收服务怎么启动，为什么能操作管理员窗口 | [ReceiverService.cpp](../cpp/src/platform/windows/ReceiverService.cpp) 和 [Receiver.wxs](../packaging/Windows/Receiver.wxs) |
| 连接要不要本机确认，免确认对谁生效 | [Runtime/Inbound.cpp](../cpp/src/platform/windows/runtime/Inbound.cpp) 与 [Runtime/InputPermit.cpp](../cpp/src/platform/windows/runtime/InputPermit.cpp) |
| 远端画面点不动、点偏、拖动或滚轮异常 | [Desktop/InputInjector.cpp](../cpp/src/platform/windows/desktop/InputInjector.cpp) 和 [Input.cpp](../cpp/src/base/Input.cpp) |
| 画面黑屏、编码、解码或 GStreamer 管线 | [Endpoint.cpp](../cpp/src/media/Endpoint.cpp) 与 [EncoderControl.cpp](../cpp/src/media/EncoderControl.cpp) |
| 生成和兑换 8 位数字添加码 | [Hub 服务端](../servers/Hub/Hub.cpp)（含 `ProtocolV1.cpp` / `ProtocolV2.cpp`）和 [Hub 客户端](../cpp/src/network/signaling/Hub.cpp) |
| 打 Windows 安装包或部署中继 | [打包脚本](../scripts/Package/Package-WindowsInstaller.ps1) 和 [Windows 中继部署说明](../packaging/Servers/Windows/README.md) |

例如，排查「能看到画面但点不了任务管理器」时，先看 `Runtime/InputPermit.cpp` 的输入授权，再看 `Desktop/InputInjector.cpp` 如何调用 Windows 输入接口。核对安装版接收进程的启动权限时看 `ReceiverService.cpp`。

## `.hpp` 和 `.cpp` 放在哪里

PaperKite 的公开头文件和实现文件按模块对应。公开的 [Protocol.hpp](../cpp/include/base/Protocol.hpp) 在 `cpp/include/base/`，对应的 [Protocol.cpp](../cpp/src/base/Protocol.cpp) 在 `cpp/src/base/`。模块私有头放在 `cpp/include/` 下对应模块的 `detail/`，例如 Windows 平台的 [FileTransfer.hpp](../cpp/include/platform/windows/detail/FileTransfer.hpp)。

根目录保留 Flutter 所用的 `lib/`、`test/`、`windows/`、`linux/`、`runner/` 和生成目录的拼写。Windows 客户端由 Flutter runner 构建。
