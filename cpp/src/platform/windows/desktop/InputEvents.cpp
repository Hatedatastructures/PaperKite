#include <platform/windows/detail/desktop/SessionState.hpp>

#include <windows.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <ranges>
#include <vector>

namespace lr::windows
{
    namespace
    {
        thread_local HHOOK ThreadKeyboardHook = nullptr;
        thread_local std::vector<void*> ThreadHookSessions;

        [[nodiscard]] auto ResolveHookScanAndExtended(const KBDLLHOOKSTRUCT& Kbd) noexcept
            -> std::pair<std::uint16_t, bool>
        {
            const DWORD Vk = Kbd.vkCode;
            if (Vk == VK_LWIN)
            {
                return {0x5Bu, true};
            }
            if (Vk == VK_RWIN)
            {
                return {0x5Cu, true};
            }
            if (Vk == VK_SNAPSHOT)
            {
                return {0x37u, true};
            }
            std::uint16_t Scan = static_cast<std::uint16_t>(Kbd.scanCode & 0x7Fu);
            const bool Extended = (Kbd.flags & LLKHF_EXTENDED) != 0;
            if (Scan == 0)
            {
                Scan = static_cast<std::uint16_t>(MapVirtualKeyW(Vk, MAPVK_VK_TO_VSC) & 0x7Fu);
            }
            return {Scan, Extended};
        }
    } // namespace

    auto SessionWindow::State::IgnoreMouseMessage() -> bool
    {
        INPUT_MESSAGE_SOURCE Source{};
        const bool FromTouch = GetCurrentInputMessageSource(&Source) && Source.deviceType == IMDT_TOUCH;
        return detail::IgnoreMouse(FromTouch, FromTouch ? 0u : static_cast<DWORD>(GetMessageExtraInfo()),
            Touch, [this] { Release(); });
    }

    auto SessionWindow::State::Position(int X, int Y, bool ClampToVideo) const
        -> std::optional<Input>
    {
        RECT Area{};
        GetClientRect(Surface, &Area);
        const auto [ActiveW, ActiveH] = ActiveVideoSize();
        const auto Viewport = ActiveVideoViewport(Area, ActiveW, ActiveH);
        const auto Point = ClampToVideo ? Viewport.MapClamped(X, Y) : Viewport.Map(X, Y);
        if (Point)
        {
            return Input{InputKind::Move, (*Point)[0], (*Point)[1]};
        }
        return {};
    }

    auto SessionWindow::State::HandleWheel(UINT Message, WPARAM WParam, LPARAM LParam)
        -> bool
    {
        if (!VideoInputAllowed())
        {
            return false;
        }
        if (IgnoreMouseMessage())
        {
            return true;
        }
        POINT Point{GET_X_LPARAM(LParam), GET_Y_LPARAM(LParam)};
        if (!ScreenToClient(Surface, &Point))
        {
            return false;
        }
        const auto Move = Position(Point.x, Point.y);
        if (!Move)
        {
            return false;
        }
        SetPointerMode(false);
        Moves.Pending = Move;
        SendOrdered({InputKind::Wheel, static_cast<std::uint16_t>(GET_WHEEL_DELTA_WPARAM(WParam)),
            static_cast<std::uint16_t>(Message == WM_MOUSEHWHEEL)});
        return true;
    }

