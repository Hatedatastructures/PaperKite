/** @file
 * @brief 只使用合成数据，对照桌面局部更新的实际 CPU 打包和 D3D11 比较路径。
 */
#include <media/detail/D3d11Memory.hpp>
#include <media/detail/Damage.hpp>
#include <media/detail/GstHelpers.hpp>
#include <media/detail/ShaderDelta.hpp>
#include <gst/app/gstappsink.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace
{
    namespace Media = lr::media::detail;
    using Timer = std::chrono::steady_clock;
    using Microseconds = std::chrono::duration<double, std::micro>;

    auto Require(bool Condition, const char* Reason) -> void
    {
        if (!Condition) throw std::runtime_error(Reason);
    }

    /** @brief 首轮预热。固定批次计时，校验在计时区间之外执行，不以机器速度作为测试门槛。 */
    class Series
    {
    public:
        auto Add(Timer::time_point Start, unsigned Batch = 1) -> void
        {
            Times_.push_back(Microseconds(Timer::now() - Start).count() / Batch);
        }

        auto Report(std::string_view Name, std::size_t Bytes) -> void
        {
            std::ranges::sort(Times_);
            std::cout << std::fixed << std::setprecision(4) << "cost," << Name << ',' << Times_.size()
                      << ',' << Times_[Times_.size() / 2] << ',' << Times_[(Times_.size() * 95 - 1) / 100]
                      << ',' << Bytes << '\n';
        }

    private:
        std::vector<double> Times_;
    };

    auto EncodedPattern(unsigned Size, unsigned Frame) -> Media::BufferPtr
    {
        // 四字节起始码、HEVC 图像头和模拟的切片数据，不解码、不读取真实画面。
        auto* Data = static_cast<std::uint8_t*>(g_malloc(Size));
        std::mt19937 Random(Frame + 91);
        for (unsigned I = 0; I < Size; ++I)
        {
            Data[I] = static_cast<std::uint8_t>(1 + Random() % 255);
        }
        Data[0] = Data[1] = Data[2] = 0;
        Data[3] = 1;
        Data[4] = 2;
        Data[5] = 1;
        return Media::BufferPtr(gst_buffer_new_wrapped(Data, Size));
    }

    /** @brief 用已知切片边界核对 AVC、HEVC、混用三四字节起始码、长度前缀和被复用的缓冲。 */
    auto CheckPictures()
        -> void
    {
        Media::RegionPicture Picture;
        for (const bool Hevc : {false, true})
        {
            for (const auto Length : {257u, 511u, 40960u, 262144u, 262145u})
            {
                lr::Bytes Slice(Length, 0x99);
                Slice[0] = Hevc ? 0x26 : 0x65;
                Slice[1] = 1;
                Slice[5] = Slice[6] = 0;
                Slice[7] = 3;
                const lr::Bytes Metadata{static_cast<std::uint8_t>(Hevc ? 0x40 : 0x67), 0x11, 0x22};
                const lr::Bytes Second{static_cast<std::uint8_t>(Hevc ? 2 : 1), 1, 4, 0, 0, 3, 2, 0};
                auto Expected = std::uint64_t{14695981039346656037ull};
                for (const auto* Part : std::array<const lr::Bytes*, 2>{&Slice, &Second})
                    for (const auto Byte : *Part) Expected = (Expected ^ Byte) * 1099511628211ull;
                for (const bool Annex : {false, true})
                {
                    lr::Bytes Stream;
                    for (const auto* Part : std::array<const lr::Bytes*, 3>{&Slice, &Metadata, &Second})
                    {
                        if (Annex)
                        {
                            if (Part != &Metadata) Stream.push_back(0);
                            Stream.insert(Stream.end(), {0, 0, 1});
                        }
                        else
                        {
                            for (const int Shift : {24, 16, 8, 0})
                                Stream.push_back(static_cast<std::uint8_t>(Part->size() >> Shift));
                        }
                        Stream.insert(Stream.end(), Part->begin(), Part->end());
                    }
                    Media::BufferPtr Frame(gst_buffer_new_allocate(nullptr, Stream.size(), nullptr));
                    Require(gst_buffer_fill(Frame.get(), 0, Stream.data(), Stream.size()) == Stream.size(),
                        "cannot populate access unit");
                    Picture.Assign(Frame.get(), Hevc);
                    Require(gst_buffer_is_writable(Frame.get()), "encoder buffer retained");
                    gst_buffer_memset(Frame.get(), 0, 0, Stream.size());
                    Frame.reset();
                    Require(Picture.Resolve() == Expected && Picture.Resolve() == Expected, "slice identity changed");
                    Picture.Clear();
                    Require(!Picture.Resolve(), "picture survived reset");
                }
            }
        }
        const auto Valid = EncodedPattern(8000, 71);
        Picture.Assign(Valid.get(), true);
        const Media::BufferPtr Bad(gst_buffer_new_allocate(nullptr, 512, nullptr));
        gst_buffer_memset(Bad.get(), 0, 0, 512);
        Picture.Assign(Bad.get(), true);
        Require(!Picture.Resolve(), "invalid access unit retained the previous identity");
        std::cout << "PASS 20 H.264/HEVC access units, malformed input, storage reuse and reset\n";
    }

    /** @brief 可选 NVENC 回放。两种访问频率使用同一版算法和同一批已编码 AU，采集与编码在计时区间外。 */
    auto CheckHardwareStream()
        -> void
    {
        constexpr unsigned Count = 120;
        constexpr char Pipeline[] = "videotestsrc num-buffers=120 pattern=smpte ! "
            "video/x-raw,format=NV12,width=3840,height=2160,framerate=60/1 ! "
            "d3d11upload ! video/x-raw(memory:D3D11Memory),format=NV12 ! "
            "nvd3d11h265enc preset=p1 tune=ultra-low-latency rc-mode=vbr multi-pass=disabled "
            "spatial-aq=false temporal-aq=false strict-gop=true zerolatency=true gop-size=600 "
            "aud=false bitrate=40000 max-bitrate=40000 ! video/x-h265,alignment=au,stream-format=byte-stream ! "
            "appsink name=frames max-buffers=3 sync=false";
        Media::ElementPtr Source(gst_parse_launch(Pipeline, nullptr));
        Require(Source != nullptr, "cannot build the NVENC pipeline");
        Media::ElementPtr Sink(gst_bin_get_by_name(GST_BIN(Source.get()), "frames"));
        Require(Sink != nullptr, "missing HEVC sample sink");
        std::array<Media::BufferPtr, Count> Buffers;
        std::size_t Bytes = 0;
        gst_element_set_state(Source.get(), GST_STATE_PLAYING);
        for (auto& Buffer : Buffers)
        {
            Media::SamplePtr Sample(gst_app_sink_try_pull_sample(GST_APP_SINK(Sink.get()), 5 * GST_SECOND));
            if (!Sample) break;
            Buffer.reset(gst_buffer_copy_deep(gst_sample_get_buffer(Sample.get())));
            if (!Buffer) break;
            Bytes += gst_buffer_get_size(Buffer.get());
        }
        gst_element_set_state(Source.get(), GST_STATE_NULL);
        Require(Buffers.back() != nullptr, "need the NVIDIA D3D11 HEVC encoder for --hevc");
        std::array<std::uint64_t, Count> Expected{};
        Media::RegionPicture Base;
        for (unsigned I = 0; I < Count; ++I)
        {
            Base.Assign(Buffers[I].get(), true);
            Expected[I] = Base.Resolve();
            Require(Expected[I] != 0, "invalid HEVC base");
        }
        Series Eager, Deferred;
        for (unsigned Round = 0; Round < 51; ++Round)
        {
            for (const auto Stride : {1u, 30u})
            {
                std::array<std::uint64_t, Count> Observed{};
                const auto First = Round % 30;
                const auto Start = Timer::now();
                for (unsigned I = 0; I < Count; ++I)
                {
                    Base.Assign(Buffers[I].get(), true);
                    if (I % Stride == First % Stride) Observed[I] = Base.Resolve();
                }
                (Stride == 1 ? Eager : Deferred).Add(Start, Count);
                for (unsigned I = First % Stride; I < Count; I += Stride)
                    Require(Observed[I] == Expected[I], "delayed HEVC reference did not match");
            }
        }
        Eager.Report("4k-hevc-every-frame", Bytes / Count);
        Deferred.Report("4k-hevc-1-in-30", Bytes / Count);
    }

    auto PictureCost(unsigned Samples, unsigned Size, unsigned Stride, std::string_view Name) -> void
    {
        constexpr unsigned Count = 30;
        std::array<Media::BufferPtr, Count> Buffers;
        std::array<std::uint64_t, Count> Expected{};
        for (unsigned I = 0; I < Count; ++I)
        {
            Buffers[I] = EncodedPattern(Size, I);
            GstMapInfo Map{};
            Require(gst_buffer_map(Buffers[I].get(), &Map, GST_MAP_READ), "cannot read test slice");
            auto Hash = std::uint64_t{14695981039346656037ull};
            for (unsigned J = 4; J < Size; ++J) Hash = (Hash ^ Map.data[J]) * 1099511628211ull;
            Expected[I] = Hash;
            gst_buffer_unmap(Buffers[I].get(), &Map);
        }
        Media::RegionPicture Base;
        Series Result;
        for (unsigned Round = 0; Round <= Samples; ++Round)
        {
            std::array<std::uint64_t, Count> Observed{};
            const auto Start = Timer::now();
            for (unsigned I = 0; I < Count; ++I)
            {
                Base.Assign(Buffers[I].get(), true);
                if ((I + 1) % Stride == 0) Observed[I] = Base.Resolve();
            }
            if (Round) Result.Add(Start, Count);
            for (unsigned I = Stride - 1; I < Count; I += Stride)
                Require(Observed[I] == Expected[I], "incorrect video reference");
        }
        Result.Report(Name, Size);
    }

    auto CpuCost(unsigned Samples) -> void
    {
        constexpr unsigned Count = 2048;
        std::array<Media::ShaderPixel, Count> Input;
        std::array<Media::ChangedPixel, Count> Scratch;
        for (unsigned I = 0; I < Count; ++I)
            Input[I] = {((100u + I / 64) << 16) | (300u + I % 64), 0xff2563ebu};
        std::mt19937 Random(901);
        Series Result;
        std::size_t Size = 0;
        for (unsigned I = 0; I <= Samples; ++I)
        {
            std::shuffle(Input.begin(), Input.end(), Random);
            Media::ScreenDelta Update{91, I + 1, 3840, 2160};
            const auto Start = Timer::now();
            Require(Media::BuildShaderDelta(Update, Input, Scratch), "solid update rejected");
            const auto Bytes = Update.Pack(Media::ScreenDelta::Update);
            if (I) Result.Add(Start);
            Size = Bytes.size();
            Media::ScreenDelta Decoded;
            Require(Decoded.Read(Bytes) && Decoded.Rects.size() == 1, "bad sparse update");
            const auto& R = Decoded.Rects.front();
            Require(R.Left == 300 && R.Top == 100 && R.Width == 64 && R.Height == 32 &&
                R.Bgra == 0xff2563ebu, "incorrect solid rectangle");
        }
        Result.Report("solid-2048", Size);
    }

    /** @brief 交替小块、稠密字形、边缘、元数据失效和整帧同步，逐帧重建并核对每个像素。 */
    auto CheckSequence(GstD3D11Device* Device)
        -> void
    {
        constexpr unsigned W = 643, H = 369;
        constexpr auto Mode = Media::DeltaMode::Tiles;
        D3D11_TEXTURE2D_DESC Desc{};
        Desc.Width = W;
        Desc.Height = H;
        Desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        Desc.SampleDesc.Count = Desc.ArraySize = Desc.MipLevels = 1;
        Desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        auto* Memory = gst_d3d11_allocator_alloc(nullptr, Device, &Desc);
        Require(Memory, "missing mixed sequence texture");
        Media::BufferPtr Frame(gst_buffer_new());
        gst_buffer_append_memory(Frame.get(), Memory);
        auto* Context = gst_d3d11_device_get_device_context_handle(Device);
        std::vector<std::uint32_t> Source(W * H, 0xffabcde0u);
        auto Rebuilt = Source;
        const auto Upload = [&]
        {
            Require(Media::WriteTexture(Memory, [&](ID3D11Texture2D* Texture, UINT Index) noexcept
                { Context->UpdateSubresource(Texture, Index, nullptr, Source.data(), W * 4, 0); }), "upload failed");
        };
        Media::PixelTracker Tracker;
        Media::ScreenDelta Update{193, 1, W, H};
        const Media::ScreenBox Edge{W - 64, H - 24, 64, 24};
        Upload();
        Require(!Tracker.Compare(Frame.get(), Update, Mode, Edge), "dirty hint bypassed the initial reference");
        unsigned Tiles = 0, Sparse = 0;
        for (unsigned I = 1; I <= 128; ++I)
        {
            Update.Sequence = I;
            const Media::ScreenBox Box = I % 4 == 0 ? Edge : Media::ScreenBox{I * 37 % (W - 65), I * 19 % (H - 25), 64, 24};
            const auto Color = 0xff000000u | (I * 0x010101u);
            for (unsigned Y = 0; Y < Box.H; ++Y)
            {
                for (unsigned X = 0; X < Box.W; ++X)
                {
                    if (I % 4 == 0 && X % 4 == 2) continue;
                    if (I % 4 != 0 && (Y < 4 || X < 5 || Y > 9 || X > 31)) continue;
                    Source[(Box.Y + Y) * W + Box.X + X] = I % 4 ? Color : Color ^ ((X ^ Y) & 1);
                }
            }
            // 偶数整屏比较也能发现上个小块之外是否发生过漏拷。
            auto Hint = Box;
            if (I % 4 == 2) Hint = {};
            if (I % 4 == 3) Hint = {W - 2, 4, 64, 24};
            Upload();
            Require(Tracker.Compare(Frame.get(), Update, Mode, Hint), "lost a mixed update");
            Media::ScreenDelta Decoded;
            const auto Packet = Update.Pack(Media::ScreenDelta::Update);
            Require(Decoded.Read(Packet) == Media::ScreenDelta::Update, "bad mixed packet");
            if (Decoded.Tile.Box.W)
            {
                ++Tiles;
                const auto& B = Decoded.Tile.Box;
                for (unsigned Y = 0; Y < B.H; ++Y)
                    std::copy_n(Decoded.Tile.Colors.data() + Y * B.W, B.W, Rebuilt.data() + (B.Y + Y) * W + B.X);
            }
            else
            {
                ++Sparse;
                for (const auto& R : Decoded.Rects)
                    for (unsigned Y = 0; Y < R.Height; ++Y)
                        std::fill_n(Rebuilt.data() + (R.Top + Y) * W + R.Left, R.Width, R.Bgra);
            }
            Require(Source == Rebuilt, "mixed updates diverged from the original pixels");
            Require(Tracker.Compare(Frame.get(), Update, Mode) && Update.Rects.empty() && !Update.Tile.Box.W,
                "full check found a stale pixel");
        }
        Require(Tiles == 32 && Sparse == 96, "unexpected delivery mode");
        Tracker.Reset();
        Require(!Tracker.Compare(Frame.get(), Update, Mode, Edge), "reset retained a stale reference");
        std::cout << "PASS 128 mixed updates, 32 tiles, 96 sparse regions and 128 full checks\n";
    }

    /** @brief 预先建立完整纹理。只更新小矩形，核对包的所有像素和下一帧的参考一致性。 */
    auto GpuCost(GstD3D11Device* Device, unsigned Samples, unsigned W, unsigned H,
        Media::ScreenBox Box, std::string_view Name) -> void
    {
        D3D11_TEXTURE2D_DESC Desc{};
        Desc.Width = W;
        Desc.Height = H;
        Desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        Desc.SampleDesc.Count = Desc.ArraySize = Desc.MipLevels = 1;
        Desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        Media::BufferPtr Buffer(gst_buffer_new());
        auto* Memory = gst_d3d11_allocator_alloc(nullptr, Device, &Desc);
        Require(Memory != nullptr, "missing test texture");
        gst_buffer_append_memory(Buffer.get(), Memory);
        auto* Context = gst_d3d11_device_get_device_context_handle(Device);
        const auto Upload = [&](const std::uint32_t* Pixels, unsigned Pitch, const D3D11_BOX* Target)
        {
            Require(Media::WriteTexture(Memory, [&](ID3D11Texture2D* Texture, UINT Index) noexcept
                { Context->UpdateSubresource(Texture, Index, Target, Pixels, Pitch, 0); }), "write failed");
        };
        const D3D11_BOX Area{Box.X, Box.Y, 0, Box.X + Box.W, Box.Y + Box.H, 1};
        std::vector<std::uint32_t> Pixels(W * H, 0xfffafafau);
        Upload(Pixels.data(), W * 4, nullptr);
        Media::PixelTracker Tracker;
        Media::ScreenDelta Empty{93, 1, W, H};
        Require(!Tracker.Compare(Buffer.get(), Empty, Media::DeltaMode::Tiles), "missing start frame");
        std::size_t Size = 0;
        Series Result;
        for (unsigned I = 0; I < Samples + 10; ++I)
        {
            const auto Color = (I & 1) ? 0xff21364au : 0xfffdd86bu;
            std::fill_n(Pixels.begin(), Box.W * Box.H, Color);
            Upload(Pixels.data(), Box.W * 4, &Area);
            Media::ScreenDelta Update{93, I + 1, W, H};
            const auto Start = Timer::now();
            Require(Tracker.Compare(Buffer.get(), Update, Media::DeltaMode::Tiles, Box), "comparison rejected");
            const auto Bytes = Update.Pack(Media::ScreenDelta::Update);
            if (I >= 10) Result.Add(Start);
            Size = Bytes.size();
            Media::ScreenDelta Read;
            Require(Read.Read(Bytes) && Read.Rects.size() == 1, "expected a single rectangle");
            const auto& R = Read.Rects.front();
            Require(R.Left == Box.X && R.Top == Box.Y && R.Width == Box.W && R.Height == Box.H &&
                R.Bgra == Color, "pixel mismatch on D3D11");
        }
        Require(Tracker.Compare(Buffer.get(), Empty, Media::DeltaMode::Tiles) && Empty.Rects.empty() &&
            !Empty.Tile.Box.W, "lost the full-frame reference after local updates");
        Result.Report(Name, Size);
    }
}

