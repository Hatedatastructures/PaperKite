#pragma once

/** @file
 * @brief 机器接收的网络、网卡偏好与暂停状态。授权和身份不走偏好恢复。
 */

#include <platform/windows/detail/ReceiverInterface.hpp>
#include <platform/windows/detail/WorkspacePreferences.hpp>

#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace lr::windows
{
    /** @brief 由接收代理串行访问。每次读取和显式保存都先校验原件与恢复副本的保护。 */
    class ReceiverPreferences
    {
    public:
        using CheckPaths = void(const std::filesystem::path& Original);

        /**
         * @param Profile 已校验的接收目录。
         * @param Verify 目录和两份文件的保护检查，失败时抛出异常，禁止解码或写入。
         */
        ReceiverPreferences(const std::filesystem::path& Profile, CheckPaths& Verify)
            : NetworkPath_(Profile / L"internet.bin"), InterfacePath_(Profile / L"receiver-interface.bin"),
              Verify_(Verify)
        {
            ReadNetwork();
            ReadInterface();
        }

        [[nodiscard]] auto NetworkFile() const noexcept -> const PreferenceFile& { return NetworkFile_; }
        [[nodiscard]] auto InterfaceFile() const noexcept -> const PreferenceFile& { return InterfaceFile_; }
        [[nodiscard]] auto Network() const noexcept -> const InternetSettings& { return Network_; }
        [[nodiscard]] auto Selected() const noexcept -> const std::optional<ReceiverInterfacePreference>&
        {
            return Selected_;
        }

        /** @brief 新机缺项沿用默认接收，停用、故障或仅重读时禁止自动监听。 */
        [[nodiscard]] auto CanListen() const noexcept
            -> bool
        {
            return !Paused_ && !NetworkFile_.NeedsSetup() && !InterfaceFile_.NeedsSetup() &&
                InterfaceText_ != ReceiverInterfacePreference::Stopped;
        }

        /** @brief 重读故障项，不落盘，不解除暂停。@return 是否需向运行时重新提交网络设置。 */
        [[nodiscard]] auto ReloadUnavailable()
            -> bool
        {
            const bool ReloadNetwork = NetworkFile_.NeedsSetup();
            if (ReloadNetwork || InterfaceFile_.NeedsSetup())
            {
                Paused_ = true;
            }
            if (InterfaceFile_.NeedsSetup())
            {
                ReadInterface();
            }
            if (ReloadNetwork)
            {
                ReadNetwork();
            }
            return ReloadNetwork && !NetworkFile_.NeedsSetup();
        }

        /** @brief 仅在本机管理者确认后保存网络设置，保留不可读的原件。 */
        auto SaveNetwork(const InternetSettings& Settings)
            -> void
        {
            const auto Encoded = EncodeInternet(Settings);
            Save(NetworkFile_, NetworkPath_, Encoded,
                [&](const auto& Path) { return EncodeInternet(LoadInternet(Path)) == EncodeInternet(Network_); });
            Network_ = Settings;
        }

        /** @brief 空选择表示明确停用，即使持久化失败本进程也保持停止。 */
        auto SaveInterface(std::optional<ReceiverInterfacePreference> Selection)
            -> void
        {
            if (!Selection)
            {
                Paused_ = true;
            }
            else if (NetworkFile_.NeedsSetup())
            {
                throw std::runtime_error("receiver network requires confirmation");
            }
            const auto Text = Selection ? Selection->Encode() : std::string(ReceiverInterfacePreference::Stopped);
            (void)ReceiverInterfacePreference::Decode(Text);
            Save(InterfaceFile_, InterfacePath_, ToBytes(Text),
                [&](const auto& Path) { return LoadInterface(Path) == InterfaceText_; });
            InterfaceText_ = Text;
            Selected_ = std::move(Selection);
            Paused_ = !Selected_;
        }

    private:
        static constexpr auto Priority = PreferenceFile::Priority::Recovery;

        [[nodiscard]] static auto LoadInterface(const std::filesystem::path& Path)
            -> std::string
        {
            const auto Text = String(LoadUserSettings(Path));
            if (Text.empty() && std::filesystem::exists(Path))
            {
                throw ProtocolError("empty saved receiver interface");
            }
            (void)ReceiverInterfacePreference::Decode(Text);
            return Text;
        }

        template <class Reader>
        auto Read(PreferenceFile& File, const std::filesystem::path& Original, Reader Decode)
            -> decltype(Decode(Original))
        {
            try
            {
                Verify_(Original);
            }
            catch (const std::system_error& Failure)
            {
                File.RequireReload(Failure.code());
                return {};
            }
            catch (const std::runtime_error&)
            {
                // 校验未通过时两份都不读，更不能把路径错误当作普通的损坏原件。
                File.RequireReload();
                return {};
            }
            return File.Read(Original, Decode, Priority);
        }

        auto ReadNetwork()
            -> void
        {
            Network_ = Read(NetworkFile_, NetworkPath_, LoadInternet);
            if (NetworkFile_.NeedsSetup())
            {
                Network_.RouteMode = RouteMode::Lan;
            }
        }

        auto ReadInterface()
            -> void
        {
            InterfaceText_ = Read(InterfaceFile_, InterfacePath_, LoadInterface);
            Selected_ = ReceiverInterfacePreference::Decode(InterfaceText_);
        }

        template <class Matches>
        auto Save(PreferenceFile& File, const std::filesystem::path& Original, const Bytes& Encoded,
            Matches Unchanged)
            -> void
        {
            // 释放文件锁不代表界面已拿到原设置。只读项必须先由获授权的用户重读。
            const auto Target = File.ForSave();
            PreferenceFile Current;
            const bool Same = Read(Current, Original, Unchanged);
            if (Current.ReadOnly())
            {
                File = std::move(Current);
                throw std::runtime_error("receiver preference cannot be read");
            }
            if (Current.ForSave() != Target || Current.NeedsSetup() != File.NeedsSetup() ||
                (!Current.NeedsSetup() && !Same))
            {
                File.RequireReload();
                throw std::runtime_error("receiver preference changed before save");
            }
            try
            {
                SaveUserSettings(Target, Encoded);
                Verify_(Original);
            }
            catch (const std::system_error& Failure)
            {
                File.RequireReload(Failure.code());
                throw;
            }
            catch (const std::runtime_error&)
            {
                File.RequireReload();
                throw;
            }
            File = std::move(Current);
            File.Saved();
        }

        const std::filesystem::path NetworkPath_;
        const std::filesystem::path InterfacePath_;
        CheckPaths& Verify_;
        PreferenceFile NetworkFile_;
        PreferenceFile InterfaceFile_;
        InternetSettings Network_;
        std::string InterfaceText_;
        std::optional<ReceiverInterfacePreference> Selected_;
        bool Paused_ = false;
    };
}
