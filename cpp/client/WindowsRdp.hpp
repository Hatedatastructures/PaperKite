#pragma once

/** @file
 * @brief 用户明确确认后，显式启动 Windows 系统目录中的远程桌面客户端。
 */

#include <base/Pairing.hpp>
#include <platform/windows/System.hpp>

#include <cstddef>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <windows.h>

namespace workspace::WindowsRdp
{
    /** @brief 判断发现应答中的系统名是否属于 Windows。 */
    [[nodiscard]] inline auto IsWindowsSystem(std::string_view System) -> bool
    {
        return System.size() >= 3 && (System[0] == 'W' || System[0] == 'w') &&
            (System[1] == 'i' || System[1] == 'I') && (System[2] == 'n' || System[2] == 'N');
    }

    /**
     * @brief 以 /v: 加规范点分 IPv4 组成 Windows 远程桌面的唯一参数。
     * @param Address 已由当前发现结果核对的纯数字 IPv4 地址。
     * @return 不包含端口、用户名或其他选项的参数文本。
     */
    [[nodiscard]] inline auto Arguments(lr::IPv4 Address) -> std::wstring
    {
        return L"/v:" + lr::windows::Wide(Address.Str());
    }

    /**
     * @brief 只调用 GetSystemDirectoryW 返回的系统目录 mstsc.exe，使用 CreateProcessW 直接启动。
     *
     * 不经过 shell，不提供凭据，不修改系统设置，也不回退到别的客户端路径。
     * @param Address 已通过信任、地址、会话和路由核验的主机 IPv4。
     * @throws std::runtime_error 系统目录客户端缺失或无法启动时抛出。
     */
    inline auto Launch(lr::IPv4 Address) -> void
    {
        wchar_t Directory[MAX_PATH]{};
        const auto Length = GetSystemDirectoryW(Directory, static_cast<UINT>(std::size(Directory)));
        if (Length == 0 || Length >= std::size(Directory))
        {
            throw std::runtime_error("无法确定 Windows 系统目录。");
        }
        const auto Program = std::wstring(Directory, Length) + L"\\mstsc.exe";
        const auto Attributes = GetFileAttributesW(Program.c_str());
        if (Attributes == INVALID_FILE_ATTRIBUTES || (Attributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
        {
            throw std::runtime_error("Windows 系统目录中没有远程桌面客户端。");
        }
        auto Command = L"\"" + Program + L"\" " + Arguments(Address);
        STARTUPINFOW Startup{};
        Startup.cb = sizeof(Startup);
        PROCESS_INFORMATION Process{};
        if (!CreateProcessW(Program.c_str(), Command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                &Startup, &Process))
        {
            throw std::runtime_error("无法启动 Windows 远程桌面连接。");
        }
        CloseHandle(Process.hThread);
        CloseHandle(Process.hProcess);
    }
} // namespace workspace::WindowsRdp
