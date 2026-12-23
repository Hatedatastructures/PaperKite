#include <platform/windows/detail/desktop/SessionMetricsView.hpp>
#include <platform/windows/detail/desktop/SessionIds.hpp>

#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace
{
    namespace Ui = lr::windows::detail;
    auto Check(bool Valid, const char* Failure) -> void
    {
        if (!Valid) throw std::runtime_error(Failure);
    }

    auto Save(const Ui::GlassSurface& Canvas, const std::filesystem::path& Path) -> void
    {
        BITMAPINFOHEADER Info{};
        Info.biSize = sizeof(Info);
        Info.biWidth = Canvas.Width;
        Info.biHeight = -Canvas.Height;
        Info.biPlanes = 1;
        Info.biBitCount = 32;
        Info.biSizeImage = static_cast<DWORD>(Canvas.Width * Canvas.Height * 4);
        constexpr DWORD Offset = sizeof(BITMAPFILEHEADER) + sizeof(Info);
        const BITMAPFILEHEADER Header{0x4d42, Offset + Info.biSizeImage, 0, 0, Offset};
        std::ofstream File(Path, std::ios::binary);
        File.exceptions(std::ios::failbit | std::ios::badbit);
        File.write(reinterpret_cast<const char*>(&Header), sizeof(Header));
        File.write(reinterpret_cast<const char*>(&Info), sizeof(Info));
        GdiFlush();
        for (int Y = 0; Y < Canvas.Height; ++Y)
        {
            File.write(reinterpret_cast<const char*>(Canvas.Pixels + Y * Canvas.Stride), Canvas.Width * 4);
        }
    }
}

int main(int Count, char** Arguments)
try
{
    lr::windows::SessionMetrics M;
    M.ReceiveFps = 59.9;
    M.RtpMbps = 12.35;
    M.MediaRttMs = 18.4;
    M.LanBytes = 53729010;
    M.BytesPerSecond = 1557000;
    M.Codec = L"H.265 4:4:4";
    const auto Labels = Ui::MetricText(M);
    Check(Labels[0] == L"60 fps" && Labels[1].ends_with(L" Mbps") && Labels[2] == L"18 ms" &&
        Labels[3] == L"93 MB/分钟" && Labels[4] == L"局域网 53.7 MB", "sample units");
    for (int Dpi : {96, 120, 144, 192})
    {
        const auto Px = [Dpi](int Dips) { return MulDiv(Dips, Dpi, 96); };
        const auto Face = CreateFontW(-Px(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
            L"Microsoft YaHei UI");
        Check(Face != nullptr, "font");
        for (bool Dark : {false, true})
        {
            const auto Ink = Ui::SelectSessionPalette(Dark, false, {RGB(0, 102, 174), RGB(91, 187, 255)});
            for (int Width : {48, 120, 300, 480, 620})
            {
                Ui::GlassSurface Canvas(nullptr, Px(Width), Px(Ui::CaptionHeight), false, Ink.Chrome);
                const auto Items = Ui::PaintMetrics(Canvas, M, Ink, nullptr, Face, Dpi);
                Check(Items <= 5 && (Width < 480 || Items == 5), "missing or overflowing cell");
                if (Count == 2 && Dpi == 192 && Width == 620)
                {
                    Save(Canvas, std::filesystem::path(Arguments[1]) / (Dark ? "metrics-dark.bmp" : "metrics.bmp"));
                }
            }
        }
        DeleteObject(Face);
    }
    M.Lan = false;
    M.OtherBytes = 112500;
    M.BytesPerSecond = 2100;
    M.RtpMbps = .029;
    Check(Ui::MetricText(M)[1] == L"29 Kbps" && Ui::MetricText(M)[3] == L"126 KB/分钟" &&
        Ui::MetricText(M)[4].starts_with(L"合计"), "dynamic usage");
    M.BytesPerSecond = 4;
    M.LanBytes = 0;
    Check(Ui::MetricText(M)[3] == L"240 B/分钟" && Ui::MetricText(M)[4].starts_with(L"其他网络"),
        "tiny non-LAN packets under one KB per minute");
    M.BytesPerSecond = M.RtpMbps = -1;
    Check(Ui::MetricText(M)[3].starts_with(L"—") && Ui::MetricText(M)[1].starts_with(L"—"), "unavailable counters");
    std::cout << "PASS 40 real GDI paints, integer projection and small rates\n";
    return 0;
}
catch (const std::exception& Error)
{
    std::cerr << Error.what() << '\n';
    return 1;
}