    auto SessionWindow::State::HandleTouch(UINT Message, WPARAM Param)
        -> bool
    {
        const auto Id = GET_POINTERID_WPARAM(Param);
        const bool TrackedGesture = Touch.Contains(Id);
        auto FindNativeSlot = [&](UINT32 Pid) -> std::optional<std::size_t>
        {
            for (std::size_t I = 0; I < NativeTouchSlots.size(); ++I)
            {
                if (NativeTouchSlots[I] && *NativeTouchSlots[I] == Pid)
                {
                    return I;
                }
            }
            return std::nullopt;
        };
        const auto ExistingSlot = FindNativeSlot(Id);
        const bool Tracked = TrackedGesture || ExistingSlot.has_value();

        POINTER_INFO Info{};
        if (!GetPointerInfo(Id, &Info))
        {
            if (Tracked && (Message == WM_POINTERUP || !IS_POINTER_INCONTACT_WPARAM(Param)))
            {
                ReleaseTouchOnly(Id);
            }
            return Tracked;
        }
        if (Info.pointerType != PT_TOUCH && Info.pointerType != PT_PEN)
        {
            return false;
        }
        if (Info.pointerFlags & POINTER_FLAG_CANCELED)
        {
            if (Tracked)
            {
                ReleaseTouchOnly(Id);
            }
            else if (Info.pointerType == PT_PEN && NativePenActive)
            {
                NativePenActive = false;
                if (VideoInputAllowed())
                {
                    Emit({InputKind::Pen, static_cast<std::uint16_t>(3u << 12), 0u});
                }
            }
            return true;
        }
        const bool Down = Message == WM_POINTERDOWN;
        if (Down && PanelOpen)
        {
            DismissPanel();
            return true;
        }
        if (Down && CanControl())
        {
            FocusLocal(Surface);
        }
        if (!VideoInputAllowed())
        {
            if (Tracked)
            {
                ReleaseTouchOnly(Id);
            }
            return true;
        }
        auto Point = Info.ptPixelLocation;
        RECT Bounds{};
        if (!ScreenToClient(Surface, &Point) || !GetClientRect(Surface, &Bounds))
        {
            if (Tracked)
            {
                ReleaseTouchOnly(Id);
            }
            return true;
        }
        const auto [ActiveW, ActiveH] = ActiveVideoSize();
        const auto Viewport = ActiveVideoViewport(Bounds, ActiveW, ActiveH);

        // 原生手写笔/数位板（PT_PEN）透传压感与倾角，与键盘快捷键和实体鼠标完全并行互不干扰。
        if (Info.pointerType == PT_PEN)
        {
            const auto Mapped = Viewport.MapClamped(static_cast<int>(Point.x), static_cast<int>(Point.y));
            if (!Mapped)
            {
                return true;
            }
            const std::uint16_t X12 = static_cast<std::uint16_t>((std::uint32_t{(*Mapped)[0]} * 4095u + 32767u) / 65535u);
            const std::uint16_t Y12 = static_cast<std::uint16_t>((std::uint32_t{(*Mapped)[1]} * 4095u + 32767u) / 65535u);
            const bool InContact = (Info.pointerFlags & POINTER_FLAG_INCONTACT) != 0;
            unsigned Phase = 4u; // Hover
            if (Down)
            {
                Phase = 1u;
                NativePenActive = true;
            }
            else if (Message == WM_POINTERUP)
            {
                Phase = 3u;
                NativePenActive = false;
            }
            else if (InContact)
            {
                Phase = NativePenActive ? 2u : 1u;
                NativePenActive = true;
            }
            else if (NativePenActive)
            {
                Phase = 3u;
                NativePenActive = false;
            }
            unsigned PenFlags = 0u;
            POINTER_PEN_INFO PenInfo{};
            if (GetPointerPenInfo(Id, &PenInfo))
            {
                if (PenInfo.penFlags & PEN_FLAG_BARREL) PenFlags |= 1u;
                if (PenInfo.penFlags & (PEN_FLAG_ERASER | PEN_FLAG_INVERTED)) PenFlags |= 2u;
                const std::uint16_t Pressure = (PenInfo.penMask & PEN_MASK_PRESSURE)
                    ? static_cast<std::uint16_t>(std::min<UINT32>(PenInfo.pressure, 1024u))
                    : static_cast<std::uint16_t>(InContact ? 512u : 0u);
                const int TiltX = (PenInfo.penMask & PEN_MASK_TILT_X) ? std::clamp(PenInfo.tiltX, -90, 90) : 0;
                const int TiltY = (PenInfo.penMask & PEN_MASK_TILT_Y) ? std::clamp(PenInfo.tiltY, -90, 90) : 0;
                const std::uint16_t TiltPacked = static_cast<std::uint16_t>(
                    (static_cast<unsigned>(TiltX + 90) << 8) | static_cast<unsigned>(TiltY + 90));
                Emit({InputKind::PenPressure, Pressure, TiltPacked});
            }
            Emit({InputKind::Pen, static_cast<std::uint16_t>((Phase << 12) | X12),
                static_cast<std::uint16_t>((PenFlags << 12) | Y12)});
            return true;
        }

        if (Down && !Touch.Active() && !HasActiveNativeTouch() && Fullscreen && !DockVisible &&
            Point.y >= 0 && Point.y < Scaled(8) && std::abs(Point.x - Bounds.right / 2) < Scaled(86))
        {
            ShowPanel(detail::PanelPage::Menu);
            return true;
        }

        // 直接触控模式下优先透传 Windows 原生 10 点触控（InputKind::Touch）：
        // 真正实现触控缩放/滑动与实体鼠标/键盘同时并行，互不抢占左键与光标！
        if (!Trackpad)
        {
            const auto Mapped = Down ? Viewport.Map(static_cast<int>(Point.x), static_cast<int>(Point.y))
                                     : Viewport.MapClamped(static_cast<int>(Point.x), static_cast<int>(Point.y));
            if (!Mapped)
            {
                if (ExistingSlot && Message == WM_POINTERUP)
                {
                    ReleaseTouchOnly(Id);
                }
                return true;
            }
            std::optional<std::size_t> Slot = ExistingSlot;
            if (Down && !Slot)
            {
                for (std::size_t I = 0; I < NativeTouchSlots.size(); ++I)
                {
                    if (!NativeTouchSlots[I])
                    {
                        NativeTouchSlots[I] = Id;
                        Slot = I;
                        break;
                    }
                }
            }
            if (!Slot)
            {
                return true;
            }
            const unsigned Phase = Down ? 1u : (Message == WM_POINTERUP ? 3u : 2u);
            if (Phase == 3u)
            {
                NativeTouchSlots[*Slot].reset();
            }
            const std::uint16_t X12 = static_cast<std::uint16_t>((std::uint32_t{(*Mapped)[0]} * 4095u + 32767u) / 65535u);
            const std::uint16_t Y12 = static_cast<std::uint16_t>((std::uint32_t{(*Mapped)[1]} * 4095u + 32767u) / 65535u);
            Emit({InputKind::Touch, static_cast<std::uint16_t>((Phase << 12) | X12),
                static_cast<std::uint16_t>((static_cast<unsigned>(*Slot) << 12) | Y12)});
            return true;
        }

        // 触控板模式沿用相对指针与双指滚轮手势。
        if (Down && Captured.any())
        {
            return true;
        }
        const auto Phase = Down       ? TouchPhase::Down
            : Message == WM_POINTERUP ? TouchPhase::Up
                                      : TouchPhase::Move;
        if (Down && Viewport.Map(Point.x, Point.y))
        {
            SetPointerMode(true);
        }
        const auto Dpi = GetDpiForWindow(Window);
        const auto Samples = Touch.Update(
            {Id, Phase, static_cast<int>(Point.x), static_cast<int>(Point.y), Clock::now()}, Viewport,
            Dpi ? Dpi : 96, Trackpad && RelativePointer);
        const auto Epoch = InputEpoch;
        for (const auto& Event : Samples.Items())
        {
            if (Epoch != InputEpoch || !SurfaceFocused())
            {
                break;
            }
            SendOrdered(Event);
        }
        return true;
    }

