#include <media/detail/EndpointState.hpp>
#include <media/detail/D3d11Memory.hpp>

#include <chrono>
#include <cstring>

namespace lr::media
{
    using namespace std::chrono_literals;

    namespace
    {
        using detail::ScreenDelta;

        /** @brief 新基帧的首个局部包可能早于 WebRTC 视频呈现。偶发拒绝后早些再试，连续拒绝保留退避。 */
        [[nodiscard]] constexpr auto RepairPause(bool Direct, std::uint32_t Rejected,
            Clock::time_point PreviousEnd, Clock::time_point Now) noexcept
            -> std::chrono::milliseconds
        {
            if (Direct || Rejected != 1) return 2s;
            if (PreviousEnd != Clock::time_point{} && Now - PreviousEnd < 2s) return 2s;
            return 250ms;
        }

        static_assert(RepairPause(false, 1, {}, {}) == 250ms);
        static_assert(RepairPause(false, 1, Clock::time_point{1s}, Clock::time_point{2999ms}) == 2s);
        static_assert(RepairPause(false, 1, Clock::time_point{1s}, Clock::time_point{3s}) == 250ms);
        static_assert(RepairPause(false, 2, {}, {}) == 2s && RepairPause(true, 1, {}, {}) == 2s);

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
                    // 跳过没有零字节的切片正文，仍按原顺序识别三字节和四字节起始码。
                    while (At < Data.size())
                    {
                        const auto* Zero = static_cast<const std::uint8_t*>(
                            std::memchr(Data.data() + At, 0, Data.size() - At));
                        if (!Zero) { At = Data.size(); break; }
                        At = static_cast<std::size_t>(Zero - Data.data());
                        if (Prefix(At)) break;
                        ++At;
                    }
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

    auto detail::RegionPicture::Assign(GstBuffer* Buffer, bool Hevc) noexcept
        -> void
    {
        Clear();
        if (!Buffer) return;
        constexpr std::size_t Limit = 256u * 1024u;
        Hevc_ = Hevc;
        // share 建立独立的只读子块。原缓冲仍可写元数据，后续写入正文时由 GStreamer 分离。
        // 不持有池内缓冲、父缓冲、特殊分配器或远大于当前正文的底层存储。
        if (!Buffer->pool && gst_buffer_n_memory(Buffer) == 1)
        {
            auto* Memory = gst_buffer_peek_memory(Buffer, 0);
            if (Memory && !Memory->parent && Memory->size >= 512 && Memory->size <= Limit &&
                Memory->maxsize <= Limit + 4096 && !GST_MEMORY_IS_NO_SHARE(Memory) &&
                !GST_MEMORY_IS_NOT_MAPPABLE(Memory) && gst_memory_is_type(Memory, GST_ALLOCATOR_SYSMEM) &&
                !gst_buffer_get_parent_buffer_meta(Buffer))
            {
                View_.reset(gst_memory_share(Memory, 0, -1));
                if (View_) return;
            }
        }
        GstMapInfo Map{};
        if (gst_buffer_map(Buffer, &Map, GST_MAP_READ))
        {
            // 连续视频中只有下一次局部更新会引用的那一帧需要切片标识。小包直接算，
            // 大于 256 KiB 的帧也直接算，避免超大关键帧撑大解码等候表中的每个槽。
            if (Map.size >= 512 && Map.size <= Limit)
            {
                try
                {
                    Pending_.assign(Map.data, Map.data + Map.size);
                }
                catch (...) { Pending_.clear(); }
            }
            if (Pending_.empty()) Id_ = PictureId({Map.data, Map.size}, Hevc);
            gst_buffer_unmap(Buffer, &Map);
        }
    }

    auto detail::RegionPicture::Resolve() noexcept
        -> std::uint64_t
    {
        if (View_)
        {
            GstMapInfo Map{};
            if (gst_memory_map(View_.get(), &Map, GST_MAP_READ))
            {
                Id_ = PictureId({Map.data, Map.size}, Hevc_);
                gst_memory_unmap(View_.get(), &Map);
            }
            View_.reset();
        }
        else if (!Pending_.empty())
        {
            Id_ = PictureId(Pending_, Hevc_);
            Pending_.clear();
        }
        return Id_;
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
            D.Base.Clear();
            D.Sequence = D.Acknowledged = 0;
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
        Damage.Incoming.Assign(Buffer, Options.Video.Codec == VideoCodec::Hevc);
        std::scoped_lock Guard(Damage.Mutex);
        if (!Damage.Regions) return;
        if (Options.Sending)
        {
            std::swap(Damage.Base, Damage.Incoming);
            Damage.BaseTime = GST_BUFFER_PTS(Buffer) - Damage.EncoderOffset;
            Damage.Sequence = Damage.Acknowledged = 0;
            Damage.CacheSequence = 0;
            Damage.VideoBytes = gst_buffer_get_size(Buffer);
        }
        else
        {
            auto& Slot = Damage.Decoding[Damage.Write++ % Damage.Decoding.size()];
            Slot.Pts = GST_BUFFER_PTS(Buffer);
            std::swap(Slot.Picture, Damage.Incoming);
        }
    }

