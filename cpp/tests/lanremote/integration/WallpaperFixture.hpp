#pragma once

#include <platform/windows/detail/PreviewSnapshot.hpp>

#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace wallpaper_fixture
{
    // 两种截然不同的合成桌面。显式指定本地文件，不触碰当前用户的真实桌面或主题。
    inline auto WriteBitmap(const std::filesystem::path& Path, unsigned Width, unsigned Height, bool Warm,
        bool Texture = false) -> void
    {
        BITMAPINFOHEADER Info{};
        Info.biSize = sizeof(Info);
        Info.biWidth = static_cast<LONG>(Width);
        Info.biHeight = -static_cast<LONG>(Height);
        Info.biPlanes = 1;
        Info.biBitCount = 32;
        constexpr DWORD Offset = sizeof(BITMAPFILEHEADER) + sizeof(Info);
        const BITMAPFILEHEADER Header{0x4d42, Offset + Width * Height * 4, 0, 0, Offset};
        std::ofstream File(Path, std::ios::binary | std::ios::trunc);
        File.exceptions(std::ios::failbit | std::ios::badbit);
        File.write(reinterpret_cast<const char*>(&Header), sizeof(Header));
        File.write(reinterpret_cast<const char*>(&Info), sizeof(Info));
        // 渐变、曲线和纯色区域用于核对缩放、JPEG 限额及透明入口。
        std::vector<DWORD> Pixels(static_cast<std::size_t>(Width) * Height);
        for (unsigned X = 0; X < Width; ++X)
        {
            const double U = static_cast<double>(X) / Width;
            const double Center = U - (Warm ? .68 : .29);
            const auto Ridge = [](double T) {
                return .068 * std::sin(9 * T) + .021 * std::sin(30 * T) + .008 * std::sin(87 * T)
                    + .002 * std::sin(201 * T) + .0014 * std::sin(710 * T);
            };
            const auto Back = .53 - .48 * Center * Center + Ridge(U);
            const auto Middle = .65 - .24 * (U - .51) * (U - .51) + Ridge(U + 1.5);
            const auto Front = .79 - .28 * U * U + Ridge(U + .36);
            for (unsigned Y = 0; Y < Height; ++Y)
            {
                const auto V = static_cast<double>(Y) / Height;
                const auto Sky = static_cast<unsigned>(V * 132);
                const auto Radius = (V - .34) * (V - .34) + Center * Center * 3.16;
                const DWORD Color = V > Front ? (Warm ? 0x302435 : 0x062634)
                    : V > Middle ? (Warm ? 0x834454 : 0x07566d)
                    : V > Back ? (Warm ? 0xd67463 : 0x369494)
                    : Radius < .011 ? 0xfffce1
                    : Warm ? RGB(114 + Sky, 95 + Sky, 250) : RGB(156 + Sky, 98 + Sky, 12 + Sky);
                auto& Pixel = Pixels[Y * Width + X];
                Pixel = Color;
                if (Texture)
                {
                    // 两像素纹理和细线让旧的单帧预算触发降级，复现照片缩小后又被放大的问题。
                    const auto Hash = (X / 2 * 18803u ^ Y / 2 * 59369u) * 2654435761u;
                    const int Grain = static_cast<int>(Hash >> 26) - 32;
                    const int Shade = Grain + (X % 20 == 0 || Y % 20 == 0 ? 35 : 0);
                    const auto Tone = [Shade](int Value) { return std::clamp(Value + Shade, 0, 255); };
                    Pixel = RGB(Tone(GetRValue(Color)), Tone(GetGValue(Color)), Tone(GetBValue(Color)));
                }
            }
        }
        File.write(reinterpret_cast<const char*>(Pixels.data()), static_cast<std::streamsize>(Pixels.size() * 4));
    }

    struct Source
    {
        std::filesystem::path Path;
        lr::windows::PreviewSampler Sampler;
        std::atomic_uint Reads = 0;
        std::atomic_uint Invalid = 0;

        auto Read() -> lr::Bytes
        {
            ++Reads;
            const auto Frame = Sampler.LoadWallpaper(Path.native());
            if (!Frame) return {};
            auto Reply = lr::windows::EncodePreviewFrame(*Frame);
            switch (Invalid.load())
            {
            case 1: Reply.resize(11); break;
            case 2: Reply[8] = 0xff; break;
            case 3: Reply[9] ^= 1; break;
            case 4: Reply.back() = 0; break;
            case 5: Reply.resize(13 + lr::windows::PreviewSampler::NativeBytes); break;
            case 6: return {};
            }
            return Reply;
        }
    };
}
