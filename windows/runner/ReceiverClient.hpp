#pragma once

#include <platform/windows/Runtime.hpp>

/** @brief 主窗口可见的机器级接收状态。 */
struct ReceiverSnapshot
{
    lr::Digest Fingerprint{};
    lr::windows::DesktopState State;
    bool CanManage = false;
    bool NetworkNeedsSetup = false;
    bool InterfaceNeedsSetup = false;
    bool NetworkReadOnly = false;
    bool InterfaceReadOnly = false;
    bool NetworkRetryable = false;
    bool InterfaceRetryable = false;
};

/** @brief 分离状态解析与管道读取，兼容旧版没有恢复字段的状态行。 */
[[nodiscard]] auto DecodeReceiverSnapshot(const std::string& Reply) -> std::optional<ReceiverSnapshot>;

/** @brief 启动时先核对管理权限，再取得同一身份的委托证书和网络设置。 */
struct ReceiverStartup
{
    ReceiverSnapshot Snapshot;
    std::optional<lr::Identity> Identity;
    std::optional<lr::windows::InternetSettings> Network;
};

/** @brief 后台探测。未授权用户只取得只读状态，不使用代理签名或机器配对记录。 */
[[nodiscard]] auto ReadReceiverStartup() -> std::optional<ReceiverStartup>;

/** @brief 查询经系统身份验证的本机接收代理。 */
[[nodiscard]] auto ReadReceiverSnapshot() -> std::optional<ReceiverSnapshot>;
/** @brief 加载机器证书，TLS 私钥操作由代理执行。 */
[[nodiscard]] auto ReadReceiverIdentity() -> std::optional<lr::Identity>;
/** @brief 加载机器接收代理保存的当前中继设置。 */
[[nodiscard]] auto ReadReceiverNetwork() -> std::optional<lr::windows::InternetSettings>;
/** @brief 将本机已完成的对端配对交给接收代理持久化。 */
[[nodiscard]] auto StoreReceiverPeer(const lr::Peer& Peer) -> bool;
/** @brief 将同账号局域网离线发现凭据同步到后台接收代理（Secret 为空时清除）。 */
[[nodiscard]] auto SyncReceiverAccount(std::string_view User, std::optional<lr::Digest> Secret,
    bool ExplicitLogin = false) -> bool;
