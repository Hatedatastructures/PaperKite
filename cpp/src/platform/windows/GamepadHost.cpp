#include <platform/windows/detail/GamepadHost.hpp>

#include <windows.h>
#include <cfgmgr32.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>

namespace lr::windows
{
    namespace
    {
        // ViGEmClient.dll 标准 C ABI 结构（无需静态链接或 SDK 头文件即可动态驱动真实 Xbox 360 虚拟手柄）
        constexpr std::uint32_t VigemErrorNone = 0x20000000u;

        // GUID_DEVINTERFACE_VIGEMBUS: {96E42B22-F5E9-42F8-B043-ED0F932F014F}
        constexpr GUID VigemBusInterfaceGuid{
            0x96e42b22, 0xf5e9, 0x42f8, {0xb0, 0x43, 0xed, 0x0f, 0x93, 0x2f, 0x01, 0x4f}};

        struct XusbReport
        {
            std::uint16_t Buttons = 0;
            std::uint8_t LeftTrigger = 0;
            std::uint8_t RightTrigger = 0;
            std::int16_t ThumbLX = 0;
            std::int16_t ThumbLY = 0;
            std::int16_t ThumbRX = 0;
            std::int16_t ThumbRY = 0;
        };

        using VigemX360NotificationFn = void(__stdcall*)(void*, void*, std::uint8_t, std::uint8_t,
            std::uint8_t, void*);
        using VigemAllocFn = void* (*)();
        using VigemFreeFn = void (*)(void*);
        using VigemConnectFn = std::uint32_t (*)(void*);
        using VigemDisconnectFn = void (*)(void*);
        using VigemTargetX360AllocFn = void* (*)();
        using VigemTargetFreeFn = void (*)(void*);
        using VigemTargetAddFn = std::uint32_t (*)(void*, void*);
        using VigemTargetRemoveFn = std::uint32_t (*)(void*, void*);
        using VigemTargetX360UpdateFn = std::uint32_t (*)(void*, void*, XusbReport);
        using VigemTargetX360RegisterNotifFn = std::uint32_t (*)(void*, void*, VigemX360NotificationFn,
            void*);
        using VigemTargetX360UnregisterNotifFn = void (*)(void*);

        struct SlotContext
        {
            GamepadHost* Host = nullptr;
            unsigned Index = 0;
        };
    } // namespace

    struct GamepadHost::ViGEmRuntime
    {
        HMODULE Dll = nullptr;
        void* Client = nullptr;
        std::array<void*, 4> Targets{};
        std::array<SlotContext, 4> Contexts{};
        VigemAllocFn Alloc = nullptr;
        VigemFreeFn Free = nullptr;
        VigemConnectFn Connect = nullptr;
        VigemDisconnectFn Disconnect = nullptr;
        VigemTargetX360AllocFn TargetAlloc = nullptr;
        VigemTargetFreeFn TargetFree = nullptr;
        VigemTargetAddFn TargetAdd = nullptr;
        VigemTargetRemoveFn TargetRemove = nullptr;
        VigemTargetX360UpdateFn TargetUpdate = nullptr;
        VigemTargetX360RegisterNotifFn TargetRegisterNotif = nullptr;
        VigemTargetX360UnregisterNotifFn TargetUnregisterNotif = nullptr;

        ~ViGEmRuntime()
        {
            for (auto*& Target : Targets)
            {
                if (Target)
                {
                    if (TargetUnregisterNotif)
                    {
                        TargetUnregisterNotif(Target);
                    }
                    if (Client && TargetRemove)
                    {
                        TargetRemove(Client, Target);
                    }
                    if (TargetFree)
                    {
                        TargetFree(Target);
                    }
                    Target = nullptr;
                }
            }
            if (Client)
            {
                if (Disconnect)
                {
                    Disconnect(Client);
                }
                if (Free)
                {
                    Free(Client);
                }
                Client = nullptr;
            }
            if (Dll)
            {
                FreeLibrary(Dll);
                Dll = nullptr;
            }
        }
    };

