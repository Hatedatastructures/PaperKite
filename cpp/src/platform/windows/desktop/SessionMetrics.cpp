#include <platform/windows/detail/desktop/SessionMetricsView.hpp>
#include <platform/windows/detail/desktop/SessionState.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cwchar>

namespace lr::windows::detail
{
    namespace
    {
        auto Number(double Value, int Decimals = 0) -> std::wstring
        {
            if (!std::isfinite(Value) || Value < 0) return L"—";
            wchar_t Text[48]{};
            swprintf_s(Text, L"%.*f", Decimals, std::min(Value, 999999999.));
            return Text;
        }

        auto Volume(std::uint64_t Bytes) -> std::wstring
        {
            if (Bytes >= 1000000000) return Number(Bytes / 1e9, 2) + L" GB";
            if (Bytes >= 1000000) return Number(Bytes / 1e6, 1) + L" MB";
            if (Bytes >= 1000) return Number(Bytes / 1e3) + L" KB";
            return std::to_wstring(Bytes) + L" B";
        }

        auto Icon(GlassSurface& Canvas, unsigned Index, int X, int Size, COLORREF Ink) -> void
        {
            const float Unit = static_cast<float>(Size) / 18.f;
            const float Top = (Canvas.Height - Size) * .5f;
            const auto Line = [&](float A, float B, float C, float D)
            {
                Canvas.StrokeLine(X + A * Unit, Top + B * Unit, X + C * Unit, Top + D * Unit,
                    1.55f * Unit, Ink);
            };
            const auto Circle = [&](float Radius)
            {
                for (unsigned Step = 0; Step < 24; ++Step)
                {
                    const float A = Step * .26179939f;
                    const float B = (Step + 1) * .26179939f;
                    Line(9 + Radius * std::cos(A), 9 + Radius * std::sin(A),
                        9 + Radius * std::cos(B), 9 + Radius * std::sin(B));
                }
            };
            switch (Index)
            {
            case 0:
                Line(2, 3, 16, 3); Line(16, 3, 16, 13); Line(16, 13, 2, 13); Line(2, 13, 2, 3);
                Line(6, 16, 12, 16); Line(5, 9, 7, 7); Line(7, 7, 9, 9); Line(9, 9, 13, 6);
                break;
            case 1:
                Line(1.5f, 12, 5, 12); Line(5, 12, 7.5f, 4); Line(7.5f, 4, 10, 14);
                Line(10, 14, 13, 7); Line(13, 7, 14, 10); Line(14, 10, 17, 10);
                break;
            case 2:
                for (unsigned I = 0; I < 4; ++I) Line(3 + 4.f * I, 15, 3 + 4.f * I, 12 - 3.f * I);
                break;
            case 3:
                Circle(7); Line(9, 5, 9, 9); Line(9, 9, 12, 11);
                break;
            case 4:
                Line(5, 15, 5, 3); Line(2, 6, 5, 3); Line(8, 6, 5, 3);
                Line(13, 3, 13, 15); Line(10, 12, 13, 15); Line(16, 12, 13, 15);
                break;
            }
        }
    }

    auto MetricText(const SessionMetrics& M, bool Compact) -> MetricLabels
    {
        const auto Rtt = M.FastInputActive && M.InputRttMs >= 0 ? M.InputRttMs :
            M.MediaRttMs >= 0 ? M.MediaRttMs : M.SignalingRttMs;
        const auto Minute = M.BytesPerSecond * 60.;
        const auto Rate = M.RtpMbps > 0. && M.RtpMbps < 1.
            ? Number(M.RtpMbps * 1000.) + (Compact ? L" Kb/s" : L" Kbps")
            : Number(M.RtpMbps, M.RtpMbps > 0 && M.RtpMbps < 100 ? 1 : 0) + (Compact ? L" Mb/s" : L" Mbps");
        const auto Estimate = Minute > 0 && Minute < 1000 ? Number(Minute) + L" B"
            : Minute > 0 && Minute < 1000000 ? Number(Minute / 1000.) + L" KB"
                                                            : Number(Minute / 1000000.) + L" MB";
        const auto Total = M.LanBytes + M.OtherBytes;
        const auto Network = M.LanBytes && M.OtherBytes ? L"合计 " : M.Lan ? L"局域网 " : L"其他网络 ";
        return {Number(M.ReceiveFps >= 0 ? M.ReceiveFps : M.SendFps) + L" fps", Rate,
            Number(Rtt, Rtt > 0 && Rtt < 10 && !Compact ? 1 : 0) + L" ms",
            Estimate + (Compact ? L"/分" : L"/分钟"), (Compact ? L"" : Network) + Volume(Total)};
    }

