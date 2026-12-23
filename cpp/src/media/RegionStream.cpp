#include <media/detail/EndpointState.hpp>
#include <media/detail/D3d11Memory.hpp>

#include <chrono>

namespace lr::media
{
    using namespace std::chrono_literals;

    namespace
    {
        using detail::ScreenDelta;

        auto CommitTile(detail::DamageState& Damage, ScreenDelta& Update) -> void
        {
            if (Update.Move.From.W) ++Damage.Moves;
            if (!Update.Tile.Box.W) return;
            ++Damage.TileFrames;
            if (Update.Tile.Reference)
            {
                ++Damage.CacheHits;
                return;
            }
            Damage.Cached = std::move(Update.Tile);
            Damage.CacheSequence = Update.Sequence;
        }

        auto ResolveTile(const detail::DamageState& Damage, ScreenDelta& Update) -> bool
        {
            auto& Tile = Update.Tile;
            if (!Tile.Reference) return true;
            if (Tile.Reference != Damage.CacheSequence || Tile.Box.W != Damage.Cached.Box.W ||
                Tile.Box.H != Damage.Cached.Box.H) return false;
            Tile.Colors = Damage.Cached.Colors;
            return true;
        }

        // RTP depayloading may change start codes, insert parameter sets or remove AUD. Match the
        // coded slices themselves. This is a picture identifier inside DTLS, not authentication.
        auto PictureId(std::span<const std::uint8_t> Data, bool Hevc) noexcept -> std::uint64_t
        {
            auto Prefix = [&](std::size_t I)
            {
                if (I + 3 > Data.size() || Data[I] || Data[I + 1]) return 0u;
                if (Data[I + 2] == 1) return 3u;
                return I + 4 <= Data.size() && !Data[I + 2] && Data[I + 3] == 1 ? 4u : 0u;
            };
            // 一个 256..511 字节的长度前缀也以 00 00 01 开头，先检查是否刚好拼成完整 AU。
            std::size_t Scan = 0;
            while (Scan + 4 <= Data.size())
            {
                const auto N = (std::uint32_t{Data[Scan]} << 24) | (Data[Scan + 1] << 16) |
                    (Data[Scan + 2] << 8) | Data[Scan + 3];
                if (!N || N > Data.size() - Scan - 4) break;
                Scan += N + 4;
            }
            const bool Annex = Scan != Data.size();
            std::uint64_t Hash = 14695981039346656037ull;
            unsigned Slices = 0;
            for (std::size_t At = 0; At < Data.size();)
            {
                std::size_t Start = 0;
                if (Annex)
                {
                    const auto Code = Prefix(At);
                    if (!Code) return 0;
                    At += Code;
                    Start = At;
                    while (At < Data.size() && !Prefix(At)) ++At;
                }
                else
                {
                    if (At + 4 > Data.size()) return 0;
                    const auto N = (std::uint32_t{Data[At]} << 24) | (Data[At + 1] << 16) |
                        (Data[At + 2] << 8) | Data[At + 3];
                    Start = At + 4;
                    if (N > Data.size() - Start) return 0;
                    At = Start + N;
                }
                if (At <= Start) return 0;
                const unsigned Type = Hevc ? (Data[Start] >> 1) & 63u : Data[Start] & 31u;
                if (Hevc ? Type > 31 : (Type < 1 || Type > 5)) continue;
                ++Slices;
                for (auto I = Start; I < At; ++I) Hash = (Hash ^ Data[I]) * 1099511628211ull;
            }
            return Slices ? Hash : 0;
        }
    }

    auto Endpoint::EndpointState::PaintTestFrame(GstBuffer* Buffer) noexcept -> bool
    {
        const auto Size = CaptureFrames.Read();
        if (!Size.Width || !Size.Height) return false;
        try
        {
            SyntheticPixels.resize(std::size_t{Size.Width} * Size.Height);
            Options.TestPixels(Size.Frames, Size.Width, Size.Height, SyntheticPixels);
            auto* Memory = gst_buffer_peek_memory(Buffer, 0);
            return detail::WriteTexture(Memory, [&](ID3D11Texture2D* Texture, UINT Index) noexcept
            {
                const auto* Dev = GST_D3D11_MEMORY_CAST(Memory);
                auto* Context = gst_d3d11_device_get_device_context_handle(Dev->device);
                Context->UpdateSubresource(Texture, Index, nullptr, SyntheticPixels.data(), Size.Width * 4, 0);
            });
        }
        catch (...) { return false; }
    }