    auto Endpoint::EndpointState::PresentPicture(GstBuffer* Buffer) noexcept -> void
    {
        if (!Damage.Regions || !Buffer) return;
        std::scoped_lock Guard(Damage.Mutex);
        Damage.Base.Clear();
        Damage.Sequence = 0;
        Damage.CacheSequence = 0;
        Damage.BaseTime = GST_BUFFER_PTS(Buffer);
        if (!GST_CLOCK_TIME_IS_VALID(Damage.BaseTime)) return;
        for (auto& [Pts, Picture] : Damage.Decoding)
        {
            if (Damage.BaseTime == Pts)
            {
                std::swap(Damage.Base, Picture);
                Pts = GST_CLOCK_TIME_NONE;
            }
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
                D.MotionBackoff = 0;
                D.Refinement = {};
                D.BypassUntil = {};
                return Pass();
            }
            // CaptureState 只给真正的新画面分配序号。保活复推的同一张纹理不用再跑 GPU 比较。
            const auto KeepaliveGap = (D.Regions && D.Sequence > 0) ? 8s : 2s;
            if (NativeCapture && Capture != GST_BUFFER_OFFSET_NONE && Capture == Previous &&
                Now - D.LastVideo < KeepaliveGap && D.Refinement.Colors.empty())
            {
                ++D.Skipped;
                return true;
            }
            if (Now < D.BypassUntil) return Pass();
            const unsigned W = PendingCaptureSize >> 16, H = PendingCaptureSize & 65535u;
            const bool Regions = D.Regions && PendingCaptureSize == D.EncodedSize;
            const bool Extended = D.Tiles && Regions;
            const auto Mode = Extended ? detail::DeltaMode::Tiles : Regions ? detail::DeltaMode::Rectangles
                                                                           : detail::DeltaMode::Deduplicate;
            ScreenDelta Update{0, 0, W, H};
            detail::ScreenBox Dirty;
            if (Extended && NativeCapture && Now - D.LastVideo < KeepaliveGap && Capture != GST_BUFFER_OFFSET_NONE &&
                Previous != GST_BUFFER_OFFSET_NONE && Capture == Previous + 1)
            {
                const auto Hint = NativeCapture->DamageHint(Capture);
                if (Hint.Move.Fits(W, H)) Update.Move = Hint.Move;
                else if (!Hint.Move.From.W && Hint.Dirty.Fits(W, H)) Dirty = Hint.Dirty;
            }
            if (!D.Tracker.Compare(Buffer, Update, Mode, Dirty))
            {
                D.Refinement = {};
                // 连续全屏运动（3D 游戏/视频播放）按指数退避暂停 4K ComputeShader 与同步回读（250ms->500ms->1s->2s->4s->8s），
                // 进入深退避后单帧探测命中全屏运动即立刻续期，彻底消除游戏期间周期性 GPU 回读微卡顿。
                const unsigned MotionThreshold = D.MotionBackoff >= 2u ? 1u : 4u;
                if (++D.Moving >= MotionThreshold)
                {
                    D.Moving = 0;
                    const auto BackoffMs = std::chrono::milliseconds(
                        250u << std::min(D.MotionBackoff, 5u));
                    if (D.MotionBackoff < 5u)
                    {
                        ++D.MotionBackoff;
                    }
                    D.BypassUntil = Now + BackoffMs;
                    D.Tracker.Reset();
                }
                return Pass();
            }
            ++D.Compared;
            D.Moving = 0;
            D.MotionBackoff = 0;
            const bool Still = Update.Rects.empty() && !Update.Tile.Box.W && !Update.Move.From.W;
            const bool Refine = Extended && Still && !D.Refinement.Colors.empty() && Now - D.LastVideo >= 180ms;
            if (!Still || !Extended) D.Refinement = {};
            if (Now - D.LastVideo >= KeepaliveGap || D.Reset || !D.Enabled)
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
            std::size_t Budget = 0;
            {
                std::scoped_lock Guard(D.Mutex);
                if (D.LastSubmitted != D.BaseTime || Now < D.PauseRegionsUntil)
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
                Update.Base = D.Base.Resolve();
                if (!Update.Base) return Pass();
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
                if (D.Reset || D.BaseTime != D.LastSubmitted || D.Base.Resolve() != Update.Base ||
                    D.Sequence + 1 != Update.Sequence || (Packet[2] == 2 && !D.Tiles)) return Pass();
                if (Update.Sequence == 1) D.FirstPatch = Now;
                D.Sequence = Update.Sequence;
            }
            if (Stopping || !D.Regions || (Options.CaptureAllowed && !Options.CaptureAllowed()) ||
                !SendRegion(Packet)) return Pass();
            if (Packet[2] == 2)
            {
                std::scoped_lock Guard(D.Mutex);
                if (D.Sequence == Update.Sequence && D.Base.Resolve() == Update.Base) CommitTile(D, Update);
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
                    if (Update.Sequence > D.Sequence || Update.Sequence <= D.Acknowledged ||
                        D.Base.Resolve() != Update.Base)
                        return true;
                    if (Kind == ScreenDelta::Accepted) D.Acknowledged = Update.Sequence;
                    if (Kind == ScreenDelta::Repair)
                    {
                        D.Base.Clear();
                        const auto Now = Clock::now();
                        D.PauseRegionsUntil = Now + RepairPause(Options.DirectLanKey.has_value(),
                            Update.Sequence, D.PauseRegionsUntil, Now);
                        D.Recover = true;
                        ++D.Repairs;
                    }
                    return true;
                }
                if (Kind != ScreenDelta::Update) return true;
                const auto Image = Frames.Read();
                Accepted = !RecordingActive && Update.Sequence == D.Sequence + 1 &&
                    Image.Width == Update.Width && Image.Height == Update.Height && D.Base.Resolve() == Update.Base &&
                    ResolveTile(D, Update) &&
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