    auto PaintMetrics(GlassSurface& Canvas, const SessionMetrics& Metrics, const SessionPalette& Colors,
        HWND Owner, HFONT Face, int Dpi) -> unsigned
    {
        if (!Canvas.MemDc || !Face || Canvas.Width <= 0) return 0;
        const auto Px = [Dpi](int Dips) { return MulDiv(Dips, Dpi, 96); };
        const auto Measure = [&](const std::wstring& Label)
        {
            SIZE Size{};
            auto Previous = SelectObject(Canvas.MemDc, Face);
            GetTextExtentPoint32W(Canvas.MemDc, Label.data(), static_cast<int>(Label.size()), &Size);
            SelectObject(Canvas.MemDc, Previous);
            return static_cast<int>(Size.cx) + Px(3);
        };
        auto Labels = MetricText(Metrics);
        int Natural = Px(4 * 17 + 5 * 21);
        for (const auto& Label : Labels) Natural += Measure(Label);
        const bool Compact = Canvas.Width < Natural;
        if (Compact) Labels = MetricText(Metrics, true);
        const int Gap = Px(Compact ? 10 : 17);
        const int Size = Px(15);
        const bool Glyphs = Canvas.Width >= Px(315);
        constexpr UINT Flags = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_LEFT;
        unsigned Shown = 0;
        int X = 0;
        for (unsigned I = 0; I < Labels.size(); ++I)
        {
            const int Left = X + (Glyphs ? Size + Px(5) : 0);
            const int Right = Left + Measure(Labels[I]);
            if (Right > Canvas.Width) break;
            const double Rtt = Metrics.FastInputActive && Metrics.InputRttMs >= 0 ? Metrics.InputRttMs :
                Metrics.MediaRttMs >= 0 ? Metrics.MediaRttMs : Metrics.SignalingRttMs;
            const auto Ink = I == 2 ? (Rtt >= 200 ? Colors.Danger : Rtt >= 0 ? Colors.Receive : Colors.Muted) : Colors.Accent;
            if (Glyphs) Icon(Canvas, I, X, Size, Ink);
            Canvas.RenderText(Owner, Face, Labels[I].c_str(), {Left, 0, Right, Canvas.Height}, Colors.Text, Flags);
            X = Right + Gap;
            ++Shown;
        }
        if (Shown == Labels.size() && !Metrics.Codec.empty() && X + Measure(Metrics.Codec) <= Canvas.Width)
        {
            Canvas.RenderText(Owner, Face, Metrics.Codec.c_str(), {X, 0, Canvas.Width, Canvas.Height}, Colors.Muted, Flags);
        }
        return Shown;
    }
}

namespace lr::windows
{
    auto SessionWindow::State::DrawCaptionMetrics(const DRAWITEMSTRUCT& Item) const -> void
    {
        detail::GlassSurface Canvas(Item.hDC, Item.rcItem.right - Item.rcItem.left,
            Item.rcItem.bottom - Item.rcItem.top, MicaActive, Colors.Chrome);
        if (Ready && !CanRetry)
        {
            detail::PaintMetrics(Canvas, LatestMetrics, Colors, Window, SmallFont ? SmallFont : Font, CachedDpi);
        }
        Canvas.BlitTo(Item.hDC, Item.rcItem.left, Item.rcItem.top);
    }
}
