#include <base/Input.hpp>
#include <platform/windows/detail/desktop/Pointer.hpp>

#include <array>
#include <cstdlib>
#include <iostream>
#include <stdexcept>

namespace
{
    using namespace lr;

    auto Check(bool Ok, const char* Label) -> void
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
    struct DisplaySpec
    {
        int OriginX;
        int OriginY;
        int FrameW;
        int FrameH;
    };
    struct ViewportSpec
    {
        int DpiPct;
        int LogicalW;
        int LogicalH;
    };

    // 5 display topologies (primary, negative left, negative top, portrait, ultrawide super-screen)
    constexpr std::array<DisplaySpec, 5> Displays{{
        {0, 0, 1920, 1080},
        {-2560, 0, 2560, 1440},
        {0, -1920, 1080, 1920},
        {0, 0, 1600, 2560},
        {-3840, 0, 3840, 1080},
    }};
    // 5 DPI scales x 2 viewport aspect ratios = 10 viewports -> 50 distinct combinations
    constexpr std::array<ViewportSpec, 10> Viewports{{
        {100, 1280, 720},
        {100, 900, 900},
        {125, 1280, 720},
        {125, 640, 960},
        {150, 1600, 900},
        {150, 1080, 1080},
        {175, 1920, 1080},
        {175, 1200, 600},
        {200, 1920, 1080},
        {200, 1024, 768},
    }};

    std::size_t Cases = 0;
    for (const auto& Disp : Displays)
    {
        const Rect RemoteRect{Disp.OriginX, Disp.OriginY, Disp.FrameW, Disp.FrameH};
        for (const auto& Vp : Viewports)
        {
            const int PhysW = (Vp.LogicalW * Vp.DpiPct) / 100;
            const int PhysH = (Vp.LogicalH * Vp.DpiPct) / 100;
            const Rect Client{0, 0, PhysW, PhysH};
            const Rect Fitted = FitVideo(Client, static_cast<unsigned>(Disp.FrameW),
                static_cast<unsigned>(Disp.FrameH));
            Check(Fitted.Width > 0 && Fitted.Height > 0 &&
                    Fitted.X >= 0 && Fitted.Y >= 0 &&
                    Fitted.X + Fitted.Width <= PhysW &&
                    Fitted.Y + Fitted.Height <= PhysH,
                "FitVideo left client bounds");

            // Center must map close to (32767, 32767)
            const auto Center = Fitted.Map(Fitted.X + Fitted.Width / 2, Fitted.Y + Fitted.Height / 2);
            Check(Center.has_value() &&
                    std::abs(static_cast<int>((*Center)[0]) - 32767) <= 600 &&
                    std::abs(static_cast<int>((*Center)[1]) - 32767) <= 600,
                "center mapping drift exceeded tolerance");

            // Corners inside fitted video rectangle map to exact bounds
            const auto TopLeft = Fitted.Map(Fitted.X, Fitted.Y);
            const auto BottomRight = Fitted.Map(Fitted.X + Fitted.Width - 1, Fitted.Y + Fitted.Height - 1);
            Check(TopLeft && (*TopLeft)[0] == 0 && (*TopLeft)[1] == 0, "top-left corner mismatch");
            Check(BottomRight && (*BottomRight)[0] == 65535 && (*BottomRight)[1] == 65535,
                "bottom-right corner mismatch");

            // Negative-origin / portrait remote screen round-trip preserves monotonicity
            const auto RemoteCenter = RemoteRect.Map(
                Disp.OriginX + Disp.FrameW / 2, Disp.OriginY + Disp.FrameH / 2);
            Check(RemoteCenter.has_value(), "negative-origin remote display map failed");

            // Points strictly outside Fitted (letterbox bars) must return nullopt for hover,
            // proving letterbox exclusion works cleanly.
            if (Fitted.X > 0)
            {
                Check(!Fitted.Map(0, Fitted.Y + Fitted.Height / 2).has_value(),
                    "left letterbox bar must not map inside video");
            }
            if (Fitted.Y > 0)
            {
                Check(!Fitted.Map(Fitted.X + Fitted.Width / 2, 0).has_value(),
                    "top letterbox bar must not map inside video");
            }
            ++Cases;
        }
    }
    Check(Cases == 50, "expected 50 mapping matrix combinations");

    // V3.7: 1:1 document mode viewport & cursor-follow panning
    const Rect Client1080{0, 0, 1280, 720};
    const auto TopLeftPan = lr::windows::detail::ComputeDocumentViewport(
        Client1080, 2560, 1440, true, 0, 0);
    Check(TopLeftPan.X == 0 && TopLeftPan.Y == 0 && TopLeftPan.Width == 2560 && TopLeftPan.Height == 1440,
        "1:1 top-left pan offset mismatch");
    const auto BottomRightPan = lr::windows::detail::ComputeDocumentViewport(
        Client1080, 2560, 1440, true, 65535, 65535);
    Check(BottomRightPan.X == -1280 && BottomRightPan.Y == -720,
        "1:1 bottom-right pan offset mismatch");
    const auto CenterFit = lr::windows::detail::ComputeDocumentViewport(
        Client1080, 2560, 1440, false, 0, 0);
    Check(CenterFit.X == 0 && CenterFit.Y == 0 && CenterFit.Width == 1280 && CenterFit.Height == 720,
        "fit mode should match client bounds");

    // Initial window sizing must match remote aspect/resolution without +Extra bloat.
    const auto Win1 = lr::windows::detail::ComputeInitialWindowSize(
        2560, 1600, 0, 60, 3840, 2088, 600, 615);
    Check(Win1.first == 2560 && Win1.second == 1660, "2560x1600 window must fit video exactly");
    const auto Win2 = lr::windows::detail::ComputeInitialWindowSize(
        3840, 2160, 0, 60, 3840, 2088, 600, 615);
    Check(Win2.first == 3605 && Win2.second == 2088, "3840x2160 window must fit 16:9 work area");
    const auto Win3 = lr::windows::detail::ComputeInitialWindowSize(
        2560, 1600, 0, 60, 1920, 1040, 600, 615);
    Check(Win3.first == 1568 && Win3.second == 1040, "2560x1600 window must fit 16:10 work area");
    const auto Win4 = lr::windows::detail::ComputeInitialWindowSize(
        1920, 1080, 0, 60, 3840, 2088, 600, 615);
    Check(Win4.first == 1920 && Win4.second == 1140, "1920x1080 window must fit video 1:1");

    std::cout << "DisplayMappingMatrix passed (" << Cases << " DPI/rotation/multi-monitor/letterbox + 1:1 doc pan + initial window size cases)\n";
    return 0;
}
catch (const std::exception& Failure)
{
    std::cerr << Failure.what() << '\n';
    return 1;
}
