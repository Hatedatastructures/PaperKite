# PaperKite（纸鸢）Windows 安装与局域网防火墙

客户端安装、配对和会话操作见 [Flutter 客户端快速开始](../../QuickStart.md)。

`PaperKite-<版本>-win11-x64.msi` 安装 `PaperKite.exe`、`PaperKiteReceiverService.exe` 和 `PaperKiteReceiverAgent.exe`。升级沿用 `C:\Program Files\LanRemote` 和其中的 `ReceiverData`，后台服务显示为 `PaperKite Receiver`，服务名仍是 `LanRemoteReceiver`。交互式安装会自动请同一用户的已安装旧实例正常退出，替换文件后以当前用户身份重新打开主窗口；旧实例未能退出时安装取消并提示稍后重试。若文件仍被占用，按 Windows Installer 的提示处理。

MSI 会为客户端和接收器添加防火墙规则。使用 `PaperKite-<版本>-win11-x64.zip` 便携包时，如果防火墙拦截局域网直连，可在允许入站的设备上为指定网卡配置规则。进入解压后的 `PaperKite` 目录，在管理员 PowerShell 中使用实际网卡名和本机 IPv4。

~~~powershell
Get-NetConnectionProfile
.\Set-PaperKiteFirewall.ps1 -Action Allow -InterfaceAlias 'Ethernet' -LocalAddress '192.168.1.20'
~~~

相同参数配合 `-Action Remove` 可撤销规则。规则绑定应用路径。移动应用或从 `LanRemote.exe` 升级后，用 `-ApplicationPath` 指定旧程序的完整路径撤销原规则，再为 `PaperKite.exe` 添加规则。
