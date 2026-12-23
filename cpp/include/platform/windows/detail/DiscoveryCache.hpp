#pragma once

#include <platform/windows/Discovery.hpp>

#include <algorithm>
#include <chrono>
#include <span>
#include <utility>
#include <vector>

namespace lr::windows::detail
{
    /** @brief mDNS 和 UDP 共用的短期候选列表，由调用方串行访问。广播不授予任何权限。 */
    class DiscoveryCache
    {
    public:
        auto Expire(Clock::time_point Now)
            -> bool
        {
            return std::erase_if(Entries_, [Now](const auto& Item) { return Item.Until <= Now; }) != 0;
        }

        auto KeepNetworks(std::span<const Interface> Networks)
            -> bool
        {
            return std::erase_if(Entries_, [&](const auto& Item)
            {
                return std::ranges::none_of(Networks,
                    [&](const auto& Link) { return Link.Allows(Item.Device.Address.Ip); });
            }) != 0;
        }

        auto Observe(DiscoveredDevice Device, Clock::time_point Now, std::chrono::seconds Lifetime)
            -> bool
        {
            const bool Expired = Expire(Now);
            const auto Address = Device.Address;
            const auto SameAddress = [&](const auto& Item) { return Item.Device.Address == Address; };
            const auto SameDevice = [&](const auto& Item)
            {
                return Device.Fingerprint && Item.Device.Fingerprint == Device.Fingerprint;
            };
            // 租约重分配时，不将上一台设备的账号标签、授权标志或身份带到新设备上。
            // 无指纹旧广播既不能替换具名候选，也不能无限延长它的有效期。
            auto Position = std::ranges::find_if(Entries_, SameAddress);
            if (Position != Entries_.end() && Position->Device.Fingerprint && !Device.Fingerprint)
            {
                return Expired;
            }
            if (Position == Entries_.end())
            {
                Position = std::ranges::find_if(Entries_, SameDevice);
            }
            const auto Until = Now + Lifetime;
            if (Position == Entries_.end())
            {
                if (Entries_.size() >= 64)
                {
                    return Expired;
                }
                Entries_.push_back({std::move(Device), Until});
                return true;
            }
            if (Position->Device == Device)
            {
                Position->Until = Until;
                return Expired;
            }
            const auto Fingerprint = Device.Fingerprint;
            *Position = {std::move(Device), Until};
            if (Fingerprint)
            {
                std::erase_if(Entries_, [&](const auto& Item)
                {
                    return Item.Device.Fingerprint == Fingerprint && Item.Device.Address != Address;
                });
            }
            return true;
        }

        [[nodiscard]] auto Snapshot(Clock::time_point Now) const
            -> std::vector<DiscoveredDevice>
        {
            std::vector<DiscoveredDevice> Result;
            Result.reserve(Entries_.size());
            for (const auto& Item : Entries_)
            {
                if (Item.Until > Now)
                {
                    Result.push_back(Item.Device);
                }
            }
            return Result;
        }

    private:
        struct Entry
        {
            DiscoveredDevice Device;
            Clock::time_point Until;
        };
        std::vector<Entry> Entries_;
    };
} // namespace lr::windows::detail
