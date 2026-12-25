#pragma once

/** @file
 * @brief 数据驱动编解码兼容/降级规则表 `codec_quirks.json` 引擎（V2.4）。
 */

#include <filesystem>
#include <string>
#include <vector>

namespace lr::media
{
    /** @brief 单条数据驱动硬件兼容/降级规则。 */
    struct CodecQuirkRule
    {
        std::string RuleId;
        std::string GpuRegex;
        std::string Role; // "host" | "controller" | "any"
        std::string Platform; // "windows" | "android" | "linux" | "any"
        std::string DeviceModelRegex;
        std::string DisableCodec; // "av1" | "hevc" | ""
        bool Disable444 = false;
        unsigned MaxWidth = 0;
        unsigned MaxHeight = 0;
        unsigned MaxFps = 0;
        bool ForceSoftware = false;
        std::string Reason;
    };

    /** @brief 规则匹配查询上下文。 */
    struct QuirkQuery
    {
        std::string GpuName;
        std::string Role = "any";
        std::string Platform = "windows";
        std::string DeviceModel;
    };

    /** @brief 规则评估后的生效限制与可读降级原因。 */
    struct QuirkDecision
    {
        bool DisableHevc = false;
        bool DisableAv1 = false;
        bool Disable444 = false;
        bool ForceSoftware = false;
        unsigned MaxWidth = 0;
        unsigned MaxHeight = 0;
        unsigned MaxFps = 0;
        std::vector<std::string> MatchedRuleIds;
        std::vector<std::string> Reasons;
    };

    /** @brief 返回编译期内置默认降级规则集。 */
    [[nodiscard]] auto DefaultCodecQuirks()
        -> std::vector<CodecQuirkRule>;

    /** @brief 从 JSON 文件加载规则；文件不存在或解析失败时回退至默认规则集。 */
    [[nodiscard]] auto LoadCodecQuirks(const std::filesystem::path& Path)
        -> std::vector<CodecQuirkRule>;

    /** @brief 使用给定规则集评估当前硬件与角色命中的全部降级项。 */
    [[nodiscard]] auto EvaluateCodecQuirks(const QuirkQuery& Query,
        const std::vector<CodecQuirkRule>& Rules)
        -> QuirkDecision;

} // namespace lr::media
