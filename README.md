# <img src="assets/icons/paperkite.svg" width="36" alt=""> 纸鸢 PaperKite

用笔记本、手机或平板打开另一台电脑的桌面，接着改文档、运行软件，或帮家人排查问题。只想取一份文件时，选中已配对的电脑，点「文件传输」就能单独收发。

**[下载纸鸢](https://github.com/Hatedatastructures/LanRemote/releases)**　·　[使用指南](QuickStart.md)　·　[异地连接](QuickStart.md#异地访问和-clash)　·　[用电脑控制 Android 手机](docs/PhoneControl.md)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/Media/DesktopDark.png">
  <img src="docs/Media/DesktopLight.png" width="760" alt="纸鸢的设备页。左侧选择书房工作站，点击右侧壁纸进入桌面，或在下方单独传输文件。">
</picture>

## 选哪个版本？

| 设备 | 下载时选这个 |
| --- | --- |
| Windows 电脑 | 常用电脑选 **MSI 安装版**，需要随手带走就选 **ZIP 便携版**，解压后运行 `PaperKite.exe` |
| Android 手机或平板 | 选 **arm64 APK**，用触屏操作电脑 |
| Ubuntu 电脑 | 选 **amd64 DEB**，目前提供[局域网连接预览](linux/QuickStart.md) |

## 第一次连接

两台 Windows 电脑连上同一个 Wi-Fi 或路由器，打开纸鸢就能开始，无需搭建服务器。

1. **在要被控制的电脑上**，打开「本机接收」，点「开启接收并生成添加码」。如果已开启，直接生成添加码。
2. **在手边的电脑上**，按 `Ctrl + N` 添加设备，粘贴添加码，核对名称后点「配对并连接」。
3. **看到确认提示时**，在被控电脑上核对并同意。下次从「我的设备」选择电脑，点击壁纸即可连接。

添加码只交给信任的人。关闭主窗口会把纸鸢隐藏到托盘。想停止别人连接，请在「本机接收」里关闭「允许远控」。

## 在外面用，流量花了多少？

打开「设置 → 常规 → 省流模式」，静止的画面会减少重复传输。远控窗口顶部可以查看帧率、视频码率、往返延迟、预计每分钟用量和本次累计流量。

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/Media/StatsDark.png">
  <img src="docs/Media/StatsLight.png" width="620" alt="远控状态栏示例，当前 60 帧每秒，预计每分钟 93 MB，本次局域网累计 53.7 MB。">
</picture>

在「设备详情 → 连接信息」里，还能分开查看局域网和其他网络的用量、连接时长和卡顿记录。

[常见问题](QuickStart.md) · [构建说明](docs/Build.md) · [MIT 许可](LICENSE) · [第三方许可](packaging/Windows/THIRD-PARTY-NOTICES.md)
