#include <media/detail/Damage.hpp>
#include <media/detail/D3d11Memory.hpp>
#include <media/detail/ShaderDelta.hpp>

#include <d3dcompiler.h>
#include <wrl/client.h>

#include <array>
#include <cstring>
#include <utility>

namespace lr::media::detail
{
    using Microsoft::WRL::ComPtr;

    namespace
    {
        // 每组只申请一次全局槽位。超过阈值直接走视频，无须把全屏像素下载到 CPU。
        constexpr char ComparePixels[] = R"(
Texture2D<float4> Before : register(t0);
Texture2D<float4> After : register(t1);
RWBuffer<uint> Changes : register(u0);
groupshared uint Count;
groupshared uint Offset;
[numthreads(16, 16, 1)]
void Main(uint3 id : SV_DispatchThreadID, uint lane : SV_GroupIndex)
{
    if (!lane) Count = 0;
    GroupMemoryBarrierWithGroupSync();
    uint w, h, slot = 0;
    After.GetDimensions(w, h);
    float3 rgb = After.Load(int3(id.xy, 0)).rgb;
    bool dirty = id.x < w && id.y < h && any(rgb != Before.Load(int3(id.xy, 0)).rgb);
    if (dirty) InterlockedAdd(Count, 1, slot);
    GroupMemoryBarrierWithGroupSync();
    if (!lane && Count)
    {
        InterlockedAdd(Changes[0], Count, Offset);
        // Four counters carry the bounding 16x16 groups even when the sparse list is full.
        InterlockedMax(Changes[1], w - id.x);
        InterlockedMax(Changes[2], h - id.y);
        InterlockedMax(Changes[3], id.x + 16);
        InterlockedMax(Changes[4], id.y + 16);
    }
    GroupMemoryBarrierWithGroupSync();
    if (dirty && Offset + slot < 2048)
    {
        uint i = 5 + 2 * (Offset + slot);
        uint3 c = (uint3)round(saturate(rgb) * 255);
        Changes[i] = (id.y << 16) | id.x;
        Changes[i + 1] = 0xff000000 | (c.r << 16) | (c.g << 8) | c.b;
    }
}
)";

