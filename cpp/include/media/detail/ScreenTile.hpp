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

#if defined(_M_X64) || defined(__SSE2__)
#include <emmintrin.h>
#endif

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

    /** @brief 仅用于同一 DXGI 复制会话内的连续两帧。存在移动时不得用脏区缩小比较范围。 */
    struct CaptureDamage
    {
        ScreenMove Move;
        ScreenBox Dirty;
    };

    /** @brief 保存一小块完整 BGRA。超出时间或大小预算时改走现有视频编码器。 */
    struct ScreenTile
    {
        static constexpr unsigned MaxPixels = 16384;
        static constexpr unsigned MaxBytes = 4096;
        ScreenBox Box;
        std::vector<std::uint32_t> Colors;
        std::uint32_t Reference = 0;

    private:
        /** @brief 从已经匹配的首像素起按组比较。返回额外重复数，最多 128 个，忽略透明度。 */
        [[nodiscard]] static auto Repeats(const std::uint32_t* Row, std::size_t Count, std::uint32_t Color)
            -> std::size_t
        {
            const auto Limit = std::min<std::size_t>(Count, 129);
            std::size_t I = 2;
#if defined(_M_X64) || defined(__SSE2__)
            if (Limit >= 8 && (Row[2] | 0xff000000u) == Color)
            {
                const auto Mask = _mm_set1_epi32(0x00ffffff);
                const auto Expected = _mm_set1_epi32(static_cast<int>(Color));
                const auto Difference = [&](std::size_t Offset)
                {
                    const auto Group = _mm_loadu_si128(reinterpret_cast<const __m128i*>(Row + Offset));
                    return _mm_xor_si128(Group, Expected);
                };
                for (I = 0; I + 16 <= Limit; I += 16)
                {
                    const auto A = _mm_or_si128(Difference(I), Difference(I + 4));
                    const auto B = _mm_or_si128(Difference(I + 8), Difference(I + 12));
                    const auto Rgb = _mm_and_si128(_mm_or_si128(A, B), Mask);
                    if (_mm_movemask_epi8(_mm_cmpeq_epi32(Rgb, _mm_setzero_si128())) != 0xffff) break;
                }
                for (; I + 4 <= Limit; I += 4)
                {
                    const auto Rgb = _mm_and_si128(Difference(I), Mask);
                    if (_mm_movemask_epi8(_mm_cmpeq_epi32(Rgb, _mm_setzero_si128())) != 0xffff) break;
                }
            }
#endif
            while (I < Limit && (Row[I] | 0xff000000u) == Color) ++I;
            return I - 1;
        }

    public:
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
            std::array<std::uint8_t, 256> Hint{};
            unsigned Next = 0;
            for (std::size_t I = 0; I < Colors.size();)
            {
                const auto Color = Colors[I++] | 0xff000000u;
                // 提示只用于选择首个检查的槽。碰撞和调色板轮转后仍核对真实颜色。
                auto& Slot = Hint[(Color * 2654435761u) >> 24];
                if (Palette[Slot] != Color)
                {
                    const auto End = Palette.begin() + std::min(Next, 64u);
                    const auto Existing = std::find(Palette.begin(), End, Color);
                    if (Existing == End)
                    {
                        Output.push_back(64);
                        for (int Shift = 16; Shift >= 0; Shift -= 8)
                        {
                            Output.push_back(static_cast<std::uint8_t>(Color >> Shift));
                        }
                        Slot = static_cast<std::uint8_t>(Next++ % Palette.size());
                        Palette[Slot] = Color;
                    }
                    else
                    {
                        Slot = static_cast<std::uint8_t>(Existing - Palette.begin());
                        Output.push_back(Slot);
                    }
                }
                else
                {
                    Output.push_back(Slot);
                }
                if (I < Colors.size() && (Colors[I] | 0xff000000u) == Color)
                {
                    const auto Count = Repeats(Colors.data() + I - 1, Colors.size() - I + 1, Color);
                    Output.push_back(static_cast<std::uint8_t>(127 + Count));
                    I += Count;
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
