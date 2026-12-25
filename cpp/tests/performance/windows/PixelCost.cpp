/** @file
 * @brief 在真实封包入口成批测量纳秒均摊成本。数据生成、洗牌、参考解码在计时区间之外。
 */
#include <media/detail/Damage.hpp>
#include <media/detail/GstHelpers.hpp>
#include <media/detail/ShaderDelta.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <random>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace
{
    namespace Media = lr::media::detail;
    using Clock = std::chrono::steady_clock;
    using Pixel = Media::ShaderPixel;
    using Delta = Media::ScreenDelta;

    auto Require(bool Valid, const char* Message)
        -> void
    {
        if (!Valid) throw std::runtime_error(Message);
    }

    /** @brief 以一批完整操作为样本。记录实际输出摘要，避免优化器移除未消费的工作。 */
    template<class Work>
    auto Measure(std::string_view Name, unsigned Batch, Work Run)
        -> void
    {
        std::array<double, 101> Samples{};
        std::uint64_t Sum = 0;
        for (unsigned Round = 0; Round < Samples.size() + 5; ++Round)
        {
            const auto Start = Clock::now();
            for (unsigned I = 0; I < Batch; ++I)
            {
                Sum += Run(I, Round);
            }
            const auto Elapsed = std::chrono::duration<double, std::nano>(Clock::now() - Start).count();
            if (Round >= 5) Samples[Round - 5] = Elapsed / Batch;
        }
        std::ranges::sort(Samples);
        std::cout << "ns," << Name << ',' << Batch << ',' << Samples.size() << ',' << Samples[50]
                  << ',' << Samples[95] << ',' << Sum << '\n';
    }

    auto Solid(std::string_view Name, unsigned W, unsigned H, bool Check)
        -> void
    {
        std::mt19937 Random(0x616265);
        std::array<std::vector<Pixel>, 16> Sets;
        std::array<Media::ChangedPixel, Delta::MaxPixels> Scratch;
        for (unsigned Set = 0; Set < Sets.size(); ++Set)
        {
            for (unsigned Y = 0; Y < H; ++Y)
                for (unsigned X = 0; X < W; ++X)
                    Sets[Set].push_back({((Y + 123) << 16) | (X + 245 + Set), 0xff1b63ffu - Set});
            std::shuffle(Sets[Set].begin(), Sets[Set].end(), Random);
        }
        const auto Pack = [&](unsigned I, unsigned Round)
        {
            const auto Set = (I + Round) % Sets.size();
            Delta Update{107, I + 1, 3840, 2160};
            Require(Media::BuildShaderDelta(Update, Sets[Set], Scratch), "sparse packet rejected");
            auto Output = Update.Pack(Delta::Update);
            if (Check)
            {
                Delta Decoded;
                Require(Decoded.Read(Output) == Delta::Update && Decoded.Rects.size() == 1, "bad rectangle");
                const auto& R = Decoded.Rects.front();
                Require(R.Width == W && R.Height == H && R.Left == 245 + Set && R.Top == 123 &&
                    R.Bgra == 0xff1b63ffu - Set, "bad pixel value");
            }
            return Output.size() + Output.back() + Output[21] + Output[27];
        };
        if (Check)
        {
            for (unsigned I = 0; I < Sets.size(); ++I) (void)Pack(I, 0);
        }
        else Measure(Name, 256, Pack);
    }

    auto Tile(std::string_view Name, unsigned W, unsigned H, unsigned Run, bool Check)
        -> void
    {
        Delta Update{82, 1, 3840, 2160};
        Update.Tile.Box = {100, 200, W, H};
        for (unsigned I = 0; I < W * H; ++I)
            Update.Tile.Colors.push_back(0xff223355u ^ (I / Run % 16));
        const auto Reference = Update.Pack(Delta::Update);
        Delta Decoded;
        Require(Decoded.Read(Reference) == Delta::Update && Decoded.Tile.Colors == Update.Tile.Colors,
            "tile did not round trip");
        if (Check) return;
        Measure(Name, 128, [&](unsigned I, unsigned Round)
        {
            Update.Sequence = 1 + I + Round;
            const auto Bytes = Update.Pack(Delta::Update);
            Require(Bytes.size() == Reference.size(), "encoded packet size changed");
            return Bytes.size() + Bytes.back() + Bytes[15];
        });
    }

    auto Pictures(unsigned Size, std::string_view Name, bool Check)
        -> void
    {
        std::array<Media::BufferPtr, 64> Frames;
        std::array<std::uint64_t, 64> Expected{};
        for (unsigned I = 0; I < Frames.size(); ++I)
        {
            auto* Raw = static_cast<std::uint8_t*>(g_malloc(Size));
            Raw[0] = Raw[1] = Raw[2] = 0;
            Raw[3] = 1;
            Raw[4] = 2;
            Raw[5] = 1;
            for (unsigned J = 6; J < Size; ++J) Raw[J] = static_cast<std::uint8_t>((I + J) % 255 + 1);
            Expected[I] = 14695981039346656037ull;
            for (unsigned J = 4; J < Size; ++J) Expected[I] = (Expected[I] ^ Raw[J]) * 1099511628211ull;
            Frames[I].reset(gst_buffer_new_wrapped(Raw, Size));
        }
        Media::RegionPicture Incoming, Base;
        const auto Observe = [&](unsigned I, unsigned Round)
        {
            const auto Index = (I + Round) % Frames.size();
            Incoming.Assign(Frames[Index].get(), true);
            std::swap(Base, Incoming);
            if (Check) Require(Base.Resolve() == Expected[Index], "encoded reference changed");
            return Index;
        };
        if (Check)
        {
            for (unsigned I = 0; I < Frames.size(); ++I) (void)Observe(I, 0);
        }
        else
        {
            Measure(Name, 256, Observe);
            Require(Base.Resolve() == Expected[(255 + 105) % Frames.size()], "last picture mismatch");
        }
    }

    /** @brief 逐点对照旧坐标入口，覆盖向量末尾、边界、孔洞、调色板颜色变化和乱序。 */
    auto CheckSparse()
        -> void
    {
        std::mt19937 Random(0x457881u);
        std::array<Media::ChangedPixel, Delta::MaxPixels> Scratch;
        std::vector<Pixel> Shader;
        std::vector<Media::ChangedPixel> Linear;
        for (unsigned Case = 0; Case < 2048; ++Case)
        {
            const auto W = 1u + Case % 64;
            const auto H = 1u + Case / 64;
            const auto Color = 0xff000000u | Random();
            const auto X = 16384u - W;
            const auto Y = 16384u - H;
            Shader.clear();
            Linear.clear();
            for (unsigned I = 0; I < W * H; ++I)
            {
                if (Case % 4 == 2 && I == W * H / 2 && W * H > 4) continue;
                const auto C = static_cast<std::uint32_t>(Case % 4 == 3 && I == 2 ? Color ^ 0x80ffu : Color);
                const auto Col = X + I % W;
                const auto Row = Y + I / W;
                Shader.push_back({(Row << 16) | Col, C});
                Linear.push_back({Row * 16384 + Col, C});
            }
            std::shuffle(Shader.begin(), Shader.end(), Random);
            Delta Before{41, Case + 1, 16384, 16384};
            Delta After{41, Case + 1, 16384, 16384};
            Require(Before.Build(Linear) && Media::BuildShaderDelta(After, Shader, Scratch), "build mismatch");
            Require(Before.Pack(Delta::Update) == After.Pack(Delta::Update), "coordinate or run mismatch");
        }
        Delta Invalid{32, 1, 1920, 1080};
        for (const auto Bad : {1920u, 1080u << 16, 0x80000000u, 0x0000ffffu})
        {
            Shader = {{1, 3}, {2, 3}, {3, 3}, {Bad, 3}};
            Require(!Media::BuildShaderDelta(Invalid, Shader, Scratch), "out-of-bounds coordinate");
        }
        std::cout << "PASS 2048 sparse GPU layouts match the generic encoder\n";
    }

    /** @brief 逐个检查游程边界，颜色忽略透明位；覆盖 64 色轮转和提示槽碰撞。 */
    auto CheckRuns()
        -> void
    {
        for (unsigned Length = 1; Length <= 260; ++Length)
        {
            Media::ScreenTile Tile;
            Tile.Box = {0, 0, Length + 211, 1};
            for (unsigned I = 0; I < Length; ++I)
                Tile.Colors.push_back(0x2211u | ((I & 255u) << 24));
            for (unsigned I = 0; I < 211; ++I)
                Tile.Colors.push_back((I % 87) * 0x10101u);
            lr::Bytes Output;
            Require(Tile.Encode(Output), "palette and run encoding failed");
            Media::ScreenTile Decoded;
            Decoded.Box = Tile.Box;
            Require(Decoded.Decode(Output), "palette and run decoding failed");
            for (std::size_t I = 0; I < Tile.Colors.size(); ++I)
                Require(Decoded.Colors[I] == (Tile.Colors[I] | 0xff000000u), "incorrect run color");
        }
        std::cout << "PASS 260 run boundaries, alpha changes and palette replacement\n";
    }

    /** @brief 回收单槽池后立即覆盖正文，原切片标识必须稳定。不可共享和分段缓冲也须可立即回收。 */
    auto CheckOwnership()
        -> void
    {
        constexpr unsigned Size = 8192;
        std::array<std::uint8_t, Size> Bytes{};
        Bytes.fill(0x4b);
        Bytes[0] = Bytes[1] = Bytes[2] = 0;
        Bytes[3] = 1;
        Bytes[4] = 2;
        auto Expected = std::uint64_t{14695981039346656037ull};
        for (unsigned I = 4; I < Size; ++I) Expected = (Expected ^ Bytes[I]) * 1099511628211ull;
        Media::RegionPicture Picture;
        Media::GstObjectPtr<GstBufferPool> Pool(gst_buffer_pool_new());
        auto* Config = gst_buffer_pool_get_config(Pool.get());
        gst_buffer_pool_config_set_params(Config, nullptr, Size, 1, 1);
        Require(gst_buffer_pool_set_config(Pool.get(), Config) && gst_buffer_pool_set_active(Pool.get(), TRUE),
            "cannot start pool");
        const auto Acquire = [&]
        {
            GstBufferPoolAcquireParams Parameters{};
            Parameters.flags = GST_BUFFER_POOL_ACQUIRE_FLAG_DONTWAIT;
            GstBuffer* Buffer = nullptr;
            Require(gst_buffer_pool_acquire_buffer(Pool.get(), &Buffer, &Parameters) == GST_FLOW_OK, "pool held");
            return Media::BufferPtr(Buffer);
        };
        auto Frame = Acquire();
        Require(gst_buffer_fill(Frame.get(), 0, Bytes.data(), Size) == Size, "pool write failed");
        Picture.Assign(Frame.get(), true);
        Require(gst_buffer_is_all_memory_writable(Frame.get()), "pool memory retained");
        Frame.reset();
        Frame = Acquire();
        Require(gst_buffer_memset(Frame.get(), 0, 0, Size) == Size, "pool reuse failed");
        Require(Picture.Resolve() == Expected, "pool reuse changed reference");
        Frame.reset();
        Require(gst_buffer_pool_set_active(Pool.get(), FALSE), "cannot stop pool");
        bool Released = false;
        Frame.reset(gst_buffer_new_wrapped_full(GST_MEMORY_FLAG_NO_SHARE, Bytes.data(), Size, 0, Size,
            &Released, +[](gpointer Flag) { *static_cast<bool*>(Flag) = true; }));
        Picture.Assign(Frame.get(), true);
        Frame.reset();
        Require(Released && Picture.Resolve() == Expected, "unshareable frame retained");
        Frame.reset(gst_buffer_new());
        for (unsigned I = 0; I < 2; ++I)
            gst_buffer_append_memory(Frame.get(), gst_allocator_alloc(nullptr, Size / 2, nullptr));
        Require(gst_buffer_fill(Frame.get(), 0, Bytes.data(), Size) == Size, "scatter write failed");
        Picture.Assign(Frame.get(), true);
        Frame.reset();
        Require(Picture.Resolve() == Expected, "split buffer changed reference");
        std::cout << "PASS single-slot buffer pool, unshareable and split memory\n";
    }
}

auto main(int Count, char** Arguments) -> int
try
{
    const bool Check = Count == 2 && std::string_view(Arguments[1]) == "--check";
    Require(Check || Count == 1, "unexpected arguments");
    gst_init(nullptr, nullptr);
    std::cout << std::fixed << std::setprecision(2) << "unit,case,batch,samples,p50,p95,checksum\n";
    Solid("caret-84", 3, 28, Check);
    Solid("solid-512", 32, 16, Check);
    Solid("solid-2048", 64, 32, Check);
    Tile("tile-64x32", 64, 32, 64, Check);
    Tile("tile-128x128", 128, 128, 128, Check);
    Tile("tile-16-colors", 64, 32, 2, Check);
    Pictures(40 * 1024, "retain-40k", Check);
    Pictures(256 * 1024, "retain-256k", Check);
    if (Check)
    {
        CheckSparse();
        CheckRuns();
        CheckOwnership();
        std::cout << "PASS sparse regions, tiles and encoded references\n";
    }
    return 0;
}
catch (const std::exception& Error)
{
    std::cerr << Error.what() << '\n';
    return 1;
}