    bool Endpoint::CanPresentRegions() const
    {
        const auto& S = *State;
        return !S.Options.Sending && (S.NativePresenter || !S.Options.VideoWindow) &&
            S.Options.Video.Codec != VideoCodec::Av1 && S.Options.Video.Color == VideoColor::Sdr;
    }

    void Endpoint::SetDamageMode(bool Enabled, bool Regions, bool Tiles)
    {
        auto& S = *State;
        auto& D = S.Damage;
        const bool Patches = Enabled && Regions && !S.Options.CaptureHdr &&
            S.Options.Video.Codec != VideoCodec::Av1 && S.Options.Video.Color == VideoColor::Sdr &&
            (Tiles || S.Options.Video.Chroma == VideoChroma::Yuv420);
        const bool Before = D.Enabled.exchange(Enabled);
        const bool Extended = Tiles && Patches;
        const auto OldTiles = D.Tiles.exchange(Extended);
        if (D.Regions.exchange(Patches) == Patches && Enabled == Before && OldTiles == Extended) return;
        {
            std::scoped_lock Guard(D.Mutex);
            D.Base = D.Sequence = D.Acknowledged = 0;
            D.CacheSequence = 0;
            D.Cached = {};
            D.PauseRegionsUntil = {};
            D.Decoding = {};
        }
        D.Reset = true;
        if (S.NativeCapture) S.NativeCapture->SetDynamicSaver(Enabled);
        if (S.Options.Sending && Before) D.Recover = true;
    }

    auto Endpoint::EndpointState::ObservePicture(GstBuffer* Buffer) noexcept -> void
    {
        if (!Buffer || !GST_BUFFER_PTS_IS_VALID(Buffer)) return;
        // NVENC 为解码顺序重设时间原点。对零 B 帧流，从编码器的首对输入/输出测出偏移，
        // 所有后续区域仍要求逐帧严格匹配。若滤镜、队列丢了一帧则交回视频路径。
        if (Options.Sending && !GST_CLOCK_TIME_IS_VALID(Damage.EncoderOffset))
        {
            const auto Input = Damage.FirstInput.load();
            if (GST_CLOCK_TIME_IS_VALID(Input)) Damage.EncoderOffset = GST_BUFFER_PTS(Buffer) - Input;
        }
        if (!Damage.Regions) return;
        std::uint64_t Id = 0;
        GstMapInfo Map{};
        if (gst_buffer_map(Buffer, &Map, GST_MAP_READ))
        {
            Id = PictureId({Map.data, Map.size}, Options.Video.Codec == VideoCodec::Hevc);
            gst_buffer_unmap(Buffer, &Map);
        }
        std::scoped_lock Guard(Damage.Mutex);
        if (Options.Sending)
        {
            Damage.Base = Id;
            Damage.BaseTime = GST_BUFFER_PTS(Buffer) - Damage.EncoderOffset;
            Damage.Sequence = Damage.Acknowledged = 0;
            Damage.CacheSequence = 0;
            Damage.VideoBytes = gst_buffer_get_size(Buffer);
        }
        else
        {
            Damage.Decoding[Damage.Write++ % Damage.Decoding.size()] = {GST_BUFFER_PTS(Buffer), Id};
        }
    }

    auto Endpoint::EndpointState::PresentPicture(GstBuffer* Buffer) noexcept -> void
    {
        if (!Damage.Regions || !Buffer) return;
        std::scoped_lock Guard(Damage.Mutex);
        Damage.Base = Damage.Sequence = 0;
        Damage.CacheSequence = 0;
        Damage.BaseTime = GST_BUFFER_PTS(Buffer);
        for (auto& [Pts, Id] : Damage.Decoding)
        {
            if (Id && Damage.BaseTime == Pts) Damage.Base = std::exchange(Id, 0);
        }
    }

