# Windows 构建和发布

核心回归、数学模型和移动端跨语言测试见[不变量与验证入口](Invariants.md)。用于测试的 JVM 替身保持在测试类路径内。

## CPU 纳秒计时

先按本页配置 Windows Release 环境，再运行以下命令。测试只使用合成数据、内存输入回调和本机回环。

~~~powershell
cmake --build out/windows-x64-nmake --target lr_pixel_cost lr_pacing_cost lr_frame_cost
ctest --test-dir out/windows-x64-nmake -R '^(pixel_packets|direct_pacing|frame_cost_correctness)$' -V
& .\out\windows-x64-nmake\lr_pixel_cost.exe
& .\out\windows-x64-nmake\lr_pacing_cost.exe --input
~~~

[像素与留存探针](../cpp/tests/performance/windows/PixelCost.cpp)调用发送端所用的矩形合并、图块编码和基帧留存函数。三类成本分别从已读回的唯一坐标、已有的 BGRA 色值和编码缓冲开始计算。`retain` 不读取标识，完整的按需引用、每帧引用和硬件码流另用下节命令测量。[输入探针](../cpp/tests/performance/windows/PacingCost.cpp)的 `--input` 模式使用内存写入替身，计入队列锁、首发登记和一次按序确认，队列深度分别为 1、8、32 和 64。它不发送实际键鼠事件。

`ns` 行依次输出场景、每批操作数、样本批数、批均值的 P50 与 P95 纳秒、结果校验值。每次先预热 5 批再记录 101 批。每批只读两次时钟，纳秒值由批耗时除以操作数得到，不能当作单次时钟精度或逐事件尾延迟。`pixel_packets` 对照通用编码入口，检查坐标边界、空洞、调色板轮转、游程长度、单槽池及不可共享缓冲。`direct_pacing` 还验证可靠队列在 65,536 次尝试中的次序与回绕。正确性测试不要求达到特定速度。

## 局部画面处理与分块计时

在已配置 MSVC、GStreamer、OpenSSL 的 Windows 发行构建环境运行。两个探针只使用合成数据和本机回环，不读取实际桌面，也不注入系统输入。

~~~powershell
cmake --build out/windows-x64-nmake --target lr_frame_cost lr_pacing_cost
ctest --test-dir out/windows-x64-nmake -R '^(frame_cost_correctness|direct_pacing)$' -V
& .\out\windows-x64-nmake\lr_frame_cost.exe
& .\out\windows-x64-nmake\lr_pacing_cost.exe
~~~

[画面探针](../cpp/tests/performance/windows/FrameCost.cpp)先预热，再分别测量乱序像素合并、编码基帧标识，以及 D3D11 纹理比较到封包。`cost` 后依次是场景、样本数、P50 和 P95 微秒、正文或包的字节数。基帧场景用一组 30 帧的平均单帧耗时作为一个样本。`--check` 还会核对两种起始码、编码缓冲回收、稠密与稀疏图像交替、无效变化范围和完整参考纹理。缺少 D3D11 时返回 77。

有 NVIDIA D3D11 H.265 编码器时可另跑 `& .\out\windows-x64-nmake\lr_frame_cost.exe --hevc`。它把 120 帧 4K 合成测试图编码一次，重用同一批码流，分别每帧取标识和每 30 帧取一次。每批以单帧均摊耗时计入样本。此项只比较同版本的两种访问频率，编码器用时不在计时区间内。

[分块探针](../cpp/tests/performance/windows/PacingCost.cpp)交替重放旧循环和生产等待逻辑。每次实际收发一个带 8 字节头的 32,000 字节块，并逐字节核对。`pacing` 后依次是版本、等待次数、每次等待的平均线程周期数、实际等待的 P50 与 P95 微秒、每次等待的平均控制包轮询次数。首批 10 次用于预热。CTest 只检查时序约束、控制消息、接收内容和取消，不按机器速度判定通过。[同机实测与限制](Performance.md)

## 回环输入计时

