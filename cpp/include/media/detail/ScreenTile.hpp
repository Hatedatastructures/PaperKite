#pragma once

/** @file
 * @brief 双端显式协商的桌面移动和小图块。所有坐标均为未缩放的 SDR 像素。
 */
#include <base/Protocol.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace lr::media::detail
{
    /** @brief 矩形坐标来自网络或采集元数据，进入 D3D 之前统一校验。 */
    struct ScreenBox
    {
        unsigned X = 0, Y = 0, W = 0, H = 0;

        [[nodiscard]] auto Fits(unsigned Width, unsigned Height) const noexcept -> bool
        {
            return W && H && X < Width && Y < Height && W <= Width - X && H <= Height - Y;
        }
    };

    /** @brief 用上一张合成画面的一个矩形填充新位置，允许源和目标重叠。 */
    struct ScreenMove
    {
        ScreenBox From;
        unsigned X = 0, Y = 0;

        [[nodiscard]] auto Fits(unsigned Width, unsigned Height) const noexcept -> bool
        {
            return From.Fits(Width, Height) && ScreenBox{X, Y, From.W, From.H}.Fits(Width, Height) &&
                (From.X != X || From.Y != Y);
        }
    };

    /** @brief 保存一小块完整 BGRA。超出时间或大小预算时改走现有视频编码器。 */
    struct ScreenTile
    {
        static constexpr unsigned MaxPixels = 16384;
        static constexpr unsigned MaxBytes = 4096;
        ScreenBox Box;
        std::vector<std::uint32_t> Colors;
        std::uint32_t Reference = 0;

        [[nodiscard]] auto Fits(unsigned Width, unsigned Height) const noexcept -> bool
        {
            return Box.Fits(Width, Height) && Box.W <= MaxPixels / Box.H;
        }

        /** @brief 一字节表示最近 64 种颜色之一或 1 至 128 个相同像素，其他颜色用 RGB 字面量。 */
        [[nodiscard]] auto Encode(Bytes& Output) const -> bool
        {
            if (Colors.empty() || Colors.size() > MaxPixels || Colors.size() != Box.W * Box.H)
            {
                return false;
            }
            std::array<std::uint32_t, 64> Palette{};
            unsigned Next = 0;
            for (std::size_t I = 0; I < Colors.size();)
            {
                const auto Color = Colors[I++] | 0xff000000u;
                const auto Existing = std::ranges::find(Palette, Color);
                if (Existing == Palette.end())
                {
                    Output.push_back(64);
                    for (int Shift = 16; Shift >= 0; Shift -= 8)
                    {
                        Output.push_back(static_cast<std::uint8_t>(Color >> Shift));
                    }
                    Palette[Next++ % Palette.size()] = Color;
                }
                else
                {
                    Output.push_back(static_cast<std::uint8_t>(Existing - Palette.begin()));
                }
                const auto First = I;
                while (I < Colors.size() && I - First < 128 && (Colors[I] | 0xff000000u) == Color)
                {
                    ++I;
                }
                if (I != First)
                {
                    Output.push_back(static_cast<std::uint8_t>(127 + I - First));
                }
                if (Output.size() > MaxBytes) return false;
            }
            return true;
        }

        /** @brief 只接受能恰好填满矩形的颜色序列。失败的临时对象不得提交给呈现器。 */
        [[nodiscard]] auto Decode(std::span<const std::uint8_t> Input) -> bool
        {
            if (!Box.H || !Box.W || Box.W > MaxPixels / Box.H || Input.size() > MaxBytes) return false;
            const auto Pixels = Box.W * Box.H;
            Colors.clear();
            Colors.reserve(Pixels);
            std::array<std::uint32_t, 64> Palette{};
            unsigned Next = 0;
            for (std::size_t At = 0; At < Input.size();)
            {
                if (Colors.size() == Pixels) return false;
                const auto Code = Input[At++];
                if (Code < 64 && Palette[Code])
                {
                    Colors.push_back(Palette[Code]);
                }
                else if (Code == 64 && Input.size() - At >= 3)
                {
                    const auto Color = 0xff000000u | (std::uint32_t{Input[At]} << 16) |
                        (std::uint32_t{Input[At + 1]} << 8) | Input[At + 2];
                    At += 3;
                    Colors.push_back(Color);
                    Palette[Next++ % Palette.size()] = Color;
                }
                else if (Code >= 128 && !Colors.empty() && Code - 127u <= Pixels - Colors.size())
                {
                    const auto Last = Colors.back();
                    Colors.insert(Colors.end(), Code - 127u, Last);
                }
                else
                {
                    return false;
                }
            }
            return Colors.size() == Pixels;
        }
    };
}