    auto GamepadHost::ProbeDriverPresent() noexcept
        -> bool
    {
        GUID Guid = VigemBusInterfaceGuid;
        ULONG ListSize = 0;
        const bool InterfacePresent =
            CM_Get_Device_Interface_List_SizeW(&ListSize, &Guid, nullptr,
                CM_GET_DEVICE_INTERFACE_LIST_PRESENT) == CR_SUCCESS &&
            ListSize > 1;
        if (!InterfacePresent)
        {
            return false;
        }
        HMODULE Module = LoadLibraryExW(L"ViGEmClient.dll", nullptr,
            LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!Module)
        {
            return false;
        }
        const bool HasSymbols = GetProcAddress(Module, "vigem_alloc") != nullptr &&
            GetProcAddress(Module, "vigem_connect") != nullptr;
        FreeLibrary(Module);
        return HasSymbols;
    }

    GamepadHost::GamepadHost()
    {
        // 动态加载 ViGEmClient.dll（若已安装 ViGEmBus 驱动则直接驱动原生 X360 虚拟手柄；未安装时静默降级）。
        HMODULE Module = LoadLibraryExW(L"ViGEmClient.dll", nullptr,
            LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!Module)
        {
            return;
        }
        auto Runtime = std::make_unique<ViGEmRuntime>();
        Runtime->Dll = Module;
        for (unsigned I = 0; I < 4; ++I)
        {
            Runtime->Contexts[I] = {this, I};
        }
        Runtime->Alloc = reinterpret_cast<VigemAllocFn>(GetProcAddress(Module, "vigem_alloc"));
        Runtime->Free = reinterpret_cast<VigemFreeFn>(GetProcAddress(Module, "vigem_free"));
        Runtime->Connect = reinterpret_cast<VigemConnectFn>(GetProcAddress(Module, "vigem_connect"));
        Runtime->Disconnect = reinterpret_cast<VigemDisconnectFn>(GetProcAddress(Module, "vigem_disconnect"));
        Runtime->TargetAlloc =
            reinterpret_cast<VigemTargetX360AllocFn>(GetProcAddress(Module, "vigem_target_x360_alloc"));
        Runtime->TargetFree = reinterpret_cast<VigemTargetFreeFn>(GetProcAddress(Module, "vigem_target_free"));
        Runtime->TargetAdd = reinterpret_cast<VigemTargetAddFn>(GetProcAddress(Module, "vigem_target_add"));
        Runtime->TargetRemove = reinterpret_cast<VigemTargetRemoveFn>(GetProcAddress(Module, "vigem_target_remove"));
        Runtime->TargetUpdate =
            reinterpret_cast<VigemTargetX360UpdateFn>(GetProcAddress(Module, "vigem_target_x360_update"));
        Runtime->TargetRegisterNotif = reinterpret_cast<VigemTargetX360RegisterNotifFn>(
            GetProcAddress(Module, "vigem_target_x360_register_notification"));
        Runtime->TargetUnregisterNotif = reinterpret_cast<VigemTargetX360UnregisterNotifFn>(
            GetProcAddress(Module, "vigem_target_x360_unregister_notification"));
        if (Runtime->Alloc && Runtime->Free && Runtime->Connect && Runtime->Disconnect &&
            Runtime->TargetAlloc && Runtime->TargetFree && Runtime->TargetAdd && Runtime->TargetRemove &&
            Runtime->TargetUpdate)
        {
            Runtime->Client = Runtime->Alloc();
            if (Runtime->Client && Runtime->Connect(Runtime->Client) == VigemErrorNone)
            {
                DriverPresent_ = true;
                ViGEm_ = std::move(Runtime);
            }
        }
    }

    GamepadHost::~GamepadHost()
    {
        ReleaseAll();
        std::scoped_lock Lock(Mutex_);
        ViGEm_.reset();
    }

