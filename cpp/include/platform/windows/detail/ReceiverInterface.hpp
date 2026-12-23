#pragma once

/** @file
 * @brief 安装版接收的网卡选择和旧 IPv4 设置兼容。
 */

#include <platform/windows/System.hpp>

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace lr::windows
{
    /** @brief 网卡稳定标识和优先选用的 IPv4。旧设置只有 IPv4。 */
    struct ReceiverInterfacePreference
    {
        static constexpr std::string_view Stopped = "stopped";
        std::string Adapter;
        IPv4 Address;

        [[nodiscard]] auto Encode() const -> std::string
        {
            return "LRINTERFACE1 " + Adapter + ' ' + Address.Str();
        }

        [[nodiscard]] static auto Decode(std::string_view Text) -> std::optional<ReceiverInterfacePreference>
        {
            constexpr std::string_view Version = "LRINTERFACE1 ";
            // 机器代理区分未配置和明确停用；两者都没有可恢复的网卡地址。
            if (Text.empty() || Text == Stopped)
            {
                return std::nullopt;
            }
            std::string Adapter;
            if (Text.starts_with(Version))
            {
                Text.remove_prefix(Version.size());
                const auto Delimiter = Text.find(' ');
                if (Delimiter != 38 || Text.front() != '{' || Text[Delimiter - 1] != '}')
                {
                    throw ProtocolError("invalid saved receiver interface");
                }
                Adapter = Text.substr(0, Delimiter);
                for (std::size_t Index = 1; Index < Adapter.size() - 1; ++Index)
                {
                    const bool Separator = Index == 9 || Index == 14 || Index == 19 || Index == 24;
                    constexpr std::string_view HexDigits = "0123456789abcdefABCDEF";
                    if (Separator ? Adapter[Index] != '-' : HexDigits.find(Adapter[Index]) == HexDigits.npos)
                    {
                        throw ProtocolError("invalid saved receiver adapter id");
                    }
                }
                Text.remove_prefix(Delimiter + 1);
            }
            const auto Address = IPv4::Parse(Text);
            if (!Address || !Address->IsLocalRange())
            {
                throw ProtocolError("invalid saved receiver interface");
            }
            return ReceiverInterfacePreference{std::move(Adapter), *Address};
        }

        /** @brief 在保存的网卡上优先沿用原地址，其次使用该网卡的当前地址。 */
        template <class AdapterId>
        [[nodiscard]] auto Find(std::span<const Interface> Networks, AdapterId Identify) const -> const Interface*
        {
            const Interface* Fallback = nullptr;
            for (const auto& Network : Networks)
            {
                if (!Adapter.empty() && Identify(Network.Index) != Adapter)
                {
                    continue;
                }
                if (Network.Address == Address)
                {
                    return &Network;
                }
                if (!Adapter.empty() && !Fallback)
                {
                    Fallback = &Network;
                }
            }
            return Fallback;
        }
    };
} // namespace lr::windows
