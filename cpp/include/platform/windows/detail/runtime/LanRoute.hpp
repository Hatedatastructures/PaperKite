#pragma once

#include <platform/windows/Network.hpp>

namespace lr::windows::runtime
{
    /** @brief 每次启动观看时只选择一种授权方式。Stored 仍交由运行时检查保存地址和中继证书。 */
    enum class ViewerPath
    {
        Unavailable,
        PairedLan,
        AccountLan,
        TrustedLan,
        AccountHub,
        Stored
    };

    struct ViewerCandidates
    {
        bool Paired = false;
        bool MatchingBeacon = false;
        bool MatchingAccountTag = false;
        bool TrustedLanDirect = false;
        bool OnlineAccount = false;
    };

    [[nodiscard]] constexpr auto AllowsLan(RouteMode Mode) noexcept
        -> bool
    {
        return Mode == RouteMode::Automatic || Mode == RouteMode::Lan || Mode == RouteMode::Direct ||
            Mode == RouteMode::SplitProxy;
    }

    /** @brief 广播只提供候选地址。远端仍须出示匹配的证书并核验本次连接的授权。 */
    [[nodiscard]] constexpr auto SelectViewerPath(RouteMode Mode, ViewerCandidates Available) noexcept
        -> ViewerPath
    {
        if (AllowsLan(Mode) && Available.MatchingBeacon)
        {
            if (Available.Paired)
            {
                return ViewerPath::PairedLan;
            }
            if (Available.MatchingAccountTag)
            {
                return ViewerPath::AccountLan;
            }
            if (Available.TrustedLanDirect && !Available.OnlineAccount)
            {
                return ViewerPath::TrustedLan;
            }
        }
        if (Mode != RouteMode::Lan && Available.OnlineAccount)
        {
            return ViewerPath::AccountHub;
        }
        return Available.Paired ? ViewerPath::Stored : ViewerPath::Unavailable;
    }
} // namespace lr::windows::runtime