Windows 原生 Release 构建后，在已经配置 OpenSSL 和 GStreamer 的普通用户终端运行下面的命令。

~~~powershell
& .\out\windows-x64-nmake\lr_remote_tests.exe --feature motion
~~~

| `--feature` 参数 | 请求的画面和输入方式 |
| --- | --- |
| `motion` | 720p30 软件 H.264，常规 WebRTC 输入 |
| `motion-switch` | 完成上一项后，在同一对进程中断开再请求硬件 H.264 |
| `motion-hardware`、`motion-av1`、`motion-hevc` | 分别请求硬件 H.264、AV1、HEVC，常规 WebRTC 输入 |
| `motion-fast`、`motion-fast-hardware` | 软件或硬件 H.264，主控等待快速 UDP 输入就绪 |
| `motion-direct` | 双进程配对，使用合成 H.264 画面、原生局域网视频和快速输入，不启用 Hub |
| `motion-direct-blocked` | 写入合成中转配对记录，被控端模拟独立视频端口不可用，核对本地 WebRTC 恢复后的画面、输入和原有服务绑定 |
| `motion-direct-shared` | 写入合成配对记录，保存的服务地址与新发现的设备 IP 相同，核对同指纹局域网直连 |

读首帧行确认实际后端。`fast_input` 依次记录开始和结束快照上的快速通道状态、两个时刻的输入 RTT，单位毫秒，负数表示未知。两个快照均为活动仍不能推出每个包都走了快速通道。`reconnect` 给出第二次首帧、被控端就绪耗时和实际后端。被控端把输入时间戳留在内存中，统计结束后一次写出。

两个进程使用临时配置和合成画面。主控每隔约 6 至 10 毫秒提交一次绝对位置，共 384 次。每行 `motion_core` 依次给出横坐标、提交和接收回调的计数器值、每秒计数。两次读数之差乘 1000 再除以每秒计数得到毫秒。仅统计能配对的事件，需同时检查 `session` 行末两列的收到数与发送数。其余列为首帧毫秒、采样秒数、帧率、两进程合计 CPU 核数、丢帧数。

0.6.65 的无窗口探针还会为匹配的位置输出 `motion_submit`，依次给出横坐标、提交、提交调用返回、普通媒体通道开始发送、被控端回调、每秒计数。只有 `--feature motion` 记录普通媒体通道的发送时刻，其他模式该列为零。调用返回和异步派发可能重叠，因此提交至返回不能再加到提交至回调上。所有日志在采样结束后输出。

此模式不创建会话窗口，不移动系统鼠标。测量不含用户操作、显示刷新和物理设备响应。比较时保持两组画面、编解码器和负载一致，先用相同二进制重复采样，再交替新旧版本，分别报告中位数和尾延迟。

`ctest --test-dir out/windows-x64-nmake -R '^dxgi_surface$' -V` 使用隐藏窗口和测试图重放两种呈现模式、NV12 和 BGRA 格式、重新调整窗口尺寸以及重复释放。没有 D3D11 设备时报告跳过。它检查提交结果，不测物理屏幕显示时间。

Windows CTest 的 `direct_lan_engine` 以 `--synthetic` 运行，跳过活动桌面查询。32 个变长帧连续轮转 8 槽重传缓存，四次只保留目标帧的首片并从最旧的有效槽请求重传，按帧号和完整载荷逐字节核对。在支持 NVENC H.264 的环境，发送端先用测试图编码，故意让接收端错过开头 3、11、25 帧。每轮都要在收到新的关键帧后独立解码 1280×720 画面。缺少相应编解码器时，日志会单独标明 `late join unavailable`。无参数的原生基准还会访问实际桌面，日常回归使用 CTest 入口。

Windows CTest 的 `isolated` 标签包含合成画面、本地回环和界面绘制场景。下列模拟结果不覆盖实际驱动和系统剪贴板。

- `session_metrics` 在不同 DPI 和宽度下进行真实 GDI 绘制。`connection_journal` 验证多屏、跨网计数、停顿、连接时长、加密存取、损坏保护和容量。`managed_file_transfer` 使用临时身份及本机 TLS 验证收件许可、受限队列、逐块校验、不覆盖与零字节文件。`python scripts/Support/TestDiagnostics.py` 验证可选诊断接收器。

