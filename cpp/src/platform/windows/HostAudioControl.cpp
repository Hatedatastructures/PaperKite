#include <platform/windows/HostAudioControl.hpp>
#include <platform/windows/System.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <propsys.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <string_view>
#include <utility>

namespace lr::windows
{
    namespace
    {
        using Microsoft::WRL::ComPtr;

        [[nodiscard]] auto ContainsNoCase(std::string_view Haystack, std::string_view Needle) -> bool
        {
            if (Needle.empty() || Haystack.size() < Needle.size())
            {
                return false;
            }
            for (std::size_t I = 0; I + Needle.size() <= Haystack.size(); ++I)
            {
                bool Match = true;
                for (std::size_t J = 0; J < Needle.size(); ++J)
                {
                    if (std::tolower(static_cast<unsigned char>(Haystack[I + J])) !=
                        std::tolower(static_cast<unsigned char>(Needle[J])))
                    {
                        Match = false;
                        break;
                    }
                }
                if (Match)
                {
                    return true;
                }
            }
            return false;
        }
    } // namespace

    auto EnumerateVirtualAudioOutputs()
        -> std::vector<VirtualAudioEndpointInfo>
    {
        std::vector<VirtualAudioEndpointInfo> Out;
        const HRESULT CoHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool CoOwned = SUCCEEDED(CoHr);
        struct CoGuard
        {
            bool Owned;
            ~CoGuard() { if (Owned) CoUninitialize(); }
        } Guard{CoOwned};

        ComPtr<IMMDeviceEnumerator> Enumerator;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                IID_PPV_ARGS(Enumerator.GetAddressOf()))) || !Enumerator)
        {
            return Out;
        }
        ComPtr<IMMDeviceCollection> Collection;
        if (FAILED(Enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE,
                Collection.GetAddressOf())) || !Collection)
        {
            return Out;
        }
        UINT Count = 0;
        if (FAILED(Collection->GetCount(&Count)))
        {
            return Out;
        }
        constexpr std::array<std::string_view, 7> Keywords{
            "cable input", "vb-audio", "virtual audio", "voicemeeter", "steam streaming",
            "gameviewer", "nevaudio"};
        for (UINT I = 0; I < Count; ++I)
        {
            ComPtr<IMMDevice> Dev;
            if (FAILED(Collection->Item(I, Dev.GetAddressOf())) || !Dev)
            {
                continue;
            }
            ComPtr<IPropertyStore> Props;
            std::string Friendly;
            if (SUCCEEDED(Dev->OpenPropertyStore(STGM_READ, Props.GetAddressOf())) && Props)
            {
                PROPVARIANT Val;
                PropVariantInit(&Val);
                if (SUCCEEDED(Props->GetValue(PKEY_Device_FriendlyName, &Val)) &&
                    Val.vt == VT_LPWSTR && Val.pwszVal)
                {
                    Friendly = Utf8(Val.pwszVal);
                }
                PropVariantClear(&Val);
            }
            const bool IsVirtual = std::ranges::any_of(Keywords,
                [&](std::string_view Kw) { return ContainsNoCase(Friendly, Kw); });
            if (!IsVirtual)
            {
                continue;
            }
            LPWSTR RawId = nullptr;
            std::string Id;
            if (SUCCEEDED(Dev->GetId(&RawId)) && RawId)
            {
                Id = Utf8(RawId);
                CoTaskMemFree(RawId);
            }
            Out.push_back({std::move(Id), std::move(Friendly)});
        }
        return Out;
    }

    auto EvaluateHostMuteIsolation(bool Requested)
        -> HostMuteIsolationStatus
    {
        if (!Requested)
        {
            return HostMuteIsolationStatus::Disabled;
        }
        return EnumerateVirtualAudioOutputs().empty()
            ? HostMuteIsolationStatus::RequiresVirtualAudioEndpoint
            : HostMuteIsolationStatus::ActiveVirtualEndpoint;
    }

    struct AudioDeviceWatcher::Impl final : public IMMNotificationClient
    {
        explicit Impl(ChangeCallback Cb) : Callback_(std::move(Cb))
        {
            const HRESULT CoHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            CoOwned_ = SUCCEEDED(CoHr);
            if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                    IID_PPV_ARGS(Enumerator_.GetAddressOf()))) && Enumerator_)
            {
                Enumerator_->RegisterEndpointNotificationCallback(this);
            }
        }

        ~Impl()
        {
            if (Enumerator_)
            {
                Enumerator_->UnregisterEndpointNotificationCallback(this);
                Enumerator_.Reset();
            }
            if (CoOwned_)
            {
                CoUninitialize();
            }
        }

        ULONG STDMETHODCALLTYPE AddRef() override { return ++RefCount_; }
        ULONG STDMETHODCALLTYPE Release() override { return --RefCount_; }
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID Riid, void** Out) override
        {
            if (!Out)
            {
                return E_POINTER;
            }
            if (Riid == __uuidof(IUnknown) || Riid == __uuidof(IMMNotificationClient))
            {
                *Out = static_cast<IMMNotificationClient*>(this);
                AddRef();
                return S_OK;
            }
            *Out = nullptr;
            return E_NOINTERFACE;
        }

        HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override
        {
            Notify();
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override
        {
            Notify();
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override
        {
            Notify();
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow, ERole, LPCWSTR) override
        {
            Notify();
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override
        {
            return S_OK;
        }

        void Notify()
        {
            if (Callback_)
            {
                try
                {
                    Callback_();
                }
                catch (...)
                {
                }
            }
        }

        std::atomic<ULONG> RefCount_{1};
        ChangeCallback Callback_;
        ComPtr<IMMDeviceEnumerator> Enumerator_;
        bool CoOwned_ = false;
    };

    AudioDeviceWatcher::AudioDeviceWatcher(ChangeCallback OnChanged)
        : State_(std::make_unique<Impl>(std::move(OnChanged)))
    {
    }

    AudioDeviceWatcher::~AudioDeviceWatcher() = default;

    auto HostMuteIsolationName(HostMuteIsolationStatus Status) noexcept
        -> const char*
    {
        switch (Status)
        {
        case HostMuteIsolationStatus::ActiveVirtualEndpoint:
            return "active_virtual_endpoint";
        case HostMuteIsolationStatus::RequiresVirtualAudioEndpoint:
            return "requires_virtual_audio_endpoint";
        case HostMuteIsolationStatus::Disabled:
        default:
            return "disabled";
        }
    }

    struct ScopedPhysicalSpeakerMute::Impl
    {
        ComPtr<IAudioEndpointVolume> Volume;
        BOOL WasMuted = FALSE;
        bool CoOwned = false;

        ~Impl() noexcept
        {
            try
            {
                if (Volume)
                {
                    (void)Volume->SetMute(WasMuted, nullptr);
                    Volume.Reset();
                }
                if (CoOwned)
                {
                    CoUninitialize();
                }
            }
            catch (...)
            {
            }
        }
    };

    ScopedPhysicalSpeakerMute::ScopedPhysicalSpeakerMute(bool Enable) noexcept
    {
        if (!Enable)
        {
            return;
        }
        try
        {
            if (EvaluateHostMuteIsolation(true) != HostMuteIsolationStatus::ActiveVirtualEndpoint)
            {
                return;
            }
            auto State = std::make_unique<Impl>();
            const HRESULT CoHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            State->CoOwned = SUCCEEDED(CoHr);
            ComPtr<IMMDeviceEnumerator> Enumerator;
            if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                    IID_PPV_ARGS(Enumerator.GetAddressOf()))) || !Enumerator)
            {
                return;
            }
            ComPtr<IMMDevice> DefaultDev;
            if (FAILED(Enumerator->GetDefaultAudioEndpoint(eRender, eConsole, DefaultDev.GetAddressOf())) ||
                !DefaultDev)
            {
                return;
            }
            // 仅当默认播放端并非虚拟音频端时才静音，避免直接把采集端静音成无声。
            ComPtr<IPropertyStore> Props;
            std::string Friendly;
            if (SUCCEEDED(DefaultDev->OpenPropertyStore(STGM_READ, Props.GetAddressOf())) && Props)
            {
                PROPVARIANT Val;
                PropVariantInit(&Val);
                if (SUCCEEDED(Props->GetValue(PKEY_Device_FriendlyName, &Val)) &&
                    Val.vt == VT_LPWSTR && Val.pwszVal)
                {
                    Friendly = Utf8(Val.pwszVal);
                }
                PropVariantClear(&Val);
            }
            constexpr std::array<std::string_view, 7> Keywords{
                "cable input", "vb-audio", "virtual audio", "voicemeeter", "steam streaming",
                "gameviewer", "nevaudio"};
            if (std::ranges::any_of(Keywords,
                    [&](std::string_view Kw) { return ContainsNoCase(Friendly, Kw); }))
            {
                return;
            }
            ComPtr<IAudioEndpointVolume> Volume;
            if (FAILED(DefaultDev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                    reinterpret_cast<void**>(Volume.GetAddressOf()))) || !Volume)
            {
                return;
            }
            BOOL Prev = FALSE;
            if (FAILED(Volume->GetMute(&Prev)))
            {
                return;
            }
            if (SUCCEEDED(Volume->SetMute(TRUE, nullptr)))
            {
                State->WasMuted = Prev;
                State->Volume = std::move(Volume);
                State_ = std::move(State);
                Active_ = true;
            }
        }
        catch (...)
        {
            Active_ = false;
            State_.reset();
        }
    }

    ScopedPhysicalSpeakerMute::~ScopedPhysicalSpeakerMute() noexcept = default;

} // namespace lr::windows
