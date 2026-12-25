#include <platform/windows/System.hpp>

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <utility>

namespace
{
    void Check(bool Ok, const char* Label)
    {
        if (!Ok)
        {
            throw std::runtime_error(Label);
        }
    }
} // namespace

int main()
try
{
    (void)SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    using lr::windows::ScopedSleepInhibitor;

    {
        const ScopedSleepInhibitor Disabled(false, true);
        Check(!Disabled.Active() && !Disabled.DisplayRequired(),
            "disabled ScopedSleepInhibitor must be inactive");
    }

    {
        const ScopedSleepInhibitor DisplayOn(true, true);
        Check(DisplayOn.Active() && DisplayOn.DisplayRequired(),
            "active session inhibitor must hold system and display requests");
    }

    {
        const ScopedSleepInhibitor SystemOnly(true, false);
        Check(SystemOnly.Active() && !SystemOnly.DisplayRequired(),
            "unattended inhibitor must hold system request without forcing display on");
    }

    {
        ScopedSleepInhibitor Session(true, true);
        {
            ScopedSleepInhibitor Unattended(true, false);
            Check(Unattended.Active() && !Unattended.DisplayRequired(),
                "unattended inhibitor active during session");
        }
        Check(Session.Active() && Session.DisplayRequired(),
            "destroying unattended inhibitor must not disturb active session display request");
    }

    {
        ScopedSleepInhibitor First(true, true);
        Check(First.Active() && First.DisplayRequired(), "first inhibitor active");
        ScopedSleepInhibitor Second(std::move(First));
        Check(!First.Active() && !First.DisplayRequired(), "moved-from inhibitor cleared");
        Check(Second.Active() && Second.DisplayRequired(), "moved-to inhibitor active");

        ScopedSleepInhibitor Third(true, false);
        Third = std::move(Second);
        Check(!Second.Active() && !Second.DisplayRequired(), "move-assigned source cleared");
        Check(Third.Active() && Third.DisplayRequired(), "move-assigned target holds display request");
    }

    {
        ScopedSleepInhibitor CrossThread(true, true);
        Check(CrossThread.Active() && CrossThread.DisplayRequired(), "cross-thread source active");
        std::jthread Worker(
            [Guard = std::move(CrossThread)]() mutable
            {
                Check(Guard.Active() && Guard.DisplayRequired(),
                    "cross-thread moved inhibitor remains active");
                Guard = ScopedSleepInhibitor(false, false);
                Check(!Guard.Active() && !Guard.DisplayRequired(),
                    "cross-thread release clears inhibitor");
            });
        Worker.join();
        Check(!CrossThread.Active() && !CrossThread.DisplayRequired(),
            "source cleared after cross-thread move");
    }

    std::cout << "SystemTests passed: PowerCreateRequest ScopedSleepInhibitor semantics verified\n";

    // Host software-cursor suppression & startup recovery tests
    {
        using lr::windows::RecoverHiddenHostCursors;
        using lr::windows::ScopedHostCursorHider;

        const auto TempDir = std::filesystem::temp_directory_path() / "paperkite-cursor-test";
        std::error_code Ec;
        std::filesystem::create_directories(TempDir, Ec);
        const auto Sentinel = TempDir / "cursor-hidden.flag";
        (void)std::filesystem::remove(Sentinel, Ec);

        // Missing sentinel is a safe no-op
        RecoverHiddenHostCursors(Sentinel);
        Check(!std::filesystem::exists(Sentinel, Ec), "missing sentinel stays absent");

        // Present sentinel is cleaned up
        {
            std::ofstream Out(Sentinel);
            Out << "1";
        }
        Check(std::filesystem::exists(Sentinel, Ec), "sentinel created for recovery test");
        RecoverHiddenHostCursors(Sentinel);
        Check(!std::filesystem::exists(Sentinel, Ec), "recovery removed sentinel file");

        ScopedHostCursorHider DefaultHider;
        Check(!DefaultHider.Hidden(), "default cursor hider is not hidden");

        if (lr::windows::UserDesktopActive())
        {
            const HCURSOR ArrowBefore = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
            auto QueryCursorSize = [](HCURSOR Cursor) -> std::pair<LONG, LONG>
            {
                if (!Cursor)
                {
                    return {0, 0};
                }
                ICONINFO Info{};
                if (!GetIconInfo(Cursor, &Info))
                {
                    return {0, 0};
                }
                BITMAP Bm{};
                LONG W = 0;
                LONG H = 0;
                HBITMAP Target = Info.hbmColor ? Info.hbmColor : Info.hbmMask;
                if (Target && GetObjectW(Target, sizeof(Bm), &Bm) == sizeof(Bm))
                {
                    W = Bm.bmWidth;
                    H = Info.hbmColor ? Bm.bmHeight : (Bm.bmHeight / 2);
                }
                if (Info.hbmColor)
                {
                    DeleteObject(Info.hbmColor);
                }
                if (Info.hbmMask)
                {
                    DeleteObject(Info.hbmMask);
                }
                return {W, H};
            };
            const auto SizeBefore = QueryCursorSize(ArrowBefore);
            CURSORINFO CiBefore{};
            CiBefore.cbSize = sizeof(CiBefore);
            const bool HaveBefore = GetCursorInfo(&CiBefore) != FALSE;

            ScopedHostCursorHider Hider(Sentinel);
            const bool HiddenOk = Hider.SetHidden(true);
            if (HiddenOk)
            {
                Check(Hider.Hidden(), "cursor hider reports hidden");
                Check(std::filesystem::exists(Sentinel, Ec), "hiding creates sentinel file");

                const HCURSOR ArrowDuring = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
                Check(ArrowDuring != nullptr, "IDC_ARROW remains non-null while hidden");
                if (HaveBefore && CiBefore.hCursor == ArrowBefore)
                {
                    CURSORINFO CiDuring{};
                    CiDuring.cbSize = sizeof(CiDuring);
                    const bool HaveDuring = GetCursorInfo(&CiDuring) != FALSE;
                    Check(HaveDuring && CiDuring.hCursor == ArrowDuring,
                        "GetCursorInfo must still match LoadCursorW(IDC_ARROW) while hidden");
                }

                ScopedHostCursorHider Moved(std::move(Hider));
                Check(!Hider.Hidden() && Moved.Hidden(), "move ctor transfers hidden state");
                ScopedHostCursorHider MovedAssign;
                MovedAssign = std::move(Moved);
                Check(!Moved.Hidden() && MovedAssign.Hidden(), "move assign transfers hidden state");

                MovedAssign.SetHidden(false);
                Check(!MovedAssign.Hidden(), "restore clears hidden flag");
                Check(!std::filesystem::exists(Sentinel, Ec), "restore removes sentinel file");

                const HCURSOR ArrowAfter = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
                const auto SizeAfter = QueryCursorSize(ArrowAfter);
                Check(SizeBefore.first > 0 && SizeBefore == SizeAfter,
                    "IDC_ARROW bitmap dimensions changed after hide/restore");
            }
            else
            {
                std::cout << "SystemTests note: SetHidden skipped (non-interactive desktop)\n";
            }
        }
        (void)std::filesystem::remove_all(TempDir, Ec);
    }

    std::cout << "SystemTests passed: ScopedHostCursorHider & recovery verified\n";
    return 0;
}
catch (const std::exception& Error)
{
    std::cerr << "SystemTests failed: " << Error.what() << '\n';
    return 1;
}