- `lan_direct_session`、`lan_direct_recovery` 和 `lan_direct_shared_address` 使用两个只在回环上工作的测试进程，分别验证局域网视频、独立视频端口失效时的恢复和同地址记录。三项都要求传输画面、保持同网路由和成功协商快速输入。使用 `ctest --test-dir out/windows-x64-nmake -R '^lan_direct_' -V` 重放。

- `display_extension_loopback` 与 `offline_account_clipboard` 共用生产代码和原回环场景，单独链接 [LocalDesktop.cpp](../cpp/tests/lanremote/integration/LocalDesktop.cpp)。它将剪贴板保存在进程内，请求修改显示或调用设备控制接口时以错误码 78 退出。普通探针 `lr_remote_tests` 没有链接这个替身，直接运行它的剪贴板参数会写入系统剪贴板。
- `phone_window_properties` 创建隐藏的手机会话窗口和合成渲染子控件，检查标题、输入传递与关闭通知，不需要 USB 设备。

- `fast_input_loopback` 在回环地址和系统分配的临时端口运行，定向丢弃输入包与确认。只检查内存回调。

独立运行帧率切换时，用 `out/windows-x64-nmake/lr_isolated_tests.exe --feature quality-rates-offscreen`。它需要 AV1 编解码能力，使用合成显示信息、固定时钟与无窗口接收端。可见窗口和真实显示器测试仍使用各自独立的验收环境。

用 `powershell.exe -NoProfile -File cpp/tests/lanremote/unit/WorkspaceProperties.ps1` 和 `pwsh.exe -NoProfile -File cpp/tests/lanremote/unit/WorkspaceProperties.ps1` 回放日志并发读取与分组统计。脚本只创建一份临时日志。不同版本的兼容性要分别验证。

## Flutter 客户端

Windows 客户端在仓库根目录构建，Flutter 包名为 `paperkite_workspace`，使用 Flutter 3.50.1 和 Dart 3.14.0。依赖路径与下文的 C++ 构建相同。使用 Visual Studio x64 Developer PowerShell，必要时传入 `-VCRedistDirectory` 指向 x64 VC++ 运行时。

~~~powershell
.\scripts\Build\Build-FlutterWorkspace.ps1 -FlutterSdk 'C:\SDKs\flutter' -RunChecks -ReleasePackage
.\scripts\Build\Build-LanRemote.ps1 -Configuration Release -RunTests
.\scripts\Verify\Test-FlutterProduct.ps1 -Archive '.\dist\windows\PaperKite-0.6.65-win11-x64.zip'
~~~

`-RunChecks` 运行 Flutter 静态检查和测试。`-ReleasePackage` 输出正式命名的客户端 ZIP、SHA-256 和包内清单。`-DeveloperShell` 使用已加载 MSVC/SDK 的 x64 NMake 环境，应用暂存于 `out/FlutterBundle`。

`Test-FlutterProduct.ps1` 结束时清理解包副本和临时测试配置，保留验收报告和截图。调试时可传 `-KeepWorkFiles`。生成的自建服务测试身份是 `PrepareHubFixture` 的输出。

用 `-Mode Appearance` 在隔离配置中验收 Windows 工作区。主窗按所在屏幕的物理工作区和有效 DPI 计算外框，以 920 × 680 逻辑像素为基准。检查启动位置、两个工具与两个窗口按钮命中、边缘禁止拉伸、标题栏双击与系统命令均不能最大化、最小化和托盘恢复。随后检查浅色和深色、画质偏好重启、协助方向、设置分组、设备目录和长备注。受限工作区和放大文字由 Flutter 工作区测试覆盖。

