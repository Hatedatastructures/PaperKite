#pragma once

/** @file
 * @brief 通过已验证的本机接收管道转交文件。代理仅缓存有界数据，不接收本地路径。
 */
#include <base/FileProgress.hpp>
#include <base/Types.hpp>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>

namespace lr::windows
{
    /** @brief 单次邀请绑定唯一编号。运行时与受信任的交互用户之间不共享文件句柄。 */
    class ReceiverFiles final
    {
    public:
        enum class Result { Waiting, Accepted, Full, Declined, Committed };
        using Exchange = std::function<std::optional<std::string>(std::string_view)>;
        /** @brief 开关仅由已验证的用户界面续租，退出或锁屏后自动失效。 */
        auto Enable(bool Allowed) -> void;
        [[nodiscard]] auto Enabled() const -> bool;
        /** @brief 运行时端只持有请求标识、文件大小与有界缓冲。 */
        [[nodiscard]] auto Offer(std::uint64_t Size) -> std::uint64_t;
        [[nodiscard]] auto Poll(std::uint64_t Id) -> Result;
        [[nodiscard]] auto Push(std::uint64_t Id, Bytes& Chunk) -> Result;
        auto Close(std::uint64_t Id) -> void;
        /** @brief 已核实本机管道调用者权限后调用。命令只含动作、编号与字节偏移。 */
        [[nodiscard]] auto Handle(std::string_view Command) -> std::string;
        /** @brief 仅在交互式用户进程调用。目标必须由用户选择，绝不替换已有文件。 */
        [[nodiscard]] static auto Receive(const FileProgress& Offer, const std::filesystem::path& Path,
            const Exchange& Call, std::stop_token Stop = {}) -> bool;

    private:
        mutable std::mutex Mutex_;
        Clock::time_point Until_{};
        Result State_ = Result::Declined;
        std::uint64_t Id_ = 0, Size_ = 0, Offset_ = 0, Submitted_ = 0;
        std::deque<Bytes> Queue_;
    };
}
