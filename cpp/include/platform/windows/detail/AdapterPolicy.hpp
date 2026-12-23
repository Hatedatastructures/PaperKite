#pragma once

#include <string>
#include <string_view>

namespace lr::windows::detail
{
    enum class AdapterKind
    {
        Excluded,
        Physical,
        Mesh
    };

    /** @brief 识别可选的接收接口。通用隧道驱动名不能作为组网依据，访问仍需系统选路和设备认证。 */
    [[nodiscard]] inline auto ClassifyAdapter(bool Physical, const wchar_t* Description,
        const wchar_t* FriendlyName) -> AdapterKind
    {
        std::wstring Name = Description ? Description : L"";
        Name += L' ';
        Name += FriendlyName ? FriendlyName : L"";
        for (auto& C : Name)
        {
            if (C >= L'A' && C <= L'Z')
            {
                C = static_cast<wchar_t>(C + (L'a' - L'A'));
            }
        }
        const auto Contains = [&](std::wstring_view Token) { return Name.find(Token) != Name.npos; };
        if (Contains(L"clash") || Contains(L"mihomo") || Contains(L"sing-box"))
        {
            return AdapterKind::Excluded;
        }
        if (Contains(L"tailscale") || Contains(L"wireguard") || Contains(L"zerotier") ||
            Contains(L"netbird") || Contains(L"headscale") || Contains(L"easytier"))
        {
            return AdapterKind::Mesh;
        }
        return Physical && !Contains(L"wintun") ? AdapterKind::Physical : AdapterKind::Excluded;
    }
} // namespace lr::windows::detail
