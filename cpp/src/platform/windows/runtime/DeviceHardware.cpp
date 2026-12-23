#include <platform/windows/Runtime.hpp>
#include "Runtime/State.hpp"

#include <boost/json.hpp>

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <chrono>
#include <exception>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace lr::windows
{
    namespace
    {
        [[nodiscard]] auto HardwareError(std::string Text)
            -> DeviceHardwareResult
        {
            return {{}, std::move(Text)};
        }

        /** @brief 协议层已限制单帧大小。验证 UTF-8、JSON 和手机端可显示的字段，不回显异常原文。 */
        [[nodiscard]] auto HardwareReply(const Message& Reply)
            -> DeviceHardwareResult
        {
            if (Reply.Kind == Kind::Reject && Reply.Body.size() == 1 &&
                Reply.Body.front() != static_cast<std::uint8_t>(Rejection::Protocol))
            {
                return HardwareError("对方未允许查询硬件信息，请检查配对和接收状态。");
            }
            if (Reply.Kind != Kind::HostInfoReply || Reply.Body.empty())
            {
                return HardwareError("对方未提供硬件信息，请确认接收端版本支持此功能。");
            }

            auto Json = String(Reply.Body);
            boost::system::error_code Error;
            boost::json::parse_options Options;
            Options.max_depth = 8;
            const auto Parsed = boost::json::parse(Json, Error, {}, Options);
            const auto* Fields = Parsed.if_object();
            if (Error || !Fields)
            {
                return HardwareError("对方返回的硬件信息格式无效，请更新接收端后重试。");
            }
            bool HasDetails = false;
            for (const std::string_view Key : {"os", "cpu", "gpu", "ram", "board", "nic", "display", "uptime"})
            {
                const auto* Value = Fields->if_contains(Key);
                if (!Value || Value->is_null())
                {
                    continue;
                }
                const auto* Text = Value->if_string();
                if (!Text)
                {
                    return HardwareError("对方返回的硬件信息格式无效，请更新接收端后重试。");
                }
                if (Key != "uptime" && Text->find_first_not_of(" \t\r\n") != std::string_view::npos)
                {
                    HasDetails = true;
                }
            }
            if (!HasDetails)
            {
                return HardwareError("对方暂未提供可显示的硬件信息。");
            }
            return {std::move(Json), {}};
        }

        // 交给 Flutter 前核实真实格式和尺寸。限定系统内置的 JPEG 和 PNG 解码器。
        [[nodiscard]] auto ValidImage(Bytes& Data, UINT Width, UINT Height, bool Png) -> bool
        {
            using Microsoft::WRL::ComPtr;
            ComPtr<IWICImagingFactory> Factory;
            ComPtr<IWICStream> Stream;
            ComPtr<IWICBitmapDecoder> Decoder;
            ComPtr<IWICBitmapFrameDecode> Frame;
            UINT W = 0, H = 0;
            return SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                       IID_PPV_ARGS(&Factory))) &&
                SUCCEEDED(Factory->CreateStream(&Stream)) &&
                SUCCEEDED(Stream->InitializeFromMemory(Data.data(), static_cast<DWORD>(Data.size()))) &&
                SUCCEEDED(CoCreateInstance(Png ? CLSID_WICPngDecoder : CLSID_WICJpegDecoder, nullptr, CLSCTX_INPROC_SERVER,
                    IID_PPV_ARGS(&Decoder))) &&
                SUCCEEDED(Decoder->Initialize(Stream.Get(), WICDecodeMetadataCacheOnDemand)) &&
                SUCCEEDED(Decoder->GetFrame(0, &Frame)) && SUCCEEDED(Frame->GetSize(&W, &H)) &&
                W == Width && H == Height;
        }

        /** @brief 只有请求过高清扩展才解析分段，严格校验每一帧，绝不按任意远端长度分配内存。 */
        auto ReadWallpaperParts(ControlChannel& Wire, Message& Reply, bool HasCache, bool Native)
            -> asio::awaitable<void>
        {
            auto& Body = Reply.Body;
            if (Reply.Kind != Kind::PreviewSnapshotData || Body.empty()) co_return;
            if (HasCache && Body.size() == 1 && Body[0] == PreviewSampler::Unchanged) co_return;
            std::size_t Total = 0;
            if (Body.size() >= 4)
            {
                for (unsigned I = 0; I < 4; ++I) Total = (Total << 8) | Body[I];
            }
            const auto Budget = Native ? PreviewSampler::NativeBytes : PreviewSampler::DetailBytes;
            if (Total <= PreviewSampler::HeaderBytes || Total > Budget + PreviewSampler::HeaderBytes ||
                Body.size() != 4 + std::min(Total, PreviewSampler::ChunkBytes))
            {
                Body.clear();
                co_return;
            }
            Body.erase(Body.begin(), Body.begin() + 4);
            Body.reserve(Total);
            while (Body.size() < Total)
            {
                auto Part = co_await Wire.Read(runtime::WireWait);
                if (Part.Kind != Kind::PreviewSnapshotData ||
                    Part.Body.size() != std::min(Total - Body.size(), PreviewSampler::ChunkBytes))
                {
                    Body.clear();
                    co_return;
                }
                Body.insert(Body.end(), Part.Body.begin(), Part.Body.end());
            }
            if (!Native && ((Body[8] << 8 | Body[9]) > PreviewSampler::DetailWidth ||
                    (Body[10] << 8 | Body[11]) > PreviewSampler::DetailHeight || Body[12] != 0xff)) Body.clear();
        }

        [[nodiscard]] auto WallpaperReply(Message Reply) -> Bytes
        {
            auto& Body = Reply.Body;
            constexpr auto Header = PreviewSampler::HeaderBytes;
            if (Reply.Kind == Kind::PreviewSnapshotData && Body.size() == 1 && Body[0] == PreviewSampler::Unchanged)
                return std::move(Body);
            if (Reply.Kind != Kind::PreviewSnapshotData || Body.size() < Header + 4 ||
                Body.size() > Header + PreviewSampler::NativeBytes)
            {
                return {};
            }
            const auto Width = (Body[8] << 8) | Body[9];
            const auto Height = (Body[10] << 8) | Body[11];
            if (!Width || Width > PreviewSampler::NativeWidth || !Height || Height > PreviewSampler::NativeHeight ||
                static_cast<std::uint64_t>(Width) * Height > PreviewSampler::NativePixels)
            {
                return {};
            }
            Body.erase(Body.begin(), Body.begin() + Header);
            constexpr std::array<std::uint8_t, 8> Magic{137,80,78,71,13,10,26,10};
            constexpr std::array<std::uint8_t, 12> End{0,0,0,0,73,69,78,68,174,66,96,130};
            const bool Png = Body.size() >= 45 && std::equal(Magic.begin(), Magic.end(), Body.begin()) &&
                std::equal(End.begin(), End.end(), Body.end() - End.size());
            if (!Png && (Body[0] != 0xff || Body[1] != 0xd8 || Body[Body.size() - 2] != 0xff || Body.back() != 0xd9))
                return {};
            const auto Com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            const bool Valid = ValidImage(Body, Width, Height, Png);
            if (SUCCEEDED(Com)) CoUninitialize();
            return Valid ? std::move(Body) : Bytes{};
        }
    } // namespace

    auto DesktopService::State::DeviceQuery::Stop()
        -> void
    {
        if (auto Previous = std::exchange(Wire, {}))
        {
            Previous->Close();
        }
    }

    auto DesktopService::State::ReadDeviceData(DeviceQuery& Query, Digest Id, std::optional<Address> Nearby,
        std::optional<Digest> Cached, WallpaperSize Size, bool DirectOnly)
        -> asio::awaitable<DeviceReply>
    {
        Query.Stop();
        const auto Fail = [](std::string Error) { return DeviceReply{{}, std::move(Error)}; };
        const auto* Saved = Trust.Find(Id);
        const bool Hint = Nearby && Nearby->Port == Options.Control;
        if (DirectOnly && !Hint) co_return Fail("当前设备地址已变化，请重新确认。");
        const bool AccountLan = !Saved && Query.Request == Kind::PreviewSnapshotReq &&
            Hint && AccountLanSecret_ && Account.LanTag && !Options.TestInternet;
        const auto InitialTag = Account.LanTag;
        if (Closing || Options.ManagedReceiver || (!Saved && !AccountLan) || Id == DeviceIdentity.Fingerprint)
        {
            co_return Fail("只能查看已配对的其他电脑，请检查配对状态。");
        }
        if (Saved && Saved->Address.Port != Options.Control)
        {
            co_return Fail("设备的控制端口已变化，请重新配对。");
        }

        // 中继配对记录中的地址是服务地址，只有同指纹广播可以给它补充局域网地址。
        const auto Target = Hint ? *Nearby : Saved->Address;
        const bool AllowLan = !Options.TestInternet && CanUseRoute(MediaRoute::Lan) &&
            (Hint || (Saved && !Saved->HubCertificate));
        auto Local = AllowLan ? Route(Target.Ip) : std::nullopt;
        if (Local && Local->Tailscale && (AccountLan || !Options.Internet.TailnetEnabled))
        {
            Local.reset();
        }
        const bool MatchingHub = Saved && (!Saved->HubCertificate ||
            Saved->HubCertificate == Options.Internet.HubCertificate);
        const bool AllowHub = !DirectOnly && MatchingHub && UsingHub() && CanUseRoute(MediaRoute::TurnTls, true);
        if (!Local && !AllowHub)
        {
            if (DirectOnly) co_return Fail("无法直连核实这台电脑，请检查局域网或组网状态。");
            if (Saved && Saved->HubCertificate && (!MatchingHub || !UsingHub()))
            {
                co_return Fail("请连接配对时使用的中继，或在同一局域网内重试。");
            }
            co_return Fail("当前网络无法查询此电脑，请检查局域网或中继设置后重试。");
        }

        const auto Wire = std::make_shared<ControlChannel>(Io.get_executor(), Client, false);
        const bool Native = Query.Request == Kind::PreviewSnapshotReq && Size == WallpaperSize::Native;
        const auto Until = Clock::now() + (Native ? std::chrono::seconds(60) : runtime::SetupWait);
        asio::steady_timer Deadline(Io, Until);
        Deadline.async_wait([Weak = std::weak_ptr(Wire)](const boost::system::error_code& Error)
        {
            if (auto Channel = Weak.lock(); !Error && Channel)
            {
                Channel->Close();
            }
        });
        Query.Peer = Id;
        Query.Wire = Wire;
        const auto Authorized = [&]
        {
            return AccountLan ? AccountLanSecret_ && Account.LanTag == InitialTag : Trust.Find(Id) != nullptr;
        };
        const auto Current = [&]
        {
            return Query.Wire == Wire && !Closing && Clock::now() < Until && Authorized();
        };
        DeviceReply Result;
        bool Sent = false;
        try
        {
            bool Connected = false;
            if (Local)
            {
                try
                {
                    co_await Wire->Connect(Local->Address, Target, runtime::WireWait);
                    Connected = true;
                }
                catch (const boost::system::system_error&)
                {
                    // 只允许拨号失败时回退一次，身份校验失败或对端拒绝均不换路径重试。
                    Wire->Close();
                    if (!AllowHub || !Current())
                    {
                        throw;
                    }
                }
            }
            if (!Connected)
            {
                co_await OpenHubTunnel(Wire, {}, "DIAL " + Hex(Id) + " control");
            }
            const auto Verified = co_await Wire->Handshake(
                [Id](const Digest& Presented) { return Presented == Id; }, runtime::WireWait);
            if (Current() && Verified == Id)
            {
                if (Connected) Result.VerifiedAddress = Target.Ip;
                if (AccountLan)
                {
                    const auto Proof = runtime::ComputeAccountLanProof(*AccountLanSecret_, DeviceIdentity.Fingerprint, Id);
                    co_await Wire->Write(Kind::AccountLanAuth, Bytes(Proof.begin(), Proof.end()), runtime::WireWait);
                    if (!Current()) throw ProtocolError("account no longer available");
                }
                // 空请求表示真实桌面。两个版本都必须带「仅壁纸」参数 1。
                Bytes Arguments;
                const bool Wallpaper = Query.Request == Kind::PreviewSnapshotReq;
                if (Wallpaper)
                {
                    Arguments.push_back(1);
                    if (Size != WallpaperSize::Compact)
                    {
                        Arguments.push_back(Native ? 3 : 2);
                        if (Cached) Arguments.insert(Arguments.end(), Cached->begin(), Cached->end());
                    }
                }
                co_await Wire->Write(Query.Request, std::move(Arguments), runtime::WireWait);
                Sent = true;
                Result.Data = co_await Wire->Read(Native ? runtime::SetupWait : runtime::WireWait);
                if (Wallpaper && Size != WallpaperSize::Compact)
                    co_await ReadWallpaperParts(*Wire, Result.Data, Cached.has_value(), Native);
                else if (Wallpaper && Result.Data.Kind == Kind::PreviewSnapshotData &&
                    (Result.Data.Body.size() < PreviewSampler::HeaderBytes ||
                        Result.Data.Body.size() > PreviewSampler::HeaderBytes + PreviewSampler::MaxPayloadBytes ||
                        (Result.Data.Body[8] << 8 | Result.Data.Body[9]) > PreviewSampler::WallpaperWidth ||
                        (Result.Data.Body[10] << 8 | Result.Data.Body[11]) > PreviewSampler::WallpaperHeight))
                    Result.Data.Body.clear();
            }
            else
            {
                Result = Fail("设备身份已变化，请核对配对信息。");
            }
        }
        catch (const std::exception&)
        {
            if (Wire->IdentityRejected())
            {
                Result = Fail("对方证书与配对记录不符，请核对设备身份。");
                Result.Data.Kind = Kind::Reject;
            }
            else if (Sent)
            {
                Result = Fail("未收到设备信息，请检查接收端版本和网络后重试。");
            }
            else
            {
                Result = Fail("无法连接到已配对电脑，请确认对方在线并已开启接收。");
            }
        }
        if (Query.Wire != Wire)
        {
            co_return Fail("已取消设备查询。");
        }
        Query.Stop();
        if (Clock::now() >= Until || !Authorized())
        {
            co_return Fail("设备查询超时或授权已变化，请稍后重试。");
        }
        if (Query.Request == Kind::PreviewSnapshotReq && Size != WallpaperSize::Compact &&
            Result.Data.Kind == Kind::Reject && Result.Data.Body.size() == 1 &&
            Result.Data.Body[0] == static_cast<std::uint8_t>(Rejection::Protocol))
        {
            // 仅在明确的格式拒绝下逐级兼容 0.6.60、0.6.59。鉴权失败、损坏和超时不重试。
            if (Native) co_return co_await ReadDeviceData(Query, Id, Nearby, Cached, WallpaperSize::Detail);
            co_return co_await ReadDeviceData(Query, Id, Nearby, {}, WallpaperSize::Compact);
        }
        co_return Result;
    }

    auto DesktopService::QueryDeviceHardware(Digest Id, std::optional<Address> Nearby, bool DirectOnly)
        -> std::future<DeviceHardwareResult>
    {
        auto* Owner = Implementation.get();
        std::promise<DeviceHardwareResult> Promise;
        auto Completion = Promise.get_future();
        asio::co_spawn(Owner->Io, Owner->ReadDeviceData(Owner->Hardware_, Id, Nearby, {},
            WallpaperSize::Native, DirectOnly),
            [Owner, Promise = std::move(Promise)](std::exception_ptr Error, State::DeviceReply Result) mutable
            {
                auto Reply = Error ? HardwareError("硬件查询失败，请稍后重试。") :
                    !Result.Error.empty() ? HardwareError(std::move(Result.Error)) : HardwareReply(Result.Data);
                if (Reply.Error.empty()) Reply.VerifiedAddress = Result.VerifiedAddress;
                Promise.set_value(std::move(Reply));
                if (!Owner->Closing && Owner->Options.StateChanged)
                {
                    Owner->Options.StateChanged();
                }
            });
        return Completion;
    }

    auto DesktopService::CancelDeviceHardware()
        -> void
    {
        Implementation->Post([Owner = Implementation.get()] { Owner->Hardware_.Stop(); });
    }

    auto DesktopService::QueryDeviceWallpaper(Digest Id, std::optional<Address> Nearby,
        std::optional<Digest> Cached)
        -> std::future<std::optional<Bytes>>
    {
        auto* Owner = Implementation.get();
        std::promise<std::optional<Bytes>> Promise;
        auto Completion = Promise.get_future();
        asio::co_spawn(Owner->Io, Owner->ReadDeviceData(Owner->Wallpaper_, Id, Nearby, Cached),
            [Owner, Promise = std::move(Promise)](std::exception_ptr Error, State::DeviceReply Result) mutable
            {
                if (Error || (!Result.Error.empty() && Result.Data.Kind != Kind::Reject))
                    Promise.set_value(std::nullopt);
                else
                    Promise.set_value(WallpaperReply(std::move(Result.Data)));
                if (!Owner->Closing && Owner->Options.StateChanged) Owner->Options.StateChanged();
            });
        return Completion;
    }

    auto DesktopService::CancelDeviceWallpaper() -> void
    {
        Implementation->Post([Owner = Implementation.get()] { Owner->Wallpaper_.Stop(); });
    }
} // namespace lr::windows