auto main(int Count, char** Args) -> int
try
{
    const bool Check = Count == 2 && std::string_view(Args[1]) == "--check";
    const bool Hevc = Count == 2 && std::string_view(Args[1]) == "--hevc";
    Require(Check || Hevc || Count == 1, "unexpected arguments");
    gst_init(nullptr, nullptr);
    if (Check) CheckPictures();
    std::cout << "type,case,samples,p50_us,p95_us,bytes\n";
    if (Hevc)
    {
        CheckHardwareStream();
        return 0;
    }
    CpuCost(Check ? 16 : 1000);
    PictureCost(Check ? 2 : 51, 40960, 30, "picture-40k-motion");
    PictureCost(Check ? 2 : 31, 262144, 30, "picture-256k-motion");
    PictureCost(Check ? 2 : 51, 40960, 1, "picture-40k-all-used");
    Media::GstObjectPtr<GstD3D11Device> Device(gst_d3d11_device_new(0, 0));
    if (!Device) return 77;
    if (Check) CheckSequence(Device.get());
    const unsigned Samples = Check ? 7 : 240;
    GpuCost(Device.get(), Samples, 1920, 1080, {150, 180, 3, 28}, "1080p-caret");
    GpuCost(Device.get(), Samples, 3840, 2160, {150, 180, 3, 28}, "4k-caret");
    GpuCost(Device.get(), Samples, 3840, 2160, {381, 370, 64, 32}, "4k-selection");
    GpuCost(Device.get(), Samples, 7680, 4320, {7616, 4288, 64, 32}, "8k-selection");
    return 0;
}
catch (const std::exception& Error)
{
    std::cerr << Error.what() << '\n';
    return 1;
}