    auto GamepadHost::ApplyStickDeadzoneLocked(std::int16_t Raw) const noexcept
        -> std::int16_t
    {
        const std::int32_t Value = Raw;
        const std::int32_t Abs = Value < 0 ? -Value : Value;
        if (Abs <= static_cast<std::int32_t>(Deadzone_))
        {
            return 0;
        }
        const std::int32_t MaxRange = 32767;
        const std::int32_t Span = MaxRange - static_cast<std::int32_t>(Deadzone_);
        if (Span <= 0)
        {
            return Raw;
        }
        const std::int32_t Scaled = ((Abs - static_cast<std::int32_t>(Deadzone_)) * MaxRange) / Span;
        const std::int32_t Clamped = std::min(Scaled, MaxRange);
        return static_cast<std::int16_t>(Value < 0 ? -Clamped : Clamped);
    }

    void GamepadHost::EnsureViGEmTargetLocked(unsigned Index)
    {
        if (!ViGEm_ || !ViGEm_->Client || Index >= ViGEm_->Targets.size() || ViGEm_->Targets[Index])
        {
            return;
        }
        void* Target = ViGEm_->TargetAlloc();
        if (!Target)
        {
            return;
        }
        if (ViGEm_->TargetAdd(ViGEm_->Client, Target) == VigemErrorNone)
        {
            ViGEm_->Targets[Index] = Target;
            if (ViGEm_->TargetRegisterNotif)
            {
                (void)ViGEm_->TargetRegisterNotif(
                    ViGEm_->Client, Target,
                    +[](void*, void*, std::uint8_t LargeMotor, std::uint8_t SmallMotor,
                        std::uint8_t LedNumber, void* UserData)
                    {
                        auto* Ctx = static_cast<SlotContext*>(UserData);
                        if (!Ctx || !Ctx->Host || Ctx->Index >= 4)
                        {
                            return;
                        }
                        RumbleCallback Callback;
                        {
                            std::scoped_lock Guard(Ctx->Host->Mutex_);
                            Ctx->Host->Slots_[Ctx->Index].LargeMotor = LargeMotor;
                            Ctx->Host->Slots_[Ctx->Index].SmallMotor = SmallMotor;
                            Callback = Ctx->Host->OnRumble_;
                        }
                        if (Callback)
                        {
                            try
                            {
                                Callback({Ctx->Index, LargeMotor, SmallMotor, LedNumber});
                            }
                            catch (...)
                            {
                            }
                        }
                    },
                    &ViGEm_->Contexts[Index]);
            }
        }
        else
        {
            ViGEm_->TargetFree(Target);
        }
    }

    void GamepadHost::SubmitViGEmLocked(unsigned Index)
    {
        if (!ViGEm_ || !ViGEm_->Client || Index >= ViGEm_->Targets.size() || !ViGEm_->Targets[Index])
        {
            return;
        }
        const auto& S = Slots_[Index];
        XusbReport Report{};
        Report.Buttons = S.Buttons;
        Report.LeftTrigger = S.LeftTrigger;
        Report.RightTrigger = S.RightTrigger;
        Report.ThumbLX = S.LeftStickX;
        Report.ThumbLY = S.LeftStickY;
        Report.ThumbRX = S.RightStickX;
        Report.ThumbRY = S.RightStickY;
        ViGEm_->TargetUpdate(ViGEm_->Client, ViGEm_->Targets[Index], Report);
    }

    void GamepadHost::UnplugAllLocked()
    {
        if (!ViGEm_ || !ViGEm_->Client)
        {
            return;
        }
        for (std::size_t I = 0; I < ViGEm_->Targets.size(); ++I)
        {
            if (void*& T = ViGEm_->Targets[I]; T)
            {
                if (ViGEm_->TargetUnregisterNotif)
                {
                    ViGEm_->TargetUnregisterNotif(T);
                }
                XusbReport Zero{};
                ViGEm_->TargetUpdate(ViGEm_->Client, T, Zero);
                ViGEm_->TargetRemove(ViGEm_->Client, T);
                ViGEm_->TargetFree(T);
                T = nullptr;
            }
        }
    }