`receiver_startup` 使用进程内管道替身检查迟到的代理、只读用户和新旧状态兼容。`runtime_pairing` 以合成硬件、合成壁纸和回环端点验证查询授权、取消、写入回执及自动登录中断。壁纸检查覆盖同路径换图、尺寸校验、授权变化、同账号局域网和组网路由。设置 `LR_TEST_WALLPAPER_DIR` 为已有目录可导出合成 JPEG，供[界面测试](FlutterUi.md)回放。`lr_tls_tests --receiver-preferences` 与 `lr_isolated_tests --offline-account-cache` 可单独重放接收偏好和登录缓存故障，不需要启动实际接收服务。

普通用户的解包界面验收在独立的 `TEST-*` 配置中预置关闭接收，避免便携版首次启动时自动监听。仅验收中继登记和数字配对时，使用 `-Mode Pair -PairingOnly -LoopbackServerArchive <Windows 中继 ZIP>`。此模式通过两个隔离的解包客户端完成配对并核对设备行。需要验收画面时运行完整 `-Mode Pair`。

`data_saver_loopback`、`data_saver_hevc`、`data_saver_444` 在 WebRTC 和 DirectLan 下对照 H.264 720p30 与 H.265 1080p60 的静态、光标闪烁、逐帧局部刷新及连续运动。核对合成会话画布的像素、缓存命中、静止后精修、图块拒绝与恢复。没有相应 HEVC 硬件时返回 77。`lr_data_saver_tests.exe --background` 单独验证后台节流、录屏和恢复。`dxgi_surface` 对 NV12 和 BGRA 输入检查重叠复制、重绘与常规视频替换。`runtime_pairing` 验证直连地址身份、原尺寸壁纸分段、同图检查、同路径换图、4K、竖屏、超宽屏和旧端分级回退。

`VerifyWorkspacePackage.py` 在本机中继下测量主控端 SOCKS5 代理双向字节，包含 TLS、TURN、媒体、信令与确认流量，不含底层 IP 和 TCP 报头。可加 `--wan`，在主控的每条代理隧道每个方向模拟 2 Mbps 速率上限和 25 毫秒传播时延。该参数只改变测试代理，产品内省流开关不会设置相应上限。

### Windows MSI

Windows 客户端交付一个 x64 MSI，包含 `PaperKite.exe`、`PaperKiteReceiverService.exe` 与 `PaperKiteReceiverAgent.exe`。Flutter ZIP 用于便携运行、构建暂存和普通用户回环验收。提供 WiX 5 CLI 以及同版本的 Firewall 和 Util 扩展。Util 可与 Firewall 放在同一目录、从 WiX 扩展缓存读取，或用 `-UtilExtension` 指定。打包会核对 ZIP 内清单并登记服务恢复与同子网防火墙规则。

~~~powershell
.\scripts\Package\Package-WindowsInstaller.ps1 -Archive '.\dist\windows\PaperKite-0.6.65-win11-x64.zip' -Wix 'C:\SDKs\wix\wix.exe' -FirewallExtension 'C:\SDKs\wix\WixToolset.Firewall.wixext.dll'
~~~

当前 Flutter 版本 `0.6.65+7` 对应 MSI 版本 `0.6.65`。升级沿用原 UpgradeCode。打包需要 x64 MSVC 开发者环境，脚本会将静态链接运行库的原生助手嵌入 MSI 的 Binary 表。交互安装在 InstallValidate 前核对安装路径、用户 SID、会话和窗口，使用原版退出命令，等待旧进程结束。InstallFinalize 后以 `--after-install` 启动工作区并核对新进程的可见主窗口。静默安装不启动界面。卸载由 Windows Installer 停止服务并移除应用规则。接收设备的信任和配置留在程序目录下的 ReceiverData。真实安装、升级和卸载应在获授权的独立 Windows 机器验收。

## Linux 主控预览构建

在启用 `LR_LINUX_VIEWER` 和 `BUILD_TESTING`、可找到 Python 3 的构建中，`linux_viewer_loopback` 使用临时配置和系统分配的回环端口。它调用原生查看端与合成主机，验证配对、H.264 解码、输入回传和断开。运行时需安装 GStreamer 的 WebRTC、nice、SCTP、RTP 和 OpenH264 插件。测试不需要真实桌面、显示器或局域网内的第二台设备。

