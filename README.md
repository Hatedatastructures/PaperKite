# <img src="assets/icons/paperkite.svg" width="38" alt=""> PaperKite · 纸鸢

PaperKite 是一款远程桌面工具。把书房电脑的桌面带到笔记本、手机或平板上，也可以在 Windows 上操作 Android 设备。同一局域网内优先直连。两台 Windows 电脑也可以在同一 Tailscale 网络里开启「启用异地访问」，或在高级设置中使用自己的中继服务器。

当前源码版本为 `0.6.62+7`。双击 Windows MSI 升级时，安装器会请求当前用户的已安装 PaperKite 正常退出，等待替换完成，再打开新版。已有设备身份、信任记录和中继设置继续使用原来的存储位置。

[下载发行包](https://github.com/Hatedatastructures/LanRemote/releases) · [快速开始](QuickStart.md) · [远控延迟对比图](docs/Performance.md) · [版本说明](docs/Releases/) · [构建指南](docs/Build.md)

[![Windows 远控窗口，左侧是刚保存的骑行计划，右侧打开了控制中心](docs/Media/Windows.webp)](docs/Media/Windows.mp4)

**[看 22 秒远控演示](docs/Media/Windows.mp4)** · 1080p / 60 fps · MP4，3.4 MiB · [可选中文字幕](docs/Media/Windows.zh-CN.srt)

点「连接」约 2 秒后，视频切到远控窗口。打开「控制中心 → 画质」，把帧率调到 60 帧/秒。接着在远端打开「周六骑行.txt」，把集合时间从 08:30 改成 09:15。保存后关掉文件，重新打开确认修改，再退出远控。

演示使用模拟设备列表和隔离的样例桌面。远控窗口来自 Windows 客户端，画面和键鼠输入通过本机 WebRTC 回环传输。

## 我需要下载什么？

| 想做的事 | 选择 | 说明 |
| --- | --- | --- |
| 让 Windows 电脑长期接收连接 | Windows 11 x64 MSI | 安装接收服务。关闭工作区后，接收服务仍可运行。 |
| 在另一台 Windows 电脑上发起连接 | Windows x64 ZIP 或 MSI | 使用 ZIP 时完整解压，再运行 `PaperKite.exe`。 |
| 用手机或平板控制电脑 | Android arm64 APK | 支持触控、远程终端和文件传输。也可从 Windows [连接 Android 设备](docs/PhoneControl.md)。 |
| 从 Ubuntu 桌面连接 Windows | Linux amd64 DEB | [局域网主控预览](linux/QuickStart.md)。 |
| 跨网络使用自己的服务器 | 名称含 Server 的服务包 | [Windows 部署](packaging/Servers/Windows/README.md) 或 [Linux 部署](packaging/Servers/Linux/README.md)。 |

发行包以对应版本的下载列表为准。安装前可以用同一版本的 `SHA256SUMS.txt` 核对文件。

## 第一次连接

以两台在同一局域网的 Windows 电脑为例。

1. **在被控电脑上开启接收。** 进入「本机接收」，开启「允许远控」。选择局域网接收并生成添加码。安装版需要使用获授权的 Windows 账户。
2. **在主控电脑上添加设备。** 打开「全部设备 → 添加设备」，粘贴添加码，点击「核对设备」。核对设备名，并在被控电脑上处理确认提示。
3. **进入桌面。** 选中电脑，点击封面或用键盘聚焦后按 Enter。会话建立后，封面下显示实际连接路径、输入通道和接收画面的尺寸。默认画质在「设置 → 常规」中调整。只需传文件时，选中已配对电脑，点封面下方的「文件传输」。接收方须支持文件通道并确认保存位置。
4. **结束连接。** 点击「断开」。Windows 主窗口的关闭按钮会把工作区隐藏到托盘。需要停止接收时，请在被控电脑的「本机接收」中关闭接收。

「设备详情 → 连接信息」分别显示局域网和其他网络的时长、流量与异常事件。接收文件可以单独关闭，开启后每个文件仍须在接收端确认。错误上报默认关闭，若需自托管可参考[诊断接收服务](scripts/Support/README.md)。

添加码只交给可信的人。便携版的局域网添加码可以长期有效，配对后可手动使它失效。

同网配对和直连无需自建中转。Windows 自动模式优先尝试同一设备的局域网地址。双端更新后，已配对的原生会话在专用 UDP 视频端口不通时，会尝试通过本地 WebRTC 恢复画面。只想在同一网络内连接时，点封面下的网络卡片，选择「仅局域网」。

在外网访问时，可以让两台电脑加入同一个 Tailscale 网络，或者登记到同一台可达的自建中继。需要由 Clash / Mihomo 转发中继流量时，打开「网络偏好」，选择「同网直连 · 跨网代理」。请先核对[组网、代理和接收条件](QuickStart.md#异地访问和-clash)。

选中已配对电脑，点击封面下的系统信息卡片或名称旁的「… → 设备详情」，即可查看对方提供的处理器、主板、内存、显卡、网卡与系统版本。离线时保留基本资料，在本次工作区读过的数据会标出上次读取时间。Windows 工作区内置 [Cascadia Code](https://github.com/microsoft/cascadia-code/releases/tag/v2407.24)，中文使用微软雅黑等系统字体。

## 连接或画面有问题？

- **列表里找不到电脑**　确认被控端开启了接收、两端选择了正确的网卡，再试用添加码配对。参阅 [Windows 局域网配置](packaging/Windows/QUICKSTART.md)。
- **接收服务或偏好暂时不可用**　服务启动较慢时工作区会自动重连。首页提示网络设置不可用时，点「检查网络设置」。文件被占用时，关闭占用程序后点「重新读取」。请保留原来的身份与配对记录。详见[恢复说明](QuickStart.md)。
- **鼠标拖动有明显延迟**　打开会话的「连接详情」，先看实际连接路径、帧率和码率。先用较低分辨率对照，再逐项调整画质，区分网络、编码和显示造成的等待。
- **文字发虚**　对照远端采集尺寸、解码尺寸和本地窗口大小。放大低分辨率画面时，可尝试「跟随远端屏幕」。具体上限取决于双方编解码能力。
- **需要第二块屏幕**　虚拟屏需要兼容驱动和被控端授权。默认发行包不含驱动。无线副屏仍缺少完整的实机验证，详见 [v0.6.52 的无线副屏说明](docs/Releases/v0.6.52.md)。

## 开发与验证

工作区使用 Flutter。C++20 核心负责协议、输入和媒体处理，Windows 会话窗口使用 Win32 与 D3D11。自建服务由负责账号与信令的 [Hub](servers/Hub) 和负责媒体转发的 [TURN](servers/Turn) 组成。

只验证平台无关核心时，在仓库根目录使用 CMake 3.25 以上版本和 C++20 编译器。

```sh
cmake --preset core
cmake --build --preset core
ctest --preset core --output-on-failure
```

完整客户端、Android APK、Linux 主控、Windows 安装包和服务端分别有独立的[构建入口](docs/Build.md)。修改前请阅读[执行与验证](docs/Standards/Execute.md)及[编码规范](docs/Standards/Coding.md)。

[源码目录](docs/SourceLayout.md) · [架构](docs/Architecture.md) · [媒体后端](docs/MediaBackend.md) · [工作区](docs/FlutterUi.md) · [移动端验收](docs/MobileDelivery.md) · [历史缺陷回归](docs/Regression.md) · [属性测试与证明](docs/Invariants.md) · [验收记录](docs/Acceptance.md)

## 许可

PaperKite 使用 [MIT 许可](LICENSE)。发行包中的第三方组件遵循[各自的许可](packaging/Windows/THIRD-PARTY-NOTICES.md)。
