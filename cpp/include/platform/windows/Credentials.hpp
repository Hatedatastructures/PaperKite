#pragma once

#include <network/signaling/Identity.hpp>

#include <filesystem>
#include <stdexcept>

namespace lr
{
    /** @brief 保留 DPAPI 错误码与用途，不将路径、凭据或解密内容放入日志。 */
    class ProtectedDataError final : public std::runtime_error
    {
    public:
        enum class Record { Settings, DeviceIdentity, TrustedPeers };

        ProtectedDataError(Record Kind, unsigned long Code)
            : std::runtime_error("CryptUnprotectData failed"), Kind(Kind), Code(Code) {}

        const Record Kind;
        const unsigned long Code;
    };

    class IdentityStore
    {
    public:
        explicit IdentityStore(std::filesystem::path Directory);
        /** @brief 读取设备身份，文件缺失时才创建。已有文件读写或解析失败时抛出异常。 */
        Identity LoadOrCreate(std::string_view DeviceName);

    private:
        std::filesystem::path Directory;
        Identity DeviceIdentity;
    };

    class TrustStore
    {
    public:
        explicit TrustStore(std::filesystem::path File);
        std::vector<Peer> Load() const;
        void Save(std::span<const Peer> Peers) const;

    private:
        std::filesystem::path File;
    };

    /**
     * @brief 读取并解密当前用户的设置。
     * @param Path DPAPI 文件路径。
     * @return 明文。文件缺失时返回空字节串。
     * @throws std::system_error 文件无法读取。
     * @throws std::runtime_error 文件为空、格式错误或无法解密。
     */
    Bytes LoadUserSettings(const std::filesystem::path& Path);
    /** @brief 仅文件不存在时使用默认值。已有开关解密失败、内容为空或未知一律不授权。 */
    [[nodiscard]] bool LoadPermission(const std::filesystem::path& Path, bool IfMissing = false);
    void SaveUserSettings(const std::filesystem::path& Path, std::span<const std::uint8_t> Plain);

} // namespace lr
