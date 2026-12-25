#include "WinThreadPolicy.hpp"

#ifdef _WIN32
#include <windows.h>
#include <timeapi.h>

namespace lr::media
{
    namespace
    {
        using SetMmThreadFn = HANDLE(WINAPI*)(LPCWSTR, LPDWORD);
        using RevertMmThreadFn = BOOL(WINAPI*)(HANDLE);

        struct AvrtApi
        {
            SetMmThreadFn SetCharacteristics = nullptr;
            RevertMmThreadFn Revert = nullptr;
        };

        auto LoadAvrt() noexcept -> const AvrtApi&
        {
            static const AvrtApi Api = []()
            {
                AvrtApi Out{};
                if (const auto Module = LoadLibraryW(L"avrt.dll"))
                {
                    Out.SetCharacteristics = reinterpret_cast<SetMmThreadFn>(
                        GetProcAddress(Module, "AvSetMmThreadCharacteristicsW"));
                    Out.Revert = reinterpret_cast<RevertMmThreadFn>(
                        GetProcAddress(Module, "AvRevertMmThreadCharacteristics"));
                }
                return Out;
            }();
            return Api;
        }

        auto AttachMmcss(const wchar_t* PrimaryTask, const wchar_t* FallbackTask) noexcept -> HANDLE
        {
            const auto& Api = LoadAvrt();
            if (!Api.SetCharacteristics)
                return nullptr;
            DWORD TaskIndex = 0;
            HANDLE Handle = PrimaryTask ? Api.SetCharacteristics(PrimaryTask, &TaskIndex) : nullptr;
            if (!Handle && FallbackTask)
            {
                TaskIndex = 0;
                Handle = Api.SetCharacteristics(FallbackTask, &TaskIndex);
            }
            return Handle;
        }
    } // namespace

    namespace detail
    {
        ScopedMmcssPriority::ScopedMmcssPriority(const wchar_t* PrimaryTask, const wchar_t* FallbackTask,
            bool HighResTimer, int PriorityLevel) noexcept
        {
            if (HighResTimer)
            {
                HighResTimer_ = (timeBeginPeriod(1) == TIMERR_NOERROR);
            }
            PreviousPriority_ = GetThreadPriority(GetCurrentThread());
            MmcssHandle_ = AttachMmcss(PrimaryTask, FallbackTask);
            // MMCSS 动态优先级不能随意传回 SetThreadPriority。只保存可恢复的 Win32 等级。
            const bool Restorable = (PreviousPriority_ >= THREAD_PRIORITY_LOWEST &&
                PreviousPriority_ <= THREAD_PRIORITY_HIGHEST) || PreviousPriority_ == THREAD_PRIORITY_IDLE ||
                PreviousPriority_ == THREAD_PRIORITY_TIME_CRITICAL;
            RestorePriority_ = Restorable && SetThreadPriority(GetCurrentThread(), PriorityLevel);
        }

        ScopedMmcssPriority::~ScopedMmcssPriority() noexcept
        {
            if (MmcssHandle_)
            {
                if (const auto& Api = LoadAvrt(); Api.Revert)
                {
                    Api.Revert(MmcssHandle_);
                }
                MmcssHandle_ = nullptr;
            }
            if (RestorePriority_)
                SetThreadPriority(GetCurrentThread(), PreviousPriority_);
            if (HighResTimer_)
            {
                timeEndPeriod(1);
                HighResTimer_ = false;
            }
        }

        auto DisableProcessPowerThrottling() noexcept -> void
        {
            constexpr ULONG FlagExecutionSpeed = 0x1u;
            constexpr ULONG FlagIgnoreTimerResolution = 0x4u;
            PROCESS_POWER_THROTTLING_STATE State{};
            State.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
            State.ControlMask = FlagExecutionSpeed | FlagIgnoreTimerResolution;
            State.StateMask = 0;
            (void)SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &State, sizeof(State));
        }
    } // namespace detail

    auto BoostGamingThreadPriority() noexcept -> bool
    {
        struct ThreadMmcssGuard
        {
            HANDLE Handle = nullptr;

            ~ThreadMmcssGuard()
            {
                if (Handle)
                {
                    if (const auto& Api = LoadAvrt(); Api.Revert)
                    {
                        Api.Revert(Handle);
                    }
                }
            }
        };

        thread_local ThreadMmcssGuard Guard;
        bool Ok = (Guard.Handle != nullptr);
        if (!Guard.Handle)
        {
            Guard.Handle = AttachMmcss(L"Games", L"Pro Audio");
            Ok = (Guard.Handle != nullptr);
        }
        return (SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST) != FALSE) || Ok;
    }

    ScopedHighResTimer::ScopedHighResTimer() noexcept
    {
        detail::DisableProcessPowerThrottling();
        Active_ = (timeBeginPeriod(1) == TIMERR_NOERROR);
    }

    ScopedHighResTimer::~ScopedHighResTimer() noexcept
    {
        if (Active_)
        {
            timeEndPeriod(1);
            Active_ = false;
        }
    }
} // namespace lr::media
#endif
