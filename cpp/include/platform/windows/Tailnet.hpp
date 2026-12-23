#pragma once

/** @file
 * @brief 声明从 Windows 官方安装的 Tailscale CLI 读取受限制的网络状态。
 */

#include <base/Pairing.hpp>

#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace lr::windows
{
    /** @brief 可见的在线节点；不包含设备标识、账户、端口或地址以外的主机信息。 */
    struct TailnetPeer
    {
        /** @brief 节点在 100.64.0.0/10 中的唯一 IPv4 地址。 */
        IPv4 Address{};
        /** @brief 已选传输：direct、relay、peerRelay 或无法确认时的 unknown。 */
        std::string Path;
    };

    /** @brief 单次只读快照，不提供启动、登录或变更网络的接口。 */
    struct TailnetStatus
    {
        /** @brief 仅 connected、missing、signedOut、stopped、starting 或 unavailable。 */
        std::string State;
        /** @brief 运行中且自己在线时取 100.64/10 的本机地址；缺少合法地址则为零。 */
        IPv4 Local{};
        /** @brief 仅 connected 且 Local 有效时按 IPv4 升序返回可见在线节点，不含本机和共享节点，最多 128 个。 */
        std::vector<TailnetPeer> Peers;
    };

    /**
     * @brief 在调用线程同步查询官方安装位置的 CLI，不在 PATH 中搜索或启动控制台窗口。
     * @param Stop 借用并在返回前完成观察；已请求取消则不再启动进程，执行中每 25 毫秒轮询。
     *            取消时终止子进程树并回收进程及句柄，未正常结束的快照返回 unavailable。
     * @return 具有固定超时和输出预算的新快照；解析、权限、超时、超量与取消均不抛异常。
     *         只接受普通权限进程；其他权限或无查询权限时返回 unavailable。
     *         并发调用各自拥有进程和管道，不修改调用方线程的 impersonation 状态。
     */
    [[nodiscard]] auto ReadTailnetStatus(std::stop_token Stop)
        -> TailnetStatus;

    /**
     * @brief 从一份内存中的 `status --json` 格式读取最小状态，不访问系统或 Tailscale。
     * @param Json 借用输入；上限 3 MiB，忽略无关键与原始字段，不保留输入引用。
     * @return 原始 JSON 无效或结构冲突时为 unavailable；离线缺失/登出等状态不改写为异常。
     *         connected 需要 Running、自己在线和合法本机 IPv4。坏节点跳过，超过节点上限返回 unavailable。
     */
    [[nodiscard]] auto ParseTailnetStatus(std::string_view Json)
        -> TailnetStatus;
} // namespace lr::windows
