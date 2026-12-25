#pragma once

/** @file
 * @brief 工作区的可选偏好单独恢复。身份、信任、登录和授权不得经过此路径。
 */

#include <platform/windows/Credentials.hpp>
#include <platform/windows/Desktop.hpp>
#include <platform/windows/DevicePreferences.hpp>
#include <platform/windows/Network.hpp>

#include <windows.h>

#include <algorithm>
#include <system_error>

namespace lr::windows
{
    /** @brief 首次读取不写磁盘。旧偏好失效时，后续保存使用独立的 DPAPI 文件，保留原件。 */
    class PreferenceFile
    {
    public:
        /** @brief 工作区优先恢复原件，机器接收需保留用户在副本中明确保存的停用等决定。 */
        enum class Priority { Original, Recovery };

        [[nodiscard]] static auto RecoveryPath(std::filesystem::path Original)
            -> std::filesystem::path
        {
            Original.replace_extension(L".recovered.bin");
            return Original;
        }

        template <class Reader>
        auto Read(const std::filesystem::path& Original, Reader Decode, Priority First = Priority::Original)
            -> decltype(Decode(Original))
        {
            SavePath_.clear();
            Recovered_ = false;
            NeedsSetup_ = false;
            Retryable_ = false;
            Error_ = 0;
            const auto Recovery = RecoveryPath(Original);
            try
            {
                if ((First == Priority::Original && std::filesystem::exists(Original)) ||
                    !std::filesystem::exists(Recovery))
                {
                    auto Value = Decode(Original);
                    SavePath_ = Original;
                    return Value;
                }
            }
            catch (const ProtectedDataError& Failure)
            {
                Error_ = Failure.Code;
            }
            catch (const std::system_error& Failure)
            {
                // 暂时锁定或访问受限不能当作首次启动，也不应留下与原件竞争的版本。
                RequireReload(Failure.code());
                return {};
            }
            catch (const std::runtime_error&)
            {
                // 格式、长度或版本无效。只对调用方指定的单项偏好使用默认值。
            }
            Recovered_ = true;
            try
            {
                NeedsSetup_ = !std::filesystem::exists(Recovery);
                auto Value = Decode(Recovery);
                SavePath_ = Recovery;
                return Value;
            }
            catch (const std::system_error& Failure)
            {
                RequireReload(Failure.code());
                return {};
            }
            catch (const std::runtime_error&)
            {
                // 恢复副本也不可读，保持两份文件不变。
                NeedsSetup_ = true;
                return {};
            }
        }

        [[nodiscard]] auto ForSave() const -> const std::filesystem::path&
        {
            if (SavePath_.empty())
                throw std::runtime_error("无法安全写入此项偏好，原文件已保留。请关闭占用文件的程序后重试。");
            return SavePath_;
        }

        /** @brief 在 ForSave() 返回的文件成功发布后解除待确认状态。 */
        auto Saved() -> void
        {
            if (!ReadOnly())
            {
                NeedsSetup_ = false;
            }
        }

        /** @brief 文件无法访问或与已读内容不一致时，重新读取前拒绝写入。 */
        auto RequireReload(std::error_code Failure = {})
            -> void
        {
            SavePath_.clear();
            Error_ = static_cast<unsigned long>(Failure.value());
            Retryable_ = Failure.category() == std::system_category() &&
                (Error_ == ERROR_SHARING_VIOLATION || Error_ == ERROR_LOCK_VIOLATION);
            Recovered_ = true;
            NeedsSetup_ = true;
        }

        [[nodiscard]] auto Recovered() const noexcept -> bool { return Recovered_; }
        [[nodiscard]] auto NeedsSetup() const noexcept -> bool { return NeedsSetup_; }
        [[nodiscard]] auto ReadOnly() const noexcept -> bool { return SavePath_.empty(); }
        [[nodiscard]] auto Retryable() const noexcept -> bool { return Retryable_; }
        [[nodiscard]] auto Error() const noexcept -> unsigned long { return Error_; }

    private:
        std::filesystem::path SavePath_;
        bool Recovered_ = false;
        bool NeedsSetup_ = false;
        bool Retryable_ = false;
        unsigned long Error_ = 0;
    };

    [[nodiscard]] inline auto ReadSessionPreferences(const std::filesystem::path& Path) -> SessionPreferences
    {
        const auto Saved = LoadUserSettings(Path);
        if (Saved.empty())
            return {};
        if (Saved.size() == 6 && Saved[0] == 1 && Saved[1] <= static_cast<unsigned>(SessionLaunch::Remember) &&
            std::ranges::all_of(std::span(Saved).subspan(2), [](auto Byte) { return Byte < 2; }))
        {
            return {static_cast<SessionLaunch>(Saved[1]), Saved[2] != 0, Saved[3] != 0, Saved[4] != 0, Saved[5] != 0};
        }
        if (Saved.size() == 10 && Saved[0] == 2 && Saved[1] <= static_cast<unsigned>(SessionLaunch::Remember) &&
            std::ranges::all_of(std::span(Saved).subspan(2, 6), [](auto Byte) { return Byte < 2; }))
        {
            const unsigned Fps = static_cast<unsigned>(Saved[8]) | (static_cast<unsigned>(Saved[9]) << 8u);
            if (Fps != 60 && Fps != 90 && Fps != 120 && Fps != 144)
                throw ProtocolError("invalid session preferences fps");
            SessionPreferences Out{static_cast<SessionLaunch>(Saved[1]), Saved[2] != 0, Saved[3] != 0,
                Saved[4] != 0, Saved[5] != 0};
            Out.ZoomOneToOne = Saved[6] != 0;
            Out.FollowCursorPan = Saved[7] != 0;
            Out.TouchTargetFps = Fps;
            return Out;
        }
        throw ProtocolError("invalid session preferences");
    }

    [[nodiscard]] inline auto ReadAppearance(const std::filesystem::path& Path) -> std::string
    {
        const auto Mode = String(LoadUserSettings(Path));
        if (!Mode.empty() && Mode != "light" && Mode != "dark" && Mode != "system")
            throw ProtocolError("invalid appearance preference");
        return Mode;
    }
}