在 Ubuntu 24.04 amd64 准备 Flutter 3.50.1、Clang、GTK 3、GStreamer、libsecret 和 Avahi 的开发包。按 QUICKSTART 配好 Boost 1.91 头文件后，从仓库根目录运行脚本。生成的 `.deb` 和 SHA-256 位于 `dist/linux`。 [Linux 依赖与安装步骤](../linux/QuickStart.md)

~~~sh
bash scripts/Build/Build-LinuxWorkspace.sh --package
~~~

构建脚本通过 GNU binutils 的 `readelf` 检查可执行文件中的直接依赖顺序。`libgcc_s.so.1` 必须排在 Flutter 引擎之前，以便 C++ 异常展开使用相同实现。

## 工具链

| 项目 | 本机验证版本 |
| --- | --- |
| 系统 | Windows 11 x64 build 26300 |
| MSVC / MSBuild | 19.44.35230 x64 / 17.14.60.43110 |
| Windows SDK | 10.0.26100.0 |
| CMake | 4.3.0-rc1，项目最低 3.25 |
| GStreamer | 官方 MSVC x86_64 1.28.9 |
| OpenSSL | 3.5.9 MSVC x64 共享库 |
| Boost | 1.91.0 |
| VC++ app-local CRT | 14.44.35211.0 |

安装 Visual Studio 2022 或对应 Build Tools，选择 C++ 桌面开发并安装 10.0.26100.0 SDK。在 x64 Developer PowerShell 设置依赖路径。GStreamer 根目录需要 `bin`、`include`、`lib` 和插件目录。

~~~powershell
$env:LR_BOOST_INCLUDE = 'C:\SDKs\boost_1_91_0'
$env:OPENSSL_ROOT_DIR = 'C:\SDKs\openssl-msvc'
$env:LR_GST_ROOT = 'C:\SDKs\gstreamer\1.0\msvc_x86_64'
.\scripts\Build\Build-LanRemote.ps1 -Configuration Release -RunTests
~~~

Flutter 打包读取开发者 shell 的 `VCToolsRedistDir`。可用 `-VCRedistDirectory` 显式指向 `x64\Microsoft.VC143.CRT`。正式 ZIP 和校验文件在 `dist/windows`。

`-CoreOnly -RunTests` 构建平台无关核心。直接传 `-RunTests` 构建 Windows 原生 CMake 模块并执行集成测试。已准备好 x64 工具链环境时，`-DeveloperShell` 使用 `windows-x64-shell` preset 和 NMake。应用构建和客户端打包统一走上文的 Flutter 入口。

## 公共信令构建

在有 C++20 编译器、Boost.Asio 头文件和 OpenSSL 3 开发包的环境执行。若依赖位于非默认目录，通过 `LR_BOOST_INCLUDE` 和 `OPENSSL_ROOT_DIR` 指定。

~~~sh
cmake --preset signaling
cmake --build --preset signaling
ctest --preset signaling
~~~

该 preset 编译核心与 TLS 信令，运行协议和双向 TLS 回环。Windows 完整构建的 TLS 测试还验证 DPAPI 设备身份和信任记录。[全平台架构](CrossPlatform.md)

## OpenSSL

