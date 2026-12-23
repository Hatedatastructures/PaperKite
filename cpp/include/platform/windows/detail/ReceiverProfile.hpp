#pragma once

/** @file
 * @brief 准备安装版接收代理的机器级配置。
 */

#include <filesystem>

namespace lr::windows
{
    /**
     * @brief 在受保护的 ReceiverData 下加载或一次发布 Machine 配置。
     * @param Root 由 MSI 创建并保护的配置根目录。
     * @return 通过所有权、ACL、身份和信任验证的机器配置目录。可选偏好由代理单独读取。
     * @throws std::exception 路径、权限或旧数据有冲突时保留现有资料并报告失败。
     */
    [[nodiscard]] auto PrepareReceiverProfile(const std::filesystem::path& Root)
        -> std::filesystem::path;

    /** @brief 校验已保护目录中的现有文件，拒绝错误类型、链接和非管理员访问。 */
    auto CheckReceiverFile(const std::filesystem::path& Path)
        -> void;

    /** @brief 在读写机器偏好前检查目录、原件和恢复副本，拒绝不受保护或链接的路径。 */
    auto CheckReceiverPreferencePaths(const std::filesystem::path& Original)
        -> void;

    /** @brief 校验授权开关的路径和内容，或检查局域网账号缓存及退出标记的路径保护。 */
    auto CheckReceiverSettingUpdate(const std::filesystem::path& Path)
        -> void;
}
