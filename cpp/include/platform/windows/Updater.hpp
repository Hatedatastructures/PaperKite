#pragma once

/** @file
 * @brief 自动更新清单校验、HTTPS 拉取、SHA-256 防篡改校验与回滚状态机（D2）。
 */

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace lr::windows
{
    /** @brief 更新状态机阶段。 */
    enum class UpdatePhase : std::uint8_t
    {
        Idle = 0,
        Staged = 1,
        Applied = 2,
        RolledBack = 3,
    };

    /** @brief 经过严格 HTTPS 与 SHA-256 格式校验的更新清单。 */
    struct UpdateManifest
    {
        std::string Version;
        std::string DownloadUrl;
        std::string Sha256;
        std::string ReleaseNotes;
    };

    /** @brief 持久化到 `update_state.json` 的更新/回滚状态记录。 */
    struct UpdateStateRecord
    {
        UpdatePhase Phase = UpdatePhase::Idle;
        std::string PreviousVersion;
        std::string TargetVersion;
        std::string BackupPath;
        std::string StagePath;
        std::string LastError;
    };

    /** @brief 比较语义化版本号（支持 `Major.Minor.Patch+Build`），A<B 返回 -1，A==B 返回 0，A>B 返回 1。 */
    [[nodiscard]] auto CompareSemanticVersion(std::string_view A, std::string_view B) noexcept
        -> int;

    /** @brief 解析更新清单 JSON；仅接受 `https://` 下载地址和 64 位十六进制 SHA-256。 */
    [[nodiscard]] auto ParseUpdateManifestJson(std::string_view Json)
        -> std::optional<UpdateManifest>;

    /** @brief 流式校验本地文件 SHA-256 是否与预期值完全一致（大小写不敏感）。 */
    [[nodiscard]] auto VerifyFileSha256(const std::filesystem::path& FilePath,
        std::string_view ExpectedHex)
        -> bool;

    /** @brief 将更新状态记录保存到 JSON 文件（保留用户配置与 ReceiverData）。 */
    [[nodiscard]] auto SaveUpdateState(const std::filesystem::path& StatePath,
        const UpdateStateRecord& Record)
        -> bool;

    /** @brief 从 JSON 文件加载更新状态记录；不存在或损坏时返回默认 Idle。 */
    [[nodiscard]] auto LoadUpdateState(const std::filesystem::path& StatePath)
        -> UpdateStateRecord;

    /** @brief 仅通过 HTTPS（开启 TLS 证书校验）拉取远端更新清单；手动触发。 */
    [[nodiscard]] auto FetchUpdateManifestHttps(std::string_view ManifestUrl,
        std::string& OutError)
        -> std::optional<UpdateManifest>;

} // namespace lr::windows