从 [OpenSSL 3.5.9 发布页](https://github.com/openssl/openssl/releases/tag/openssl-3.5.9) 取源码。官方 `openssl-3.5.9.tar.gz` 的 SHA-256 为 `603f5602e2eef00d77fbd429d34dcd5822bb301757a1bc9cdb24c670f1eb859a`。请在 x64 Developer PowerShell 用 Windows 原生 Perl 执行。此机用 Strawberry Perl 5.42.3.1，NASM 2.16.01 放在构建 PATH 中，以启用 OpenSSL 的 x64 汇编实现。

~~~powershell
$prefix = 'C:\SDKs\openssl-msvc'
perl Configure VC-WIN64A shared no-tests no-docs no-legacy "--prefix=$prefix" "--openssldir=$prefix\ssl"
nmake build_sw install_sw
Copy-Item LICENSE.txt $prefix
~~~

TLS 信令和 WebRTC DTLS 共用应用目录中的 OpenSSL 3.5.9。GStreamer 运行库及插件来自 [1.28.9 官方发行目录](https://gstreamer.freedesktop.org/pkg/windows/1.28.9/msvc/)。

本机验证使用 `gstreamer-1.0-msvc-x86_64-1.28.9.exe`。安装包 SHA-256 与上游校验一致，为 `ce4008705e8c6fe92803535b82fb3d6551e183f438e6ef26682ac4d0aca61076`。

## 发行验证

在交互式 Windows 桌面运行。`Test-FlutterProduct.ps1` 核验包内文件，并可用独立用户数据目录和本机中继启动两个客户端。原生媒体探针随 CMake 测试构建。

~~~powershell
$Zip = '.\dist\windows\PaperKite-0.6.65-win11-x64.zip'
$Probe = '.\out\windows-x64-nmake\lr_remote_tests.exe'
.\scripts\Verify\Test-FlutterProduct.ps1 -Archive $Zip
~~~

有 8K AV1 编解码硬件时，可在 Windows PowerShell 中运行 AV1 回环。探针从本机 GPU 合成 8K 画面，经两个进程的 WebRTC 会话送入 Win32 会话窗口，并输出首帧、编码及窗口输入帧率和恢复时间。

~~~powershell
& $Probe --8k-av1 60 --present
~~~

高级功能验收使用本机隔离的 TURN UDP / TLS 中继。Go 测试探针位于 `cpp/tests/servers/turnfixture`。

~~~powershell
$Turn = Join-Path $PWD 'out\turnfixture.exe'
Push-Location .\cpp\tests\servers\turnfixture
go build -trimpath -o $Turn .
Pop-Location
~~~

默认验证缺少虚拟屏驱动时的拒绝路径。可以在装有兼容 SudoVDA 并开启其看门狗的专用机器加上 `-UseVirtualDisplay`，执行创建、使用及断开虚拟屏的探针。HDR 测试在现有桌面上运行 FP16 WGC，强制走两种颜色协议路径。实际显示亮度和色域需要 HDR 屏幕测量。

ZIP 是便携发布包。Flutter 引擎和 VC++ CRT DLL 放在应用目录，GStreamer 插件放在 `gstreamer/lib/gstreamer-1.0`。包内 `dependencies.json` 和 `sha256.json` 记录实际二进制、依赖和校验。

### 随包交付虚拟显示驱动

默认 ZIP 和 MSI 不包含虚拟显示驱动，MSI 跳过驱动安装。预览包默认按便携应用运行，虚拟显示驱动可在独立测试环境中单独部署。客户端使用虚拟屏时会探测 SudoVDA 0.2 接口与看门狗。

## 从源码生成两种服务包

Linux amd64 原生构建需要 C++20、CMake、Boost.Asio 头文件、OpenSSL 开发包、Python 3、coturn、binutils，以及 dpkg 可查到的软件包版权文件。在 Debian 或 Ubuntu 的源码工作区运行以下命令。未安装到系统目录的 Boost 可通过 `LR_BOOST_INCLUDE` 指定。

~~~sh
bash scripts/Build/Build-LinuxServer.sh
~~~

这会生成 `out/server-linux/lanremote-hub`、`images.tar.gz` 和 `licenses/`。0.4.0 的离线镜像来自 Ubuntu 26.04 的原生 ELF 与实际动态库，包版本保存在 `licenses/ubuntu-packages.json`。镜像生成器还支持用 `--debs` 和 `--sysroot` 指定已验证并解包的发行版依赖。随包 Dockerfile 提供基于 Debian 快照的独立源码构建途径。

Windows 原生服务需要 x64 MSVC、OpenSSL 3、Boost 和 Go 1.26。准备好 Linux 的三个输出后，在 Windows 仓库运行统一入口。可用 `-LinuxHub`、`-LinuxImages`、`-LinuxNotices` 指向其他目录。

~~~powershell
.\scripts\Build\Build-Server.ps1 -Platform Both -RunTests
~~~

只构建 Windows 服务可运行 `.\scripts\Build\Build-Server.ps1 -Platform Windows -RunTests`。已加载本地 MSVC 环境时，两种入口都接受 `-DeveloperShell`。服务器 ZIP 与外部 SHA-256 文件写入 `dist/server`。Windows 服务包中有实际 Go 模块版本和许可证。Linux 配置器和 Windows 的 `New-ServerConfigFromFile.ps1` 均可读取包内的 `deployment.example.json` 格式。两端的首次部署分别生成新证书。

更新验收证据后运行 `python scripts/Package/Package-Source.py`。脚本读取 Flutter 客户端版本，在 `dist/source` 生成源码 ZIP 与 SHA-256。源码包包含应用、两套服务、测试、构建脚本、部署模板和验收记录。开发 SDK 单独按上述步骤准备。

## 从发行包复测

日常回归先用 Flutter 界面测试和 CTest。Windows 媒体探针使用本机回环。验证解包界面时，0.6.5 起使用回环自建服务和「仅中继」，记录被控端的局域网监听检查及测试结束后的资源回收。局域网发现与防火墙规则在专门的双机验收时验证。[Windows 防火墙按程序路径匹配规则](https://learn.microsoft.com/en-us/windows/security/operating-system-security/windows-firewall/configure)

在交互式 Windows 11 桌面使用客户端和中继 ZIP。双客户端测试使用隔离设备身份和用户目录，通过本机中继配对。添加 `-PairingOnly` 可聚焦添加码和配对，完整 `Pair` 模式继续检查串流。网络探针另测服务停止及 UDP 不通，路径换成实际解包的位置。

~~~powershell
$ServerZip = '.\dist\server\PaperKite-Server-0.6.65-win-x64.zip'
.\scripts\Verify\Test-FlutterProduct.ps1 -Archive $Zip -Mode Pair -LoopbackServerArchive $ServerZip
.\scripts\Verify\Test-HubRemote.ps1 -ApplicationDirectory .\PaperKite -ServerDirectory .\PaperKite-Server-Windows -DesktopProbe $Probe -EvidenceDirectory .\out\hub-run
~~~

`runtime_pairing` 覆盖已配对设备的独立文件会话、拒绝、双向字节校验和受管接收限制。打包后可用下面的隔离探针检查强制代理与分流模式。探针使用临时身份、回环 Hub、TURN、HTTP CONNECT、SOCKS5、合成画面和内存输入回调。结果不代表真实跨运营商或 Clash TUN 环境。

~~~powershell
$WorkspaceProbe = '.\out\windows-x64-nmake\lr_workspace_hub_probe.exe'
python cpp/tests/lanremote/integration/VerifyWorkspacePackage.py --app $Zip --server $ServerZip --probe $WorkspaceProbe
python cpp/tests/lanremote/integration/VerifyWorkspacePackage.py --app $Zip --server $ServerZip --probe $WorkspaceProbe --split
~~~

基线和候选探针应使用同一组依赖、同一 GPU 和相同画质。两者各预热一次，随后在 20 对中交替先后顺序。原始进程日志、动作时标与会话统计分别保留。

~~~powershell
.\scripts\Measure\Measure-WindowsSession.ps1 -Baseline $beforeProbe -Candidate $probe -Pairs 20 -EvidenceDirectory .\out\performance-run
~~~

对照测试可加 `-ApplicationDirectory .\PaperKite` 让两个版本加载同一解压包的 DLL 和插件。下列长测用两个新进程传送持续变化的 1080p60 测试画面，记录每五秒的帧数、收发速率、丢帧、两端私有内存和句柄。

~~~powershell
.\scripts\Measure\Measure-WindowsSoak.ps1 -ApplicationDirectory .\PaperKite -DesktopProbe $probe -EvidenceDirectory .\out\session-soak
~~~
