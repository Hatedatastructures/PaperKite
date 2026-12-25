#pragma once

#include <base/Protocol.hpp>
#include <media/detail/ScreenTile.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace lr::media::detail
{
    // 补丁仅作用于独立 SDR 合成画布，不修改视频解码器的参考图像。
    struct ChangedPixel
    {
        std::uint32_t Index, Bgra;
    };

    struct ScreenRect
    {
        unsigned Left, Top, Width, Height;
        std::uint32_t Bgra;
    };

    struct ScreenDelta
    {
        static constexpr unsigned MaxPixels = 2048;
        static constexpr unsigned MaxRects = 48;
        static constexpr unsigned Header = 20;
        static constexpr unsigned RectBytes = 11;
        static constexpr unsigned Limit = Header + MaxRects * RectBytes;
        static constexpr std::uint8_t Update = 1, Accepted = 2, Repair = 3;

        std::uint64_t Base = 0;
        std::uint32_t Sequence = 0;
        unsigned Width = 0, Height = 0;
        std::vector<ScreenRect> Rects;
        ScreenMove Move;
        ScreenTile Tile;

    private:
        /** @brief 常见的光标或选区填充不需要排序。逐个验证坐标、重复项及空洞。 */
        [[nodiscard]] auto Solid(std::span<const ChangedPixel> Pixels) const -> ScreenRect
        {
            const auto Color = Pixels.front().Bgra;
            unsigned First = Pixels.front().Index, Last = First;
            for (const auto& Pixel : Pixels)
            {
                if (Pixel.Bgra != Color) return {};
                First = std::min(First, Pixel.Index);
                Last = std::max(Last, Pixel.Index);
            }
            if (Last >= Width * Height) return {};
            const unsigned L = First % Width, R = Last % Width, T = First / Width, H = Last / Width - T + 1;
            if (R < L || (R - L + 1) * H != Pixels.size()) return {};
            const unsigned W = R - L + 1;
            std::array<std::uint8_t, MaxPixels> Seen{};
            for (const auto& Pixel : Pixels)
            {
                const auto Delta = Pixel.Index - First;
                const auto X = Delta % Width;
                if (X >= W || std::exchange(Seen[Delta / Width * W + X], std::uint8_t{1})) return {};
            }
            return {L, T, W, H, Color};
        }

    public:
        /** @brief 按行追加已校验的同色像素段。竖向相邻的同宽段共用一个矩形。 */
        [[nodiscard]] auto AppendRun(unsigned X, unsigned Y, unsigned Run, std::uint32_t Color) -> bool
        {
            const auto Above = std::ranges::find_if(Rects, [&](const ScreenRect& R)
            { return R.Left == X && R.Width == Run && R.Top + R.Height == Y && R.Bgra == Color; });
            if (Above != Rects.end()) ++Above->Height;
            else if (Rects.size() >= MaxRects) return false;
            else Rects.push_back({X, Y, Run, 1, Color});
            return true;
        }

        [[nodiscard]] auto Build(std::span<ChangedPixel> Pixels) -> bool
        {
            if (!Width || !Height || Width > 16384 || Height > 16384 || Pixels.empty() ||
                Pixels.size() > MaxPixels) return false;
            if (Pixels.size() >= 32 && Rects.empty())
            {
                if (const auto SolidRect = Solid(Pixels); SolidRect.Width)
                {
                    Rects.push_back(SolidRect);
                    return true;
                }
            }
            if (!std::ranges::is_sorted(Pixels, {}, &ChangedPixel::Index))
                std::ranges::sort(Pixels, {}, &ChangedPixel::Index);
            for (std::size_t I = 0; I < Pixels.size();)
            {
                const auto [Index, Color] = Pixels[I++];
                const unsigned X = Index % Width, Y = Index / Width;
                if (Y >= Height) return false;
                unsigned Run = 1;
                while (I < Pixels.size() && X + Run < Width && Pixels[I].Index == Index + Run &&
                    Pixels[I].Bgra == Color)
                {
                    ++I;
                    ++Run;
                }
                if (!AppendRun(X, Y, Run, Color)) return false;
            }
            return true;
        }

        [[nodiscard]] auto Pack(std::uint8_t Kind) const -> Bytes
        {
            Bytes Output;
            const auto SparseBytes = Header + RectBytes * Rects.size() + (Move.From.W ? 13 : 0);
            Output.reserve(Kind != Update ? 16 : Tile.Box.W ? 256 : SparseBytes);
            Output.insert(Output.end(), {'P', 'K', 1, Kind});
            const auto Put = [&](std::uint64_t Value, unsigned Count)
            {
                while (Count--) Output.push_back(static_cast<std::uint8_t>(Value >> (Count * 8)));
            };
            Put(Base, 8);
            Put(Sequence, 4);
            if (Kind == Update)
            {
                Put(Width, 2);
                Put(Height, 2);
                if (Move.From.W || Tile.Box.W)
                {
                    if (!Rects.empty() || !Width || !Height || Width > 16384 || Height > 16384) return {};
                    Output[2] = 2;
                    Output.push_back(static_cast<std::uint8_t>((Move.From.W ? 1 : 0) |
                        (Tile.Box.W ? (Tile.Reference ? 4 : 2) : 0)));
                    if (Move.From.W)
                    {
                        if (!Move.Fits(Width, Height)) return {};
                        for (auto V : {Move.From.X, Move.From.Y, Move.From.W, Move.From.H, Move.X, Move.Y}) Put(V, 2);
                    }
                    if (Tile.Box.W)
                    {
                        if (!Tile.Fits(Width, Height)) return {};
                        for (auto V : {Tile.Box.X, Tile.Box.Y, Tile.Box.W, Tile.Box.H}) Put(V, 2);
                        if (Tile.Reference)
                        {
                            if (Tile.Reference >= Sequence) return {};
                            Put(Tile.Reference, 4);
                        }
                        else if (!Tile.Encode(Output)) return {};
                    }
                    return Output;
                }
                for (const auto& R : Rects)
                {
                    Put(R.Left, 2);
                    Put(R.Top, 2);
                    Put(R.Width, 2);
                    Put(R.Height, 2);
                    Put(R.Bgra, 3);
                }
            }
            return Output;
        }

        [[nodiscard]] auto Read(std::span<const std::uint8_t> BytesIn) -> std::uint8_t
        {
            *this = {};
            if (BytesIn.size() < 16 || BytesIn[0] != 'P' || BytesIn[1] != 'K') return 0;
            const bool Extended = BytesIn[2] == 2;
            if ((!Extended && BytesIn[2] != 1) || BytesIn.size() > (Extended ? ScreenTile::MaxBytes : Limit))
                return 0;
            std::size_t At = 4;
            const auto Get = [&](unsigned Count)
            {
                std::uint32_t Value = 0;
                while (Count--) Value = (Value << 8) | BytesIn[At++];
                return Value;
            };
            Base = std::uint64_t{Get(4)} << 32;
            Base |= Get(4);
            Sequence = Get(4);
            if (!Base || !Sequence) return 0;
            if (!Extended && BytesIn.size() == 16 && (BytesIn[3] == Accepted || BytesIn[3] == Repair))
                return BytesIn[3];
            if (BytesIn[3] != Update || BytesIn.size() <= Header) return 0;
            Width = Get(2);
            Height = Get(2);
            if (!Width || !Height || Width > 16384 || Height > 16384) return 0;
            if (Extended)
            {
                const auto Flags = Get(1);
                if (!Flags || Flags > 5) return 0;
                if (Flags & 1)
                {
                    if (BytesIn.size() - At < 12) return 0;
                    Move = {{Get(2), Get(2), Get(2), Get(2)}, Get(2), Get(2)};
                    if (!Move.Fits(Width, Height)) return 0;
                }
                if (Flags & 6)
                {
                    if (BytesIn.size() - At < 8) return 0;
                    Tile.Box = {Get(2), Get(2), Get(2), Get(2)};
                    if (!Tile.Fits(Width, Height)) return 0;
                    if (Flags & 2) return Tile.Decode(BytesIn.subspan(At)) ? Update : 0;
                    if (BytesIn.size() - At != 4) return 0;
                    Tile.Reference = Get(4);
                    if (!Tile.Reference || Tile.Reference >= Sequence) return 0;
                }
                return At == BytesIn.size() ? Update : 0;
            }
            if ((BytesIn.size() - Header) % RectBytes) return 0;
            unsigned Remaining = MaxPixels;
            while (At < BytesIn.size())
            {
                const auto X = Get(2), Y = Get(2), W = Get(2), H = Get(2);
                if (!W || !H || X + W > Width || Y + H > Height || W * H > Remaining) return 0;
                Remaining -= W * H;
                Rects.push_back({X, Y, W, H, 0xff000000u | Get(3)});
            }
            return Update;
        }
    };
} // namespace lr::media::detail