    auto GamepadHost::Apply(Input Event)
        -> void
    {
        if (Event.Kind != InputKind::Gamepad)
        {
            return;
        }
        const unsigned SlotIndex = (Event.A >> 8) & 0xFFu;
        const unsigned Channel = Event.A & 0xFFu;
        if (SlotIndex >= Slots_.size())
        {
            return;
        }
        std::scoped_lock Lock(Mutex_);
        auto& Target = Slots_[SlotIndex];
        Target.Connected = true;
        switch (Channel)
        {
        case 0:
            Target.Buttons = Event.B;
            break;
        case 1:
            Target.LeftStickX = ApplyStickDeadzoneLocked(static_cast<std::int16_t>(Event.B));
            break;
        case 2:
            Target.LeftStickY = ApplyStickDeadzoneLocked(static_cast<std::int16_t>(Event.B));
            break;
        case 3:
            Target.RightStickX = ApplyStickDeadzoneLocked(static_cast<std::int16_t>(Event.B));
            break;
        case 4:
            Target.RightStickY = ApplyStickDeadzoneLocked(static_cast<std::int16_t>(Event.B));
            break;
        case 5:
            Target.LeftTrigger = static_cast<std::uint8_t>(std::min<unsigned>(Event.B, 255u));
            break;
        case 6:
            Target.RightTrigger = static_cast<std::uint8_t>(std::min<unsigned>(Event.B, 255u));
            break;
        default:
            break;
        }
        EnsureViGEmTargetLocked(SlotIndex);
        SubmitViGEmLocked(SlotIndex);
    }

    auto GamepadHost::ReleaseAll()
        -> void
    {
        RumbleCallback Callback;
        std::array<bool, 4> HadRumble{};
        {
            std::scoped_lock Lock(Mutex_);
            for (std::size_t I = 0; I < Slots_.size(); ++I)
            {
                HadRumble[I] = Slots_[I].LargeMotor != 0 || Slots_[I].SmallMotor != 0;
                Slots_[I] = GamepadState{};
            }
            UnplugAllLocked();
            Callback = OnRumble_;
        }
        if (Callback)
        {
            for (unsigned I = 0; I < 4; ++I)
            {
                if (HadRumble[I])
                {
                    try
                    {
                        Callback({I, 0, 0, 0});
                    }
                    catch (...)
                    {
                    }
                }
            }
        }
    }

    auto GamepadHost::Slot(unsigned Index) const
        -> GamepadState
    {
        if (Index >= Slots_.size())
        {
            return {};
        }
        std::scoped_lock Lock(Mutex_);
        return Slots_[Index];
    }

    auto GamepadHost::DriverPresent() const noexcept
        -> bool
    {
        return DriverPresent_;
    }

    auto GamepadHost::ConnectedMask() const noexcept
        -> std::uint8_t
    {
        std::scoped_lock Lock(Mutex_);
        std::uint8_t Mask = 0;
        for (std::size_t I = 0; I < Slots_.size(); ++I)
        {
            if (Slots_[I].Connected)
            {
                Mask |= static_cast<std::uint8_t>(1u << I);
            }
        }
        return Mask;
    }

    auto GamepadHost::SetDeadzone(std::uint16_t Threshold) noexcept
        -> void
    {
        std::scoped_lock Lock(Mutex_);
        Deadzone_ = std::min<std::uint16_t>(Threshold, 16000u);
    }

    auto GamepadHost::Deadzone() const noexcept
        -> std::uint16_t
    {
        std::scoped_lock Lock(Mutex_);
        return Deadzone_;
    }

    auto GamepadHost::SetRumbleCallback(RumbleCallback Callback)
        -> void
    {
        std::scoped_lock Lock(Mutex_);
        OnRumble_ = std::move(Callback);
    }

} // namespace lr::windows