    auto Endpoint::EndpointState::FilterCapture(GstBuffer* Buffer) noexcept -> bool
    {
        auto& D = Damage;
        const auto Now = Clock::now();
        const auto Pass = [&]
        {
            D.LastSubmitted = GST_BUFFER_PTS(Buffer);
            D.LastVideo = Now;
            return false;
        };
        try
        {
            const auto Capture = GST_BUFFER_OFFSET(Buffer);
            const auto Previous = std::exchange(D.LastCapture, Capture);
            if (D.Reset.exchange(false) || !ChannelIsOpen || !Frames.Any() ||
                GST_BUFFER_FLAG_IS_SET(Buffer, GST_BUFFER_FLAG_DISCONT))
            {
                D.Tracker.Reset();
                D.Moving = 0;
                D.Refinement = {};
                D.BypassUntil = {};
                return Pass();
            }
            // CaptureState 只给真正的新画面分配序号。保活复推的同一张纹理不用再跑 GPU 比较。
            if (NativeCapture && Capture != GST_BUFFER_OFFSET_NONE && Capture == Previous &&
                Now - D.LastVideo < 2s && D.Refinement.Colors.empty())
            {
                ++D.Skipped;
                return true;
            }
            if (Now < D.BypassUntil) return Pass();
            const unsigned W = PendingCaptureSize >> 16, H = PendingCaptureSize & 65535u;
            const bool Extended = D.Tiles && D.Regions && PendingCaptureSize == D.EncodedSize;
            ScreenDelta Update{0, 0, W, H};
            if (Extended && NativeCapture && Capture != GST_BUFFER_OFFSET_NONE &&
                Previous != GST_BUFFER_OFFSET_NONE && Capture == Previous + 1)
            {
                Update.Move = NativeCapture->MoveHint(Capture);
                if (!Update.Move.Fits(W, H)) Update.Move = {};
            }
            if (!D.Tracker.Compare(Buffer, W, H, D.Pixels, Update.Move, Extended ? &Update.Tile : nullptr))
            {
                D.Refinement = {};
                // 连续大运动时暂停逐帧回读，期间不丢任何视频帧。恢复检测先用新画面重建参考。
                if (++D.Moving >= 4)
                {
                    D.Moving = 0;
                    D.BypassUntil = Now + 250ms;
                    D.Tracker.Reset();
                }
                return Pass();
            }
            ++D.Compared;
            D.Moving = 0;
            const bool Still = D.Pixels.empty() && !Update.Tile.Box.W && !Update.Move.From.W;
            const bool Refine = Extended && Still && !D.Refinement.Colors.empty() && Now - D.LastVideo >= 180ms;
            if (!Still || !Extended) D.Refinement = {};
            if (Now - D.LastVideo >= 2s || D.Reset || !D.Enabled)
            {
                D.Refinement = {};
                return Pass();
            }
            if (Still && !Refine)
            {
                ++D.Skipped;
                return true;
            }
            if (!D.Regions || PendingCaptureSize != D.EncodedSize || !GST_CLOCK_TIME_IS_VALID(D.LastSubmitted))
                return Pass();
            if (Refine) Update.Tile = std::exchange(D.Refinement, {});
            if (!Update.Tile.Box.W && !Update.Move.From.W && !Update.Build(D.Pixels)) return Pass();
            std::size_t Budget = 0;
            {
                std::scoped_lock Guard(D.Mutex);
                if (!D.Base || D.LastSubmitted != D.BaseTime || Now < D.PauseRegionsUntil)
                    return Pass();
                if (D.Sequence && ((D.Sequence - D.Acknowledged >= 24) ||
                        (D.Acknowledged == 0 && Now - D.FirstPatch > 400ms)))
                {
                    D.PauseRegionsUntil = Now + 2s;
                    return Pass();
                }
                // 缓存仅在同一个已解码基帧内有效。不引用尚未得到对端确认的像素。
                if (Update.Tile.Box.W && D.CacheSequence && D.CacheSequence <= D.Acknowledged &&
                    Update.Tile.Box.W == D.Cached.Box.W && Update.Tile.Box.H == D.Cached.Box.H &&
                    Update.Tile.Colors == D.Cached.Colors)
                {
                    Update.Tile.Reference = D.CacheSequence;
                }
                Budget = std::clamp<std::size_t>(D.VideoBytes, 64, detail::ScreenTile::MaxBytes);
                Update.Base = D.Base;
                Update.Sequence = D.Sequence + 1;
            }
            const auto Packet = Update.Pack(ScreenDelta::Update);
            if (Packet.empty()) return Pass();
            if (Update.Tile.Box.W)
            {
                // 对文字允许用一帧的平均预算。预算不足先交给视频，再在画面稳定时补发精确色值。
                const auto PerFrame = TargetKbps.load() * 125u / std::max(1u, D.TargetFps.load());
                Budget = Refine ? detail::ScreenTile::MaxBytes : std::clamp(PerFrame, 64u, 2048u);
            }
            if (Packet.size() > Budget)
            {
                if (Update.Tile.Box.W && !Update.Tile.Reference) D.Refinement = std::move(Update.Tile);
                return Pass();
            }
            {
                std::scoped_lock Guard(D.Mutex);
                if (D.Reset || D.Base != Update.Base || D.BaseTime != D.LastSubmitted ||
                    D.Sequence + 1 != Update.Sequence || (Packet[2] == 2 && !D.Tiles)) return Pass();
                if (Update.Sequence == 1) D.FirstPatch = Now;
                D.Sequence = Update.Sequence;
            }
            if (Stopping || !D.Regions || (Options.CaptureAllowed && !Options.CaptureAllowed()) ||
                !SendRegion(Packet)) return Pass();
            if (Packet[2] == 2)
            {
                std::scoped_lock Guard(D.Mutex);
                if (D.Base == Update.Base && D.Sequence == Update.Sequence) CommitTile(D, Update);
                if (Refine) ++D.Refined;
            }
            ++D.Patches;
            (void)D.Activity.Record(FrameTime(), false);
            return true;
        }
        catch (...)
        {
            D.Tracker.Reset();
            D.Refinement = {};
            D.BypassUntil = Now + 1s;
            return Pass();
        }
    }

