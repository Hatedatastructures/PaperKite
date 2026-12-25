#pragma once

/** @file
 * @brief 本地崩溃 Minidump 捕获（上限 5 份轮转）、敏感信息脱敏与诊断包导出（D3）。
 */

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

namespace lr::windows
{
    /** @brief 安装未处理异常过滤器，写入精简 Minidump 与脱敏 JSON 元数据。 */
    auto InstallCrashHandler(const std::filesystem::path& CrashDir, std::string AppVersion)
        -> void;

    /** @brief 按修改时间轮转删除多余崩溃文件，最多保留 `MaxKeep` 份（默认 5）。 */
    auto PruneOldCrashDumps(const std::filesystem::path& CrashDir, std::size_t MaxKeep = 5u)
        -> std::size_t;

    /** @brief 强制脱敏日志或元数据中的配对码（LR1/LRH1/LRH2）、令牌、私钥 PEM 与密码字段。 */
    [[nodiscard]] auto RedactSensitiveText(std::string_view Raw)
        -> std::string;

    /** @brief 导出脱敏后的本地诊断包（驱动拓扑、设备能力与近期日志）。 */
    [[nodiscard]] auto ExportDiagnosticsBundle(const std::filesystem::path& OutDir,
        std::string_view DriverJson, std::string_view CapsJson, std::string_view RecentLog)
        -> bool;

} // namespace lr::windows
