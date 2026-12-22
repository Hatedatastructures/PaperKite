#pragma once
#include <base/Quality.hpp>

#include <base/Protocol.hpp>

#include <filesystem>
#include <map>

namespace lr::windows
{

    struct DevicePreference
    {
        std::string Alias;
        bool Pinned = false;
        std::int64_t LastConnected = 0;
    };

    using DevicePreferences = std::map<Digest, DevicePreference>;
    DevicePreferences LoadDevicePreferences(const std::filesystem::path& Path);
    void SaveDevicePreferences(const std::filesystem::path& Path, const DevicePreferences& Preferences);
    VideoConfig LoadQuality(const std::filesystem::path& Path, QualityPolicy* Policy = nullptr);
    void SaveQuality(const std::filesystem::path& Path, const VideoConfig& Value,
        const QualityPolicy* Policy = nullptr);

} // namespace lr::windows
