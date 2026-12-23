#pragma once

#include <flutter/binary_messenger.h>
#include <windows.h>

#include <memory>

class WorkspaceBridge
{
public:
    static constexpr UINT FinishClosing = WM_APP + 0x154;
    static constexpr UINT ReceiverNetworkChanged = WM_APP + 0x156;
    /// 复用主窗打开设置页；由桥接在 Flutter 首帧或就绪后处理。
    static constexpr UINT ShowWorkspaceSettings = WM_APP + 0x15A;
    /// 复用主窗打开本机接收入口，不创建独立窗口。
    static constexpr UINT ShowWorkspaceReceiver = WM_APP + 0x15B;

    WorkspaceBridge(flutter::BinaryMessenger* Messenger, HWND Window, bool Receiver = false);
    ~WorkspaceBridge();
    bool DeferCloseForFilePicker() noexcept;
    void ShowReceiver(bool Visible, HWND Workspace = nullptr) noexcept;
    bool ReceiverViewVisible() const noexcept;
    /// 同步宿主实际启用的材质及系统强调色，未变化时不通知 Flutter。
    void SetBackdropActive(bool Active) noexcept;
    void HandleMessage(UINT Message, WPARAM Parameter, LPARAM Value) noexcept;

private:
    struct State;
    std::unique_ptr<State> Implementation;
};
