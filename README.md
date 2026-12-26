# 纸鸢 PaperKite

纸鸢是一款开源远程桌面工具。用手机、平板或另一台电脑连接 Windows 桌面，继续编辑文档、取回忘带的文件，或帮家人处理电脑问题。**在同一局域网内，两端安装好就能配对，无需注册账号或搭建服务器。**

**[下载最新版](https://github.com/Hatedatastructures/PaperKite/releases/latest)**　·　[使用指南](QuickStart.md)　·　[第一次连接](#第一次连接)　·　[异地访问](QuickStart.md#异地访问和-clash)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/Media/DesktopDark.png">
  <img src="docs/Media/DesktopLight.png" width="760" alt="Windows 客户端设备页：左侧是设备列表，右侧显示书房工作站的壁纸，可以选择进入桌面或文件传输。">
</picture>

## 主要功能

- **远程桌面**：在手机、平板或另一台电脑上查看并操作 Windows 桌面，支持键盘鼠标、触控和剪贴板。
- **观看模式**：只浏览对方画面，不发送键鼠操作。
- **文件传输**：选定一台已配对的电脑，单独收发文件。
- **远程终端**：连接中文命令行会话，支持多标签和窗口调整。
- **跨设备使用**：Windows 与 Android 可相互连接；Linux 提供[局域网主控预览版](linux/QuickStart.md)，可从 Ubuntu 连接 Windows 电脑。
- **异地连接**：通过 Tailscale 组网或自建中继，不必处于同一局域网。

## 下载安装

在[发布页](https://github.com/Hatedatastructures/PaperKite/releases)展开 **Assets**，按文件名末尾选择客户端。项目更名前发布的安装包以 `LanRemote` 开头。带 `Server` 的包只用于自建中继。

| 设备 | 文件名末尾 | 用途 |
| --- | --- | --- |
| Windows 11 x64 | `win11-x64.msi` | 日常使用，安装后可运行后台接收服务 |
| Windows 11 x64 | `win11-x64.zip` | 便携使用，完整解压后运行目录中的客户端 |
| Android 手机或平板 | `android-arm64.apk` | 用触屏操作电脑、收发文件，也可[让电脑控制手机](docs/PhoneControl.md) |
| Ubuntu 24.04 x86_64 | `linux-amd64.deb` | [Linux 主控预览版](linux/QuickStart.md)，用于连接局域网内的 Windows 电脑 |

> **Android 升级提醒**　从 v0.6.51 升到 [v0.6.52](https://github.com/Hatedatastructures/PaperKite/releases/tag/v0.6.52) 时，签名变化可能导致覆盖安装失败。卸载会清除本地数据，请先备份重要资料和配对信息。

「无线副屏」需要兼容的虚拟显示驱动。v0.6.52 的 Windows 安装包和便携包均未附带该驱动，这一版本的副屏功能尚未通过实机验证。

## 第一次连接

先让两台设备连到同一台路由器。有线和 Wi-Fi 可以混用。

1. **在被控电脑上生成添加码。** 打开 Windows 端的「本机接收」，开启「允许远控」，生成局域网添加码。用手机或平板连接时，可点「显示二维码」。
2. **在手边的设备上添加电脑。**
   - **Android**　点「添加电脑」或「＋」，扫描电脑上的二维码。也可以粘贴完整添加码，点「请求配对」。
   - **Windows**　按 `Ctrl + N`，粘贴添加码，核对设备后点「配对并连接」。
3. **在被控电脑上核对请求。** 收到配对或远控提示时，确认来访设备和用途。下次从「我的设备」直接选择这台电脑，无需重新交换添加码。

**只把添加码交给信任的人。** 便携版在局域网内可能自动批准持码者。添加码过期后，已建立的配对仍然有效。临时协助结束后，可在设备菜单撤销信任。

Windows 主窗口右上角的 × 会把程序隐藏到托盘。要停止接收新连接，请在「本机接收」里关闭「允许远控」。

## 连接之后

在 Windows 远控窗口里，点右上角的「会话控制」。全屏时把鼠标移到屏幕顶部中央，或按默认快捷键 `Ctrl + Alt + Home` 唤出控制面板。

- **精确点选。** 点小按钮或选文字时，切到「触控板」，用单指移动指针、双指滚动。想用手指直接点按和拖动窗口，切回「直接触控」。
- **只看画面。** 在 Android 端选「工具 → 观看模式」，触碰画面不会向对方电脑发送键鼠操作。
- **收发文件。** Android 端选「工具 → 文件」。Windows 端在「会话控制」里选「文件传输」。如果「我的设备」里已有文件传输入口，也可以直接发送，接收方确认后选择保存位置。
- **调整画质。** 在「连接详情」查看实际分辨率、帧率和码率，再到「串流画质」调整。两台 Windows 电脑都使用 0.6.63 或更高版本时，还可开启[省流模式](docs/Releases/v0.6.63.md)，减少编辑文档时的重复传输。

远控窗口顶部会显示当前帧率、视频码率、往返延迟、预计每分钟用量和本次累计流量：

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/Media/StatsDark.png">
  <img src="docs/Media/StatsLight.png" width="620" alt="Windows 远控状态栏示例：60 帧每秒，码率 12.3 Mbps，往返延迟 18 ms，预计每分钟 93 MB，本次局域网累计 53.7 MB。">
</picture>

## 在不同网络下使用

- **用 Tailscale 组网。** 两台 Windows 电脑都使用 0.6.57 或更高版本时，加入同一个 [Tailscale 网络](QuickStart.md#异地访问和-clash)，在两端的「设置 → 网络与服务」中打开「启用异地访问」开关。
- **用自己的服务器。** 按 [Linux 部署指南](packaging/Servers/Linux/README.md)或 [Windows 部署指南](packaging/Servers/Windows/README.md)搭建中继，再在两端登记同一台中继服务器。

---

[项目架构](docs/Architecture.md)　·　[从源码构建](docs/Build.md#flutter-客户端)　·　[MIT 许可证](LICENSE)　·　[第三方许可](packaging/Windows/THIRD-PARTY-NOTICES.md)