    auto SessionWindow::State::Shortcut(UINT Message, WPARAM Key, LPARAM Flags)
        -> bool
    {
        const bool Down = Message == WM_KEYDOWN || Message == WM_SYSKEYDOWN;
        if (!Down && Message != WM_KEYUP && Message != WM_SYSKEYUP)
        {
            return false;
        }
        if (Key >= LocalKeys.size())
        {
            return false;
        }
        if (!Down)
        {
            if (!LocalKeys.test(Key))
            {
                return false;
            }
            LocalKeys.reset(Key);
            return true;
        }
        if (LocalKeys.test(Key))
        {
            return true;
        }
        const bool OpenPanel = Preferences.PanelWithF8
            ? Key == VK_F8
            : Key == VK_HOME && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) < 0;
        const bool ClosePanel = PanelOpen && Key == (Preferences.CloseWithF9 ? VK_F9 : VK_ESCAPE);
        const bool ExitFullscreen = Fullscreen && Key == (Preferences.ExitWithF10 ? VK_F10 : VK_ESCAPE);
        const bool CtrlAlt = GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) < 0;
        if (CtrlAlt && Key == VK_END && !(Flags & (1L << 30)) && Callbacks.SendSas && Callbacks.SendSas())
        {
            LocalKeys.set(Key);
            return true;
        }
        const bool ScreenKey = CtrlAlt && Displays.size() > 1 && (Key == VK_LEFT || Key == VK_RIGHT);
        const bool FullscreenKey = Key == VK_F11 || (CtrlAlt && Key == 'F');
        if (!FullscreenKey && !ScreenKey && !OpenPanel && !ClosePanel && !ExitFullscreen)
        {
            return false;
        }
        if (Flags & (1L << 30))
        {
            return true;
        }
        LocalKeys.set(Key);
        if (ScreenKey)
        {
            StepDisplay(Key == VK_LEFT ? -1 : 1);
        }
        else if (ClosePanel)
        {
            DismissPanel();
        }
        else if (FullscreenKey || ExitFullscreen)
        {
            ToggleFullscreen();
        }
        else if (PanelOpen)
        {
            DismissPanel();
        }
        else
        {
            ShowPanel(detail::PanelPage::Menu);
        }
        return true;
    }

    auto SessionWindow::State::HandleScreenMouseMove(WPARAM WParam, LPARAM LParam)
        -> void
    {
        if (IgnoreMouseMessage() || RevealAtTop(WParam, LParam))
        {
            return;
        }
        if (!VideoInputAllowed())
        {
            return;
        }
        SetPointerMode(false);
        if (auto Point = Position(GET_X_LPARAM(LParam), GET_Y_LPARAM(LParam), Captured.any()))
        {
            if (Moves.Queue(*Point, Clock::now(),
                    [this] { return PostMessageW(Window, detail::FlushMouseMessage, InputEpoch, 0) != 0; }))
            {
                FlushMove();
            }
        }
    }

    auto SessionWindow::State::HandleScreenMouseButton(HWND Hwnd, UINT Message, WPARAM WParam, LPARAM LParam)
        -> LRESULT
    {
        if (IgnoreMouseMessage())
        {
            return 0;
        }
        const bool Down = Message != WM_LBUTTONUP && Message != WM_RBUTTONUP &&
            Message != WM_MBUTTONUP && Message != WM_XBUTTONUP;
        const bool Extra =
            Message == WM_XBUTTONDOWN || Message == WM_XBUTTONDBLCLK || Message == WM_XBUTTONUP;
        unsigned Button = 1;
        if (Message == WM_RBUTTONDOWN || Message == WM_RBUTTONDBLCLK || Message == WM_RBUTTONUP)
        {
            Button = 2;
        }
        if (Message == WM_MBUTTONDOWN || Message == WM_MBUTTONDBLCLK || Message == WM_MBUTTONUP)
        {
            Button = 3;
        }
        if (Extra)
        {
            Button = GET_XBUTTON_WPARAM(WParam) == XBUTTON1 ? 4 : 5;
        }
        if (Down && PanelOpen)
        {
            DismissPanel();
        }
        if (VideoInputAllowed())
        {
            SetPointerMode(false);
            const auto Point = Position(GET_X_LPARAM(LParam), GET_Y_LPARAM(LParam),
                !Down && Captured.test(Button));
            if (Down && Point && !Captured.test(Button))
            {
                SetFocus(Hwnd);
                if (!VideoInputAllowed())
                {
                    return 0;
                }
                if (GetCapture() != Hwnd)
                {
                    SetCapture(Hwnd);
                }
                if (GetCapture() != Hwnd || !VideoInputAllowed())
                {
                    return 0;
                }
                Moves.Pending = Point;
                Captured.set(Button);
                SendOrdered({InputKind::Button, static_cast<std::uint16_t>(Button), 1});
            }
            else if (!Down && Captured.test(Button))
            {
                if (Point)
                {
                    Moves.Pending = Point;
                }
                Captured.reset(Button);
                SendOrdered({InputKind::Button, static_cast<std::uint16_t>(Button), 0});
                if (Captured.none() && GetCapture() == Hwnd)
                {
                    ReleaseCapture();
                }
            }
        }
        return Extra ? TRUE : 0;
    }

    auto SessionWindow::State::HandleScreenKey(UINT Message, WPARAM WParam, LPARAM LParam)
        -> void
    {
        const bool Down = Message == WM_KEYDOWN || Message == WM_SYSKEYDOWN;
        if (Shortcut(Message, WParam, LParam))
        {
            return;
        }
        if (!SurfaceFocused())
        {
            return;
        }
        const auto Scan = static_cast<std::uint16_t>((LParam >> 16) & 0x7f);
        const bool Extended = (LParam & (1L << 24)) != 0;
        const auto Index = Scan + (Extended ? 128 : 0);
        if (Scan && (PressedKeys.test(Index) || (Down && !(LParam & (1L << 30)))))
        {
            const bool First = Down && !PressedKeys.test(Index);
            PressedKeys.set(Index, Down);
            const Input Event{InputKind::Key, Scan,
                static_cast<std::uint16_t>((Down ? 1 : 0) | (Extended ? 2 : 0))};
            if (!PasteKeys.empty())
            {
                if (PasteKeys.size() >= 64)
                {
                    Release();
                    return;
                }
                PasteKeys.push_back(Event);
                return;
            }

            // 只使用当前画面收到的修饰键，避免把 AltGr 或本机的组合键识别为剪贴板操作；
            // 同时对 Win+V 施加前置剪贴板同步屏障，确保远端打开 Win+V 历史时最新主控剪贴板已就位！
            const bool Ctrl = PressedKeys.test(0x1D) || PressedKeys.test(0x9D);
            const bool Shift = PressedKeys.test(0x2A) || PressedKeys.test(0x36);
            const bool Alt = PressedKeys.test(0x38) || PressedKeys.test(0xB8);
            const bool Win = PressedKeys.test(0xDB) || PressedKeys.test(0xDC);
            const bool ClipBase = First && ClipboardReady && ClipboardSync && Callbacks.ClipboardShortcut && !Alt;
            const bool Clip = ClipBase && !Win;
            const bool Paste = (Clip && ((Ctrl && WParam == 'V') || (!Ctrl && Shift && WParam == VK_INSERT))) ||
                (ClipBase && Win && !Ctrl && WParam == 'V');
            if (Paste)
            {
                PasteKeys.push_back(Event);
                Callbacks.ClipboardShortcut([Weak = weak_from_this(), Epoch = InputEpoch](bool Ok)
                {
                    if (const auto Self = Weak.lock())
                    {
                        (void)Self->PostUiTask([Weak, Epoch, Ok]
                        {
                            const auto Active = Weak.lock();
                            if (!Active || Active->InputEpoch != Epoch || Active->PasteKeys.empty())
                            {
                                return;
                            }
                            if (!Ok || !Active->SurfaceFocused())
                            {
                                Active->Release();
                                return;
                            }
                            std::vector<Input> Keys;
                            Keys.swap(Active->PasteKeys);
                            for (const auto& Key : Keys)
                            {
                                if (Active->InputEpoch != Epoch || !Active->SurfaceFocused())
                                {
                                    break;
                                }
                                Active->SendOrdered(Key);
                            }
                        });
                    }
                });
                return;
            }
            SendOrdered(Event);
            if (Clip && Ctrl && (WParam == 'C' || WParam == 'X' || WParam == VK_INSERT))
            {
                Callbacks.ClipboardShortcut({});
            }
        }
    }

    auto SessionWindow::State::HandleControlKeyDown(HWND Target, WPARAM WParam)
        -> bool
    {
        if (PanelOpen)
        {
            const auto Id = static_cast<unsigned>(GetDlgCtrlID(Target));
            if (WParam == VK_RIGHT && detail::MenuPage(Id) != detail::PanelPage::Menu &&
                IsWindowEnabled(Target))
            {
                ShowPanel(detail::MenuPage(Id));
                return true;
            }
            if (WParam == VK_RIGHT && detail::LeafMenuPage(Id) != detail::PanelPage::Menu && IsWindowEnabled(Target))
            {
                ShowLeafPanel(detail::LeafMenuPage(Id));
                for (const auto Child : Focusables())
                {
                    if (GetParent(Child) == LeafPanel)
                    {
                        FocusLocal(Child);
                        break;
                    }
                }
                return true;
            }
            if (WParam == VK_LEFT && Page != detail::PanelPage::Menu && Id != detail::BitrateSliderId &&
                Id != detail::ReportId)
            {
                if (LeafPage != detail::PanelPage::Menu)
                {
                    const auto Trigger = detail::LeafAction(LeafPage);
                    ShowLeafPanel(detail::PanelPage::Menu);
                    FocusLocal(Control(Trigger));
                    return true;
                }
                const auto ParentId = detail::MenuAction(Page);
                ShowPanel(detail::PanelPage::Menu);
                FocusLocal(Control(ParentId));
                return true;
            }
            if (Id == detail::ModeListId && WParam == VK_RETURN)
            {
                ChooseScreenMode();
                return true;
            }
            if (Id == detail::DisplayListId && WParam == VK_RETURN)
            {
                Command(detail::DisplayApplyId);
                return true;
            }
        }
        if (WParam == VK_TAB && Target != Surface)
        {
            auto Order = Focusables();
            auto Found = std::ranges::find(Order, Target);
            if (Found != Order.end())
            {
                if (GetKeyState(VK_SHIFT) < 0)
                {
                    SetFocus(Found == Order.begin() ? Order.back() : *std::prev(Found));
                }
                else
                {
                    SetFocus(std::next(Found) == Order.end() ? Order.front() : *std::next(Found));
                }
            }
            return true;
        }
        if (WParam == VK_ESCAPE && PanelOpen)
        {
            DismissPanel();
            return true;
        }
        if (WParam == VK_RETURN && (GetWindowLongPtrW(Target, GWL_STYLE) & BS_TYPEMASK) == BS_OWNERDRAW &&
            IsWindowEnabled(Target))
        {
            SendMessageW(Target, BM_CLICK, 0, 0);
            return true;
        }
        return false;
    }

    auto SessionWindow::State::InstallKeyboardHook()
        -> void
    {
        if (std::ranges::find(ThreadHookSessions, this) == ThreadHookSessions.end())
        {
            ThreadHookSessions.push_back(this);
        }
        if (!ThreadKeyboardHook)
        {
            ThreadKeyboardHook = SetWindowsHookExW(
                WH_KEYBOARD_LL, LowLevelKeyboardProc, GetModuleHandleW(nullptr), 0);
        }
    }

    auto SessionWindow::State::RemoveKeyboardHook()
        -> void
    {
        std::erase(ThreadHookSessions, this);
        SwallowedHookKeys.reset();
        if (ThreadHookSessions.empty() && ThreadKeyboardHook)
        {
            UnhookWindowsHookEx(ThreadKeyboardHook);
            ThreadKeyboardHook = nullptr;
        }
    }

    LRESULT CALLBACK SessionWindow::State::LowLevelKeyboardProc(int Code, WPARAM WParam, LPARAM LParam)
    {
        if (Code != HC_ACTION || !LParam)
        {
            return CallNextHookEx(nullptr, Code, WParam, LParam);
        }
        const auto& Kbd = *reinterpret_cast<const KBDLLHOOKSTRUCT*>(LParam);
        if ((Kbd.flags & LLKHF_INJECTED) != 0)
        {
            return CallNextHookEx(nullptr, Code, WParam, LParam);
        }
        const bool Down = WParam == WM_KEYDOWN || WParam == WM_SYSKEYDOWN;
        const bool Up = WParam == WM_KEYUP || WParam == WM_SYSKEYUP;
        if (!Down && !Up)
        {
            return CallNextHookEx(nullptr, Code, WParam, LParam);
        }
        const DWORD Vk = Kbd.vkCode;
        if (Vk >= 256)
        {
            return CallNextHookEx(nullptr, Code, WParam, LParam);
        }

        const HWND Foreground = GetForegroundWindow();
        State* Active = nullptr;
        for (void* RawCandidate : ThreadHookSessions)
        {
            auto* Candidate = static_cast<State*>(RawCandidate);
            if (Candidate && Candidate->Window && Candidate->Window == Foreground &&
                Candidate->SurfaceFocused())
            {
                Active = Candidate;
                break;
            }
        }

        if (Up)
        {
            for (void* RawSession : ThreadHookSessions)
            {
                auto* Session = static_cast<State*>(RawSession);
                if (!Session || !Session->SwallowedHookKeys.test(Vk))
                {
                    continue;
                }
                const auto Lifetime = Session->shared_from_this();
                Session->SwallowedHookKeys.reset(Vk);
                if (Session == Active)
                {
                    const auto [Scan, Extended] = ResolveHookScanAndExtended(Kbd);
                    if (Scan != 0)
                    {
                        const auto Index = Scan + (Extended ? 128 : 0);
                        Session->PressedKeys.reset(Index);
                        Session->SendOrdered({InputKind::Key, Scan,
                            static_cast<std::uint16_t>(Extended ? 2 : 0)});
                    }
                }
                return 1;
            }
            return CallNextHookEx(nullptr, Code, WParam, LParam);
        }

        if (!Active)
        {
            return CallNextHookEx(nullptr, Code, WParam, LParam);
        }

        const bool CtrlDown = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
        const bool AltDown =
            ((Kbd.flags & LLKHF_ALTDOWN) != 0) || ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0);

        // 本地远控控制快捷键始终交由本机 SessionWindow 处理，绝不拦截。
        if (Vk == VK_F11 ||
            (CtrlDown && AltDown &&
                (Vk == VK_HOME || Vk == VK_END || Vk == 'M' || Vk == 'F' || Vk == VK_LEFT ||
                    Vk == VK_RIGHT || Vk == VK_DELETE)))
        {
            return CallNextHookEx(nullptr, Code, WParam, LParam);
        }

        // 拦截本机会被 Windows Shell 抢走的系统快捷键，原样透传到远端被控电脑。
        const bool IsWinKey = (Vk == VK_LWIN || Vk == VK_RWIN);
        const bool IsAltSystem =
            AltDown && (Vk == VK_TAB || Vk == VK_ESCAPE || Vk == VK_SPACE || Vk == VK_F4);
        const bool IsCtrlSystem = CtrlDown && Vk == VK_ESCAPE;
        const bool IsPrintScreen = (Vk == VK_SNAPSHOT);
        if (!IsWinKey && !IsAltSystem && !IsCtrlSystem && !IsPrintScreen)
        {
            return CallNextHookEx(nullptr, Code, WParam, LParam);
        }

        const auto Lifetime = Active->shared_from_this();
        const auto [Scan, Extended] = ResolveHookScanAndExtended(Kbd);
        const bool AlreadyDown = Active->SwallowedHookKeys.test(Vk);
        Active->SwallowedHookKeys.set(Vk);
        if (Scan != 0 && (!AlreadyDown || !IsWinKey))
        {
            const auto Index = Scan + (Extended ? 128 : 0);
            Active->PressedKeys.set(Index, true);
            Active->SendOrdered(
                {InputKind::Key, Scan, static_cast<std::uint16_t>(1 | (Extended ? 2 : 0))});
        }
        return 1;
    }
} // namespace lr::windows
