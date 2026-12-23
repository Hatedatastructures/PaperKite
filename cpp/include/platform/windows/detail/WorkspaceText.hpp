#pragma once

#include <platform/windows/Runtime.hpp>

namespace lr::windows
{

    std::wstring PhaseText(Phase Phase);
    const wchar_t* RouteText(MediaRoute Route);
    const wchar_t* SignalingText(const SessionInfo& Session);
    bool CanPairPublicly(const InternetSettings& Settings, const DesktopState& State);
    std::wstring StatusText(std::string_view Message);
    std::wstring WorkspaceError(const std::exception& Error);

} // namespace lr::windows