        auto ShaderCode() -> ID3DBlob*
        {
            static const auto Code = []
            {
                ComPtr<ID3DBlob> Blob;
                if (FAILED(D3DCompile(ComparePixels, sizeof(ComparePixels) - 1, nullptr, nullptr, nullptr,
                        "Main", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &Blob, nullptr))) return ComPtr<ID3DBlob>{};
                return Blob;
            }();
            return Code.Get();
        }
    }

    struct PixelTracker::Resources
    {
        ID3D11Device* Device = nullptr;
        D3D11_TEXTURE2D_DESC Format{};
        ComPtr<ID3D11DeviceContext> Commands;
        ComPtr<ID3D11ComputeShader> Shader;
        ComPtr<ID3D11Texture2D> Frames[2];
        ComPtr<ID3D11Texture2D> TileReadback;
        ComPtr<ID3D11Texture2D> DirtyReadback;
        ComPtr<ID3D11ShaderResourceView> Views[2];
        ComPtr<ID3D11Buffer> Changes, Staging;
        ComPtr<ID3D11UnorderedAccessView> Output;
        std::array<ShaderPixel, ScreenDelta::MaxPixels> Pixels;
        std::array<ChangedPixel, ScreenDelta::MaxPixels> Scratch;
        unsigned Current = 0;
        bool Valid = false;

        auto Prepare(ID3D11Device* Adapter, D3D11_TEXTURE2D_DESC Desc) -> bool
        {
            static_assert(ScreenDelta::MaxPixels == 2048 && sizeof(ShaderPixel) == 8);
            auto* Blob = ShaderCode();
            if (!Blob || FAILED(Adapter->CreateDeferredContext(0, &Commands)) ||
                FAILED(Adapter->CreateComputeShader(Blob->GetBufferPointer(), Blob->GetBufferSize(), nullptr, &Shader)))
                return false;
            Device = Adapter;
            Desc.Usage = D3D11_USAGE_DEFAULT;
            Desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            Desc.MiscFlags = Desc.CPUAccessFlags = 0;
            Desc.ArraySize = Desc.MipLevels = 1;
            Format = Desc;
            for (unsigned I = 0; I < 2; ++I)
            {
                if (FAILED(Device->CreateTexture2D(&Desc, nullptr, &Frames[I])) ||
                    FAILED(Device->CreateShaderResourceView(Frames[I].Get(), nullptr, &Views[I]))) return false;
            }
            D3D11_BUFFER_DESC Buffer{};
            Buffer.ByteWidth = (5 + ScreenDelta::MaxPixels * 2) * sizeof(UINT);
            Buffer.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
            D3D11_UNORDERED_ACCESS_VIEW_DESC View{};
            View.Format = DXGI_FORMAT_R32_UINT;
            View.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
            View.Buffer.NumElements = Buffer.ByteWidth / sizeof(UINT);
            if (FAILED(Device->CreateBuffer(&Buffer, nullptr, &Changes)) ||
                FAILED(Device->CreateUnorderedAccessView(Changes.Get(), &View, &Output))) return false;
            Buffer.Usage = D3D11_USAGE_STAGING;
            Buffer.BindFlags = 0;
            Buffer.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            return SUCCEEDED(Device->CreateBuffer(&Buffer, nullptr, &Staging));
        }

        auto ReadTile(ID3D11DeviceContext* Context, ScreenTile& Tile) -> bool
        {
            const auto& B = Tile.Box;
            if (!Tile.Fits(Format.Width, Format.Height) || Format.Format == DXGI_FORMAT_R10G10B10A2_UNORM)
                return false;
            D3D11_TEXTURE2D_DESC Desc{};
            if (TileReadback) TileReadback->GetDesc(&Desc);
            if (!TileReadback || Desc.Width < B.W || Desc.Height < B.H)
            {
                Desc = Format;
                Desc.Width = B.W;
                Desc.Height = B.H;
                Desc.BindFlags = 0;
                Desc.Usage = D3D11_USAGE_STAGING;
                Desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                TileReadback.Reset();
                if (FAILED(Device->CreateTexture2D(&Desc, nullptr, &TileReadback))) return false;
            }
            Tile.Colors.resize(B.W * B.H);
            const D3D11_BOX Source{B.X, B.Y, 0, B.X + B.W, B.Y + B.H, 1};
            Context->CopySubresourceRegion(TileReadback.Get(), 0, 0, 0, 0, Frames[Current].Get(), 0, &Source);
            D3D11_MAPPED_SUBRESOURCE Map{};
            if (FAILED(Context->Map(TileReadback.Get(), 0, D3D11_MAP_READ, 0, &Map))) return false;
            for (unsigned Y = 0; Y < B.H; ++Y)
            {
                const auto* Row = static_cast<const std::uint8_t*>(Map.pData) + Map.RowPitch * Y;
                std::memcpy(Tile.Colors.data() + B.W * Y, Row, B.W * 4);
            }
            Context->Unmap(TileReadback.Get(), 0);
            for (auto& Color : Tile.Colors)
            {
                if (Format.Format == DXGI_FORMAT_R8G8B8A8_UNORM)
                    Color = (Color & 0xff00u) | ((Color >> 16) & 255u) | ((Color & 255u) << 16);
                Color |= 0xff000000u;
            }
            return true;
        }

        /** @brief 直接在有序的读回行上生成像素段。跳过 alpha，保留字形内部未变的孔洞。 */
        static auto BuildRows(ScreenDelta& Update, ScreenBox Box, const std::uint32_t* Before,
            const std::uint32_t* After, std::size_t Stride) -> bool
        {
            unsigned Remaining = ScreenDelta::MaxPixels;
            for (unsigned Y = 0; Y < Box.H; ++Y)
            {
                const auto* Old = Before + Y * Stride;
                const auto* Row = After + Y * Stride;
                for (unsigned X = 0; X < Box.W;)
                {
                    const unsigned Start = X++;
                    const auto Color = Row[Start] | 0xff000000u;
                    if ((Old[Start] | 0xff000000u) == Color) continue;
                    while (X < Box.W && (Row[X] | 0xff000000u) == Color &&
                        (Old[X] | 0xff000000u) != Color) ++X;
                    const auto Run = X - Start;
                    if (Run > Remaining || !Update.AppendRun(Box.X + Start, Box.Y + Y, Run, Color))
                    {
                        Update.Rects.clear();
                        return false;
                    }
                    Remaining -= Run;
                }
            }
            return true;
        }

        /** @brief 同一显存参考上更新小块。两次小复制共用一次 Map，避免复制并扫描整张桌面。 */
        auto CompareDirty(ID3D11DeviceContext* Context, ID3D11Texture2D* Source, UINT Subresource,
            ScreenDelta& Update, ScreenBox Box) -> bool
        {
            D3D11_TEXTURE2D_DESC Desc{};
            if (DirtyReadback) DirtyReadback->GetDesc(&Desc);
            if (!DirtyReadback || Desc.Width < Box.W || Desc.Height < Box.H * 2)
            {
                const auto Width = std::max({64u, Desc.Width, Box.W});
                const auto Height = std::max({64u, Desc.Height, 2 * Box.H});
                Desc = Format;
                Desc.Width = Width;
                Desc.Height = Height;
                Desc.BindFlags = 0;
                Desc.Usage = D3D11_USAGE_STAGING;
                Desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                DirtyReadback.Reset();
                if (FAILED(Device->CreateTexture2D(&Desc, nullptr, &DirtyReadback)))
                {
                    Valid = false;
                    return false;
                }
            }
            const D3D11_BOX Area{Box.X, Box.Y, 0, Box.X + Box.W, Box.Y + Box.H, 1};
            auto* Reference = Frames[Current].Get();
            auto* Readback = DirtyReadback.Get();
            Context->CopySubresourceRegion(Readback, 0, 0, 0, 0, Reference, 0, &Area);
            Context->CopySubresourceRegion(Readback, 0, 0, Box.H, 0, Source, Subresource, &Area);
            // 保持当前参考完整，下一帧可能移动、丢失元数据或切回全屏比较。
            Context->CopySubresourceRegion(Reference, 0, Box.X, Box.Y, 0, Source, Subresource, &Area);
            D3D11_MAPPED_SUBRESOURCE Map{};
            if (FAILED(Context->Map(Readback, 0, D3D11_MAP_READ, 0, &Map)))
            {
                Valid = false;
                return false;
            }
            struct ReleaseMap
            {
                ID3D11DeviceContext* Context;
                ID3D11Texture2D* Texture;
                ~ReleaseMap() { Context->Unmap(Texture, 0); }
            } Release{Context, Readback};
            const auto* Before = static_cast<const std::uint32_t*>(Map.pData);
            const auto Stride = Map.RowPitch / sizeof(std::uint32_t);
            const auto* After = Before + Stride * Box.H;
            if (BuildRows(Update, Box, Before, After, Stride)) return true;
            auto& Tile = Update.Tile;
            Tile.Box = Box;
            Tile.Colors.resize(Box.W * Box.H);
            for (unsigned Y = 0; Y < Box.H; ++Y)
            {
                std::memcpy(Tile.Colors.data() + Y * Box.W, After + Y * Stride, Box.W * 4);
            }
            for (auto& Color : Tile.Colors) Color |= 0xff000000u;
            return true;
        }

        auto Compare(ID3D11DeviceContext* Context, ID3D11Texture2D* Source, UINT Subresource,
            ScreenDelta& Update, DeltaMode Mode, ScreenBox Dirty) -> bool
        {
            const auto& Move = Update.Move;
            if (Valid && Mode == DeltaMode::Tiles && !Move.From.W && Dirty.Fits(Format.Width, Format.Height) &&
                Dirty.W <= 512 && Dirty.H <= 512 && Dirty.W * Dirty.H <= ScreenTile::MaxPixels &&
                (Format.Format == DXGI_FORMAT_B8G8R8A8_UNORM || Format.Format == DXGI_FORMAT_B8G8R8X8_UNORM))
            {
                return CompareDirty(Context, Source, Subresource, Update, Dirty);
            }
            Current ^= 1;
            if (Valid && Move.Fits(Format.Width, Format.Height))
            {
                // 借用即将覆盖的纹理处理重叠移动。再与真实采集逐像素比较，不能只相信元数据。
                const auto& R = Move.From;
                const D3D11_BOX Box{R.X, R.Y, 0, R.X + R.W, R.Y + R.H, 1};
                const D3D11_BOX Temp{0, 0, 0, R.W, R.H, 1};
                const auto Previous = Frames[Current ^ 1].Get();
                Context->CopySubresourceRegion(Frames[Current].Get(), 0, 0, 0, 0, Previous, 0, &Box);
                Context->CopySubresourceRegion(Previous, 0, Move.X, Move.Y, 0, Frames[Current].Get(), 0, &Temp);
            }
            Context->CopySubresourceRegion(Frames[Current].Get(), 0, 0, 0, 0, Source, Subresource, nullptr);
            if (!std::exchange(Valid, true)) return false;
            const UINT Zero[4]{};
            Commands->ClearUnorderedAccessViewUint(Output.Get(), Zero);
            ID3D11ShaderResourceView* Pair[]{Views[Current ^ 1].Get(), Views[Current].Get()};
            Commands->CSSetShaderResources(0, 2, Pair);
            Commands->CSSetUnorderedAccessViews(0, 1, Output.GetAddressOf(), nullptr);
            Commands->CSSetShader(Shader.Get(), nullptr, 0);
            Commands->Dispatch((Format.Width + 15) / 16, (Format.Height + 15) / 16, 1);
            ComPtr<ID3D11CommandList> List;
            if (FAILED(Commands->FinishCommandList(FALSE, &List))) return false;
            // Restore the GStreamer converter's immediate-context state after this dispatch.
            Context->ExecuteCommandList(List.Get(), TRUE);
            Context->CopyResource(Staging.Get(), Changes.Get());
            D3D11_MAPPED_SUBRESOURCE Map{};
            if (FAILED(Context->Map(Staging.Get(), 0, D3D11_MAP_READ, 0, &Map))) return false;
            auto* Words = static_cast<const UINT*>(Map.pData);
            const auto N = Words[0];
            const auto X = Format.Width - Words[1], Y = Format.Height - Words[2];
            const ScreenBox Box{X, Y, std::min(Format.Width, Words[3]) - X,
                std::min(Format.Height, Words[4]) - Y};
            const bool Sparse = Mode != DeltaMode::Deduplicate && !Move.From.W && N && N <= ScreenDelta::MaxPixels;
            if (Sparse)
            {
                std::memcpy(Pixels.data(), Words + 5, N * sizeof(ShaderPixel));
            }
            Context->Unmap(Staging.Get(), 0);
            if (!N) return true;
            if (Sparse && BuildShaderDelta(Update, std::span(Pixels).first(N), Scratch)) return true;
            Update.Rects.clear();
            if (Mode != DeltaMode::Tiles) return false;
            Update.Tile.Box = Box;
            return ReadTile(Context, Update.Tile);
        }
    };

    PixelTracker::PixelTracker() = default;
    PixelTracker::~PixelTracker() = default;

    auto PixelTracker::Reset() -> void
    {
        if (Gpu_) Gpu_->Valid = false;
    }

    auto PixelTracker::Compare(GstBuffer* Buffer, ScreenDelta& Update, DeltaMode Mode, ScreenBox Dirty) -> bool
    {
        const auto Width = Update.Width, Height = Update.Height;
        Update.Rects.clear();
        Update.Tile = {};
        if (Mode != DeltaMode::Tiles || !Update.Move.Fits(Width, Height)) Update.Move = {};
        auto* Memory = gst_buffer_peek_memory(Buffer, 0);
        if (!Memory || !gst_is_d3d11_memory(Memory)) { Reset(); return false; }
        auto* Native = GST_D3D11_MEMORY_CAST(Memory);
        GstMapInfo Map{};
        if (!Native->device || gst_d3d11_memory_get_native_type(Native) != GST_D3D11_MEMORY_NATIVE_TYPE_TEXTURE_2D ||
            !gst_memory_map(Memory, &Map, static_cast<GstMapFlags>(GST_MAP_READ | GST_MAP_D3D11)))
        {
            Reset();
            return false;
        }
        struct Unmap
        {
            GstMemory* Memory;
            GstMapInfo& Map;
            ~Unmap() { gst_memory_unmap(Memory, &Map); }
        } Release{Memory, Map};
        D3d11DeviceLock Lock(Native->device);
        auto* Device = gst_d3d11_device_get_device_handle(Native->device);
        auto* Texture = reinterpret_cast<ID3D11Texture2D*>(Map.data);
        D3D11_TEXTURE2D_DESC Desc{};
        Texture->GetDesc(&Desc);
        if (Desc.Width != Width || Desc.Height != Height || Desc.SampleDesc.Count != 1 ||
            (Desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM && Desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM &&
                Desc.Format != DXGI_FORMAT_B8G8R8X8_UNORM && Desc.Format != DXGI_FORMAT_R10G10B10A2_UNORM))
        {
            Reset();
            return false;
        }
        if (!Gpu_ || Gpu_->Device != Device || Desc.Format != Gpu_->Format.Format ||
            Desc.Width != Gpu_->Format.Width || Desc.Height != Gpu_->Format.Height)
        {
            Gpu_.reset();
            auto Candidate = std::make_unique<Resources>();
            if (!Candidate->Prepare(Device, Desc)) return false;
            Gpu_ = std::move(Candidate);
        }
        return Gpu_->Compare(gst_d3d11_device_get_device_context_handle(Native->device), Texture,
            gst_d3d11_memory_get_subresource_index(Native), Update, Mode, Dirty);
    }
} // namespace lr::media::detail
