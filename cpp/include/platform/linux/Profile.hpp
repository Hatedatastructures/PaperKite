#pragma once

#include <base/Pairing.hpp>
#include <network/signaling/Identity.hpp>

#include <gio/gio.h>

#include <functional>
#include <string>
#include <vector>

namespace lanremote
{

    struct Profile
    {
        lr::Identity Identity;
        std::vector<lr::Peer> Peers;
        std::function<void(const std::vector<lr::Peer>&)> Persist;
        bool Persistent;
    };

    // May prompt the user's keyring. Only call from a worker.
    Profile LoadProfile(const std::string& Name, GCancellable* Cancel);

} // namespace lanremote
