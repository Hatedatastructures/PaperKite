#include <platform/windows/detail/runtime/DeviceList.hpp>

#include <platform/phonecontrol/PhoneControl.hpp>

#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <tuple>
#include <utility>

namespace lr::windows::runtime
{
    auto MergeReceiverPeers(std::vector<Peer>& Local, std::span<const Peer> Receiver) -> void
    {
        if (Receiver.empty())
            return;
        std::map<Digest, std::size_t> First;
        for (std::size_t I = 0; I < Local.size(); ++I)
            First.try_emplace(Local[I].Fingerprint, I);
        for (const auto& Remote : Receiver)
        {
            const auto [It, Added] = First.try_emplace(Remote.Fingerprint, Local.size());
            if (Added)
                Local.push_back(Remote);
            else
                Local[It->second].Direct = Remote.Direct;
        }
    }

    auto DeviceRows(const DesktopState& State, const Digest& Self,
        std::span<const DiscoveredDevice> Discovered, std::span<const Interface> Networks,
        const DevicePreferences& Preferences) -> std::vector<DeviceRow>
    {
        // 已知设备优先匹配第一条同指纹广播。仅非中继配对可以回退到无指纹的旧广播。
        std::map<Digest, const DiscoveredDevice*> Nearby;
        std::map<Address, const DiscoveredDevice*> Legacy;
        for (const auto& Device : Discovered)
        {
            if (Device.Fingerprint == Self ||
                std::ranges::find(Networks, Device.Address.Ip, &Interface::Address) != Networks.end())
            {
                continue;
            }
            if (Device.Fingerprint)
                Nearby.try_emplace(*Device.Fingerprint, &Device);
            else
                Legacy.try_emplace(Device.Address, &Device);
        }
        const auto Find = [](const auto& Index, const auto& Key) -> const DiscoveredDevice*
        {
            const auto It = Index.find(Key);
            return It == Index.end() ? nullptr : It->second;
        };
        std::vector<DeviceRow> Rows;
        Rows.reserve(std::max({State.Peers.size(), State.Account.Devices.size(), Discovered.size()}));
        std::map<Digest, std::size_t> ById;
        std::set<Address> ClaimedLegacy;
        const auto Add = [&](const Digest* Id, const std::string& Name, const DiscoveredDevice* Seen,
                             Address Fallback = {}) -> DeviceRow&
        {
            const auto Index = Rows.size();
            auto& Row = Rows.emplace_back();
            Row.Address = Seen ? Seen->Address : Fallback;
            Row.Nearby = Seen != nullptr;
            Row.Tailnet = Seen && Seen->Tailnet;
            const bool Mobile = Name.starts_with("PaperKite Mobile") || Name.starts_with("LanRemote Mobile");
            Row.System = Seen ? Seen->System : Mobile ? "Mobile" : "Windows";
            Row.Name = Name;
            Row.Id = Id ? Hex(*Id) : Row.Address.Ip.Str();
            if (Seen && !Seen->Fingerprint)
            {
                ClaimedLegacy.emplace(Seen->Address);
            }
            if (Id)
            {
                ById.try_emplace(*Id, Index);
                if (const auto It = Preferences.find(*Id); It != Preferences.end())
                {
                    const auto& Saved = It->second;
                    Row.Pinned = Saved.Pinned;
                    Row.LastConnected = Saved.LastConnected;
                    Row.HasAlias = !Saved.Alias.empty();
                    if (Row.HasAlias)
                        Row.Name = Saved.Alias;
                }
            }
            return Row;
        };
        for (const auto& Peer : State.Peers)
        {
            auto* Seen = Find(Nearby, Peer.Fingerprint);
            if (!Seen && !Peer.HubCertificate)
                Seen = Find(Legacy, Peer.Address);
            auto& Row = Add(&Peer.Fingerprint, Peer.Name, Seen, Peer.Address);
            Row.Trusted = true;
            Row.Direct = Peer.Direct;
            Row.Hub = Peer.HubCertificate.has_value();
        }
        for (const auto& Device : State.Account.Devices)
        {
            if (Device.Fingerprint == Self)
                continue;
            const auto Found = ById.find(Device.Fingerprint);
            auto& Row = Found == ById.end()
                ? Add(&Device.Fingerprint, Device.Name, Find(Nearby, Device.Fingerprint))
                : Rows[Found->second];
            Row.Account = true;
            Row.AccountOnline = Device.Online;
        }
        for (const auto& Device : Discovered)
        {
            if (Device.Fingerprint == Self ||
                std::ranges::find(Networks, Device.Address.Ip, &Interface::Address) != Networks.end())
                continue;
            const bool Same = !Device.Tailnet && Device.Fingerprint && State.Account.LanTag &&
                Device.AccountTag == State.Account.LanTag;
            const bool Phone = Device.Address.Port == phone::PhoneControlPort;
            // DHCP 重新分配地址时，同一 IP 上的新电脑不能继承旧设备的配对或同账号标志。
            // 只采用同指纹的首条候选，与实际连接时的 FindNearby 保持一致。
            auto Index = Rows.size();
            if (Device.Fingerprint)
            {
                if (Find(Nearby, *Device.Fingerprint) != &Device)
                {
                    continue;
                }
                if (const auto It = ById.find(*Device.Fingerprint); It != ById.end())
                    Index = It->second;
            }
            else if (ClaimedLegacy.contains(Device.Address))
            {
                continue;
            }
            if (Index == Rows.size())
            {
                const bool Identified = Device.Fingerprint &&
                    (Device.Tailnet || Same || Device.TrustedLanDirect || (Phone && Device.LanShare));
                if (Phone && !Identified)
                    continue;
                Add(Identified ? &*Device.Fingerprint : nullptr, Device.Name, &Device).TrustedLanDirect =
                    !Device.Tailnet && Identified && Device.TrustedLanDirect;
            }
            else
            {
                auto& Row = Rows[Index];
                Row.Address = Device.Address;
                Row.Nearby = true;
                Row.TrustedLanDirect |= !Device.Tailnet && Device.TrustedLanDirect;
            }
            auto& Row = Rows[Index];
            if (Phone)
            {
                Row.System = Device.System;
                Row.PhoneHost = true;
                Row.PhoneModel = Device.Name;
                if (!Row.HasAlias && Device.System == "Android")
                    Row.Name = Device.MarketName.empty() ? Device.Name : Device.MarketName;
                Row.LanShare |= Device.LanShare;
                Row.PhoneReady = Device.PhoneReady;
            }
            if (Same)
                Row.Account = Row.AccountOnline = true;
        }
        const auto Rank = [](const DeviceRow& Row)
        {
            return std::tuple{Row.Pinned, Row.Trusted || Row.Account, Row.LastConnected, Row.Nearby};
        };
        std::ranges::stable_sort(Rows, std::greater{}, Rank);
        return Rows;
    }
} // namespace lr::windows::runtime
