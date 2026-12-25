#pragma once

/** @file
 * @brief 比较着色器的稀疏输出。仅在本机纹理和 CPU 间使用，线上矩形格式不变。
 */
#include <media/detail/ScreenDelta.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

#if defined(_M_X64) || defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace lr::media::detail
{
    /** @brief 低 16 位为列，高 16 位为行。每个比较线程只为自己的像素写入一次。 */
    struct ShaderPixel
    {
        std::uint32_t Position;
        std::uint32_t Bgra;
    };
    static_assert(sizeof(ShaderPixel) == 8);

    /**
     * @brief 合并着色器唯一且完整的坐标集合。用于本地 GPU 输出，不接收外部像素列表。
     * @param Update 输入画面尺寸，输出本次更新的矩形。
     * @param Pixels 本次调度写完的所有变化点，不能传入截断结果。
     * @param Scratch 复杂区域复用的线性坐标存储，调用后无需保留。
     * @return 能完整编码成矩形时为真，否则由调用者发送图块或视频。
     */
    [[nodiscard]] inline auto BuildShaderDelta(ScreenDelta& Update, std::span<const ShaderPixel> Pixels,
        std::span<ChangedPixel> Scratch)
        -> bool
    {
        if (Pixels.empty() || Pixels.size() > ScreenDelta::MaxPixels || !Update.Rects.empty() ||
            !Update.Width || !Update.Height || Update.Width > 16384 || Update.Height > 16384)
        {
            return false;
        }
        const auto Color = Pixels.front().Bgra;
        if (Pixels.back().Bgra == Color)
        {
            unsigned L = Pixels.front().Position & 65535u;
            unsigned R = L;
            unsigned T = Pixels.front().Position >> 16;
            unsigned B = T;
            std::size_t At = 1;
            bool Uniform = true;
#if defined(_M_X64) || defined(__SSE2__)
            // 坐标在 0..16383 内，颜色的两半只比较是否相等，均可用有符号 16 位极值。
            if (Pixels.size() >= 4)
            {
                const auto Load = [&](std::size_t Index)
                {
                    return _mm_loadu_si128(reinterpret_cast<const __m128i*>(Pixels.data() + Index));
                };
                auto Low = Load(0);
                auto High = Low;
                auto OtherLow = Load(2);
                auto OtherHigh = OtherLow;
                for (At = 4; At + 4 <= Pixels.size(); At += 4)
                {
                    const auto A = Load(At);
                    const auto C = Load(At + 2);
                    Low = _mm_min_epi16(Low, A);
                    High = _mm_max_epi16(High, A);
                    OtherLow = _mm_min_epi16(OtherLow, C);
                    OtherHigh = _mm_max_epi16(OtherHigh, C);
                }
                Low = _mm_min_epi16(Low, OtherLow);
                High = _mm_max_epi16(High, OtherHigh);
                Low = _mm_min_epi16(Low, _mm_srli_si128(Low, 8));
                High = _mm_max_epi16(High, _mm_srli_si128(High, 8));
                Uniform = (_mm_movemask_epi8(_mm_cmpeq_epi32(Low, High)) & 0xf0) == 0xf0;
                L = _mm_extract_epi16(Low, 0);
                R = _mm_extract_epi16(High, 0);
                T = _mm_extract_epi16(Low, 1);
                B = _mm_extract_epi16(High, 1);
            }
#endif
            for (; Uniform && At < Pixels.size(); ++At)
            {
                const auto [Point, Value] = Pixels[At];
                Uniform = Value == Color;
                L = std::min(L, Point & 65535u);
                R = std::max(R, Point & 65535u);
                T = std::min(T, Point >> 16);
                B = std::max(B, Point >> 16);
            }
            // 每个线程对应不同坐标，点数等于包围盒面积就证明内部没有空洞。
            if (Uniform && L <= R && T <= B && R < Update.Width && B < Update.Height &&
                (R - L + 1) * (B - T + 1) == Pixels.size())
            {
                Update.Rects.push_back({L, T, R - L + 1, B - T + 1, Color});
                return true;
            }
        }
        if (Scratch.size() < Pixels.size()) return false;
        for (std::size_t I = 0; I < Pixels.size(); ++I)
        {
            const auto [Point, Value] = Pixels[I];
            const auto X = Point & 65535u;
            const auto Y = Point >> 16;
            if (X >= Update.Width || Y >= Update.Height) return false;
            Scratch[I] = {Y * Update.Width + X, Value};
        }
        return Update.Build(Scratch.first(Pixels.size()));
    }
}