    auto Endpoint::EndpointState::ReceiveRegion(GBytes* Data) noexcept -> bool
    {
        if (Stopping || !Data) return false;
        gsize Size = 0;
        const auto* Raw = static_cast<const std::uint8_t*>(g_bytes_get_data(Data, &Size));
        if (Size < 16 || Raw[0] != 'P' || Raw[1] != 'K' || (Raw[2] != 1 && Raw[2] != 2)) return false;
        auto& D = Damage;
        if (!D.Regions || Size > detail::ScreenTile::MaxBytes || (Raw[2] == 2 && !D.Tiles)) return true;
        try
        {
            ScreenDelta Update;
            const auto Kind = Update.Read({Raw, Size});
            if (!Kind) return true;
            D.BytesUsed += Size;
            bool Accepted = false;
            {
                std::scoped_lock Guard(D.Mutex);
                if (Options.Sending)
                {
                    if (D.Base != Update.Base || Update.Sequence > D.Sequence || Update.Sequence <= D.Acknowledged)
                        return true;
                    if (Kind == ScreenDelta::Accepted) D.Acknowledged = Update.Sequence;
                    if (Kind == ScreenDelta::Repair)
                    {
                        D.Base = 0;
                        D.PauseRegionsUntil = Clock::now() + 2s;
                        D.Recover = true;
                        ++D.Repairs;
                    }
                    return true;
                }
                if (Kind != ScreenDelta::Update) return true;
                const auto Image = Frames.Read();
                Accepted = !RecordingActive && D.Base == Update.Base && Update.Sequence == D.Sequence + 1 &&
                    Image.Width == Update.Width && Image.Height == Update.Height && ResolveTile(D, Update) &&
                    (NativePresenter ? NativePresenter->ApplyRegion(Update, D.BaseTime) : !Options.VideoWindow);
                if (Accepted)
                {
                    CommitTile(D, Update);
                    ++D.Sequence;
                    ++D.Patches;
                    (void)D.Activity.Record(FrameTime(), false);
                }
                else ++D.Repairs;
            }
            if (!Accepted || Raw[2] == 2 || Update.Sequence == 1 || Update.Sequence % 8 == 0)
                (void)SendRegion(Update.Pack(Accepted ? ScreenDelta::Accepted : ScreenDelta::Repair));
        }
        catch (...)
        {
            // 不提交未完成的区域。发送端的在途上限和定时全图会恢复画面。
        }
        return true;
    }
} // namespace lr::media
