#pragma once

#include <base/FileProgress.hpp>
#include <network/signaling/Control.hpp>

#include <filesystem>

namespace lr::windows
{
    class ReceiverFiles;

    class FileLink
    {
    public:
        /** @brief 设置状态通知，以及应在本地读写文件前检查的授权条件。 */
        FileLink(std::function<void()> Changed, std::function<bool()> DesktopAvailable,
            std::function<bool()> AllowIncoming = {}, std::shared_ptr<ReceiverFiles> Relay = {});
        ~FileLink();

        // All calls and continuations run on the session's I/O executor.
        [[nodiscard]] bool Available() const;
        [[nodiscard]] bool Running() const;
        [[nodiscard]] bool Transferring() const;
        [[nodiscard]] FileProgress Progress() const;
        void SetRateLimit(unsigned Kbps);
        asio::awaitable<void> Run(std::shared_ptr<ControlChannel> Channel, bool Host,
            bool FilesOnly = false);
        void Offer(const std::filesystem::path& Source);
        void OfferBitmap(Bytes Bitmap);
        void PeerHasOffer();
        void Decide(std::uint64_t Id, std::optional<std::filesystem::path> Destination);
        void Cancel(std::uint64_t Id);
        void Close();

    private:
        struct State;
        std::unique_ptr<State> Implementation;
    };

} // namespace lr::windows
