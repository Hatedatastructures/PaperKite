#include <media/detail/Damage.hpp>
#include <media/detail/D3d11Memory.hpp>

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
    if (!lane && Count) InterlockedAdd(Changes[0], Count, Offset);
    GroupMemoryBarrierWithGroupSync();
    if (dirty && Offset + slot < 2048)
    {
        uint i = 1 + 2 * (Offset + slot);
        uint3 c = (uint3)round(saturate(rgb) * 255);
        Changes[i] = id.y * w + id.x;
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
        ComPtr<ID3D11ShaderResourceView> Views[2];
        ComPtr<ID3D11Buffer> Changes, Staging;
        ComPtr<ID3D11UnorderedAccessView> Output;
        unsigned Current = 0;
        bool Valid = false;

        auto Prepare(ID3D11Device* Adapter, D3D11_TEXTURE2D_DESC Desc) -> bool
        {
            static_assert(ScreenDelta::MaxPixels == 2048 && sizeof(ChangedPixel) == 8);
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
            Buffer.ByteWidth = (1 + ScreenDelta::MaxPixels * 2) * sizeof(UINT);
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

        auto Compare(ID3D11DeviceContext* Context, ID3D11Texture2D* Source, UINT Subresource,
            std::vector<ChangedPixel>& Result) -> bool
        {
            Current ^= 1;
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
            if (N <= ScreenDelta::MaxPixels)
            {
                Result.resize(N);
                if (N) std::memcpy(Result.data(), Words + 1, N * sizeof(ChangedPixel));
            }
            Context->Unmap(Staging.Get(), 0);
            return N <= ScreenDelta::MaxPixels;
        }
    };

    PixelTracker::PixelTracker() = default;
    PixelTracker::~PixelTracker() = default;

    auto PixelTracker::Reset() -> void
    {
        if (Gpu_) Gpu_->Valid = false;
    }

    auto PixelTracker::Compare(GstBuffer* Buffer, unsigned Width, unsigned Height,
        std::vector<ChangedPixel>& Changes) -> bool
    {
        Changes.reserve(ScreenDelta::MaxPixels);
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
            gst_d3d11_memory_get_subresource_index(Native), Changes);
    }
} // namespace lr::media::detail
