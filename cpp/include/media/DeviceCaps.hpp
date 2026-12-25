#pragma once

/** @file
 * @brief 设备编解码硬件能力探测、GPU 指纹计算与 `device_caps.json` 持久化缓存（V2.3）。
 */

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace lr::media
{
    /** @brief 单张 DXGI 硬件适配器快照。 */
    struct GpuAdapterCap
    {
        std::string Name;
        std::uint32_t VendorId = 0;
        std::uint32_t DeviceId = 0;
        std::uint32_t SubSysId = 0;
        std::uint32_t Revision = 0;
        std::uint64_t DedicatedVideoMemoryBytes = 0;
        std::string DriverVersion;
    };

    /** @brief 单条编解码后端能力探测记录。 */
    struct CodecBackendCap
    {
        std::string Codec;
        std::string Role; // "encode" 或 "decode"
        std::string Factory;
        std::string BitDepth; // "8" / "10"
        std::string Chroma; // "420" / "444"
        unsigned MaxWidth = 0;
        unsigned MaxHeight = 0;
        bool Available = false;
    };

    /** @brief 可持久化到 `device_caps.json` 的本机能力报告。 */
    struct DeviceCapsReport
    {
        unsigned SchemaVersion = 1;
        std::string GpuFingerprint;
        std::string GstreamerVersion;
        std::string ProbedAtUtc;
        std::vector<GpuAdapterCap> Adapters;
        std::vector<CodecBackendCap> Codecs;
    };

    /** @brief 根据适配器列表计算确定性 SHA-256 GPU 指纹（驱动升级或换卡即变化）。 */
    [[nodiscard]] auto ComputeGpuFingerprint(const std::vector<GpuAdapterCap>& Adapters)
        -> std::string;

    /** @brief 枚举本机 DXGI 硬件适配器并执行轻量 GStreamer 编解码工厂探测。 */
    [[nodiscard]] auto ProbeLocalDeviceCaps()
        -> DeviceCapsReport;

    /** @brief 将能力报告序列化为 JSON 字符串。 */
    [[nodiscard]] auto SerializeDeviceCapsJson(const DeviceCapsReport& Report)
        -> std::string;

    /** @brief 从 JSON 字符串反序列化能力报告（失败返回空）。 */
    [[nodiscard]] auto ParseDeviceCapsJson(const std::string& Json)
        -> std::optional<DeviceCapsReport>;

    /** @brief 加载缓存；若文件缺失、指纹或 GStreamer 版本变化则重新探测并落盘。 */
    [[nodiscard]] auto LoadOrProbeDeviceCaps(const std::filesystem::path& CachePath)
        -> DeviceCapsReport;

    /** @brief 返回将编解码能力逐级降档的下一步建议（V2.5 回退链）。 */
    [[nodiscard]] auto NextFallbackStep(std::string_view CurrentCodec, bool Current444,
        bool CurrentSoftware) noexcept
        -> std::string;

} // namespace lr::media
