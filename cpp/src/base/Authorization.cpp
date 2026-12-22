#include <base/Authorization.hpp>

#include <algorithm>

namespace lr
{

    TrustRegistry::TrustRegistry(std::vector<Peer> InitialPeers) : TrustedPeers(std::move(InitialPeers))
    {
        std::ranges::sort(TrustedPeers, {}, &Peer::Fingerprint);
        if (std::ranges::adjacent_find(TrustedPeers, {}, &Peer::Fingerprint) != TrustedPeers.end())
        {
            throw ProtocolError("duplicate trusted identity");
        }
    }

    const Peer* TrustRegistry::Find(const Digest& Fingerprint) const
    {
        const auto Result = std::ranges::find(TrustedPeers, Fingerprint, &Peer::Fingerprint);
        return Result == TrustedPeers.end() ? nullptr : &*Result;
    }

    void TrustRegistry::Add(Peer Entry)
    {
        if (Find(Entry.Fingerprint))
            throw ProtocolError("identity already trusted");
        TrustedPeers.push_back(std::move(Entry));
    }

    bool TrustRegistry::Revoke(const Digest& Fingerprint)
    {
        const auto OldSize = TrustedPeers.size();
        std::erase_if(TrustedPeers, [&](const Peer& Entry) { return Entry.Fingerprint == Fingerprint; });
        return TrustedPeers.size() != OldSize;
    }

    void TrustRegistry::SetDirect(const Digest& Fingerprint, bool Enabled)
    {
        auto* Entry = const_cast<Peer*>(Find(Fingerprint));
        if (!Entry)
            throw ProtocolError("unknown trusted identity");
        Entry->Direct = Enabled;
    }

    bool SessionStateMachine::Transition(Phase Next)
    {
        if (!CanTransition(State, Next))
            return false;
        State = Next;
        return true;
    }

    void SessionStateMachine::Restart()
    {
        ++ActiveGeneration;
        State = Phase::Reconnecting;
    }

    void SessionStateMachine::Disconnect()
    {
        ++ActiveGeneration;
        State = Phase::Disconnected;
    }

    bool SessionStateMachine::Accepts(std::uint64_t CallbackGeneration) const
    {
        return CallbackGeneration == ActiveGeneration && State != Phase::Disconnected;
    }

} // namespace lr
