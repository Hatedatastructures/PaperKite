#include "PhoneChrome.hpp"

#include <commctrl.h>
#include <windowsx.h>

#include <array>
#include <cstdio>

namespace lr::phone::detail
{
    namespace
    {
        namespace Style = lr::windows::detail;
        using Action = PhoneAction;
        constexpr int FullControlWidth = 412;
        constexpr UINT Line = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
        constexpr wchar_t PopupClass[] = L"LanRemote.PhoneControlMenu";

        auto HasChildren(Action Id) -> bool
        {
            return Id == Action::Quality || Id == Action::Rate || Id == Action::Stats;
        }

        auto Rate(double Fps) -> std::wstring
        {
            return Fps < 0 ? L"—" : std::to_wstring(std::lround(Fps)) + L" fps";
        }

        auto Tooltip(Action Id) -> const wchar_t*
        {
            switch (Id)
            {
            case Action::Back:
                return L"返回";
            case Action::Home:
                return L"主屏幕 / 虚拟屏应用";
            case Action::Recents:
                return L"最近任务";
            case Action::Down:
                return L"降低音量";
            case Action::Up:
                return L"提高音量";
            case Action::Paste:
                return L"粘贴文本  Ctrl+V";
            case Action::Control:
                return L"控制中心";
            default:
                return nullptr;
            }
        }
    } // namespace

    PhoneChrome::PhoneChrome(const PhoneTelemetry& State, const std::wstring& Name, bool Dark)
        : State_(State), Name_(Name), Dark_(Dark)
    {
    }

    PhoneChrome::~PhoneChrome()
    {
        for (auto Font : {Text_, Small_})
        {
            DeleteObject(Font);
        }
    }

    auto PhoneChrome::Px(int Dip) const -> int
    {
        return MulDiv(Dip, Dpi_, 96);
    }

    auto PhoneChrome::ApplyTheme(bool DarkTheme)
        -> void
    {
        Dark_ = DarkTheme;
        if (!Owner_)
        {
            return;
        }
        const bool Contrast = Style::HighContrast();
        Colors_ = Style::SelectSessionPalette(Dark_, Contrast);
        const BOOL Dark = Dark_ && !Contrast;
        const DWORD Corner = 2;
        Transparent_ = !Contrast && Style::SystemTransparencyEnabled();
        const DWORD Material = Transparent_ ? 2 : 1;
        DwmSetWindowAttribute(Owner_, 20, &Dark, sizeof(Dark));
        DwmSetWindowAttribute(Owner_, 33, &Corner, sizeof(Corner));
        Glass_ = SUCCEEDED(DwmSetWindowAttribute(Owner_, 38, &Material, sizeof(Material))) && Material == 2;
        const MARGINS Insets{0, 0, Glass_ ? Px(Top) : 1, Glass_ ? Px(Dock) : 0};
        Glass_ = SUCCEEDED(DwmExtendFrameIntoClientArea(Owner_, &Insets)) && Glass_;
        InvalidateRect(Owner_, nullptr, FALSE);
        for (auto* Menu : {&Main_, &Sub_})
        {
            if (Menu->Window && IsWindowVisible(Menu->Window))
            {
                ApplyPanelTheme(*Menu);
                InvalidateRect(Menu->Window, nullptr, FALSE);
            }
        }
    }

    auto PhoneChrome::Configure(HWND Owner, UINT Dpi) -> void
    {
        Owner_ = Owner;
        Dpi_ = Dpi ? Dpi : 96;
        Hide();
        ApplyTheme(Dark_);
        const auto Font = [&](HFONT& Target, int Size, const wchar_t* Family)
        {
            DeleteObject(Target);
            Target = CreateFontW(-Px(Size), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, Family);
        };
        Font(Text_, 14, L"Microsoft YaHei UI");
        Font(Small_, 12, L"Microsoft YaHei UI");
        if (!Tips_)
        {
            Tips_ = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr,
                WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                CW_USEDEFAULT, Owner, nullptr, nullptr, nullptr);
        }
    }

    auto PhoneChrome::Layout(int Width, int Height) -> void
    {
        Width_ = Width;
        Height_ = Height;
        Buttons_.clear();
        int Right = Width;
        for (auto Id : {Action::Close, Action::Maximize, Action::Minimize, Action::Control})
        {
            const int Size = Id == Action::Control ? (Width >= Px(FullControlWidth) ? 98 : 36) : 42;
            Buttons_.push_back({Id, {Right - Px(Size), 0, Right, Px(Top)}});
            Right -= Px(Size);
        }
        const int Gap = Px(12);
        const int Step = std::clamp((Width - Gap - Px(12)) / 6, 1, Px(44));
        int Left = (Width - Step * 6 - Gap) / 2;
        for (auto Id : {Action::Back, Action::Home, Action::Recents, Action::Down, Action::Up, Action::Paste})
        {
            if (Id == Action::Down)
            {
                Left += Gap;
            }
            Buttons_.push_back({Id, {Left, Height - Px(Dock), Left + Step, Height}});
            Left += Step;
        }
        for (const auto& Item : Buttons_)
        {
            if (Tips_ && Tooltip(Item.Id))
            {
                TOOLINFOW Tip{sizeof(Tip)};
                Tip.hwnd = Owner_;
                Tip.uFlags = TTF_SUBCLASS;
                Tip.uId = static_cast<UINT_PTR>(Item.Id);
                Tip.rect = Item.Box;
                Tip.lpszText = const_cast<wchar_t*>(Tooltip(Item.Id));
                SendMessageW(Tips_, TTM_DELTOOLW, 0, reinterpret_cast<LPARAM>(&Tip));
                SendMessageW(Tips_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&Tip));
            }
        }
    }

    auto PhoneChrome::Hit(int X, int Y) const -> Action
    {
        for (const auto& Item : Buttons_)
        {
            if (PtInRect(&Item.Box, {X, Y}) && (State_.Connected || Item.Id <= Action::Close))
            {
                return Item.Id;
            }
        }
        return Action::None;
    }

    auto PhoneChrome::FrameHit(POINT Point) const -> LRESULT
    {
        ScreenToClient(Owner_, &Point);
        if (!IsZoomed(Owner_))
        {
            const int Grip = Px(5);
            const bool Left = Point.x < Grip;
            const bool Right = Point.x >= Width_ - Grip;
            if (Point.y < Px(3))
                return Left ? HTTOPLEFT : Right ? HTTOPRIGHT : HTTOP;
            if (Point.y >= Height_ - Grip)
                return Left ? HTBOTTOMLEFT : Right ? HTBOTTOMRIGHT : HTBOTTOM;
            if (Left || Right)
                return Left ? HTLEFT : HTRIGHT;
        }
        return Point.y < Px(Top) && Hit(Point.x, Point.y) == Action::None ? HTCAPTION : HTCLIENT;
    }

    auto PhoneChrome::Paint(HDC Dc) const -> void
    {
        if (Buttons_.empty() || Width_ < 1)
            return;
        {
            Canvas Bar(Dc, Width_, Px(Top), Glass_, Colors_.Chrome);
            DrawTop(Bar);
            Bar.BlitTo(Dc, 0, 0);
        }
        Canvas Bar(Dc, Width_, Px(Dock), Glass_, Colors_.Chrome);
        DrawDock(Bar);
        Bar.BlitTo(Dc, 0, Height_ - Px(Dock));
    }

    auto PhoneChrome::DrawTop(Canvas& Bar) const -> void
    {
        const int H = Px(Top);
        const auto Control = Buttons_[3].Box;
        const bool Active = State_.Connected && State_.VideoWidth;
        const bool Virtual = State_.VirtualDisplayActive;
        const auto Mode = Virtual ? L"虚拟屏"
            : State_.ScreenOff    ? L"已息屏"
            : State_.Dim          ? L"最低亮度"
                                  : L"亮屏";
        const auto Speed = Rate(State_.PresentFps >= 0 ? State_.PresentFps : State_.Fps);
        std::wstring Status = Active ? Mode : State_.StatusText;
        int Space = !Active     ? 0
            : Width_ >= Px(540) ? 150
            : Width_ >= Px(380) ? 68
            : Width_ >= Px(326) ? 40
                                : 0;
        if (Space == 40)
        {
            Status = Virtual ? L"虚拟屏" : State_.ScreenOff ? L"息屏" : State_.Dim ? L"低亮" : L"亮屏";
        }
        if (Active && Width_ >= Px(540))
        {
            Status += L"  ·  " + Speed;
            if (Width_ >= Px(690) && State_.RttMs >= 0)
            {
                Space += 72;
                Status += L"  ·  " + std::to_wstring(State_.RttMs) + L" ms";
            }
        }
        const bool Tablet =
            Name_.find(L"平板") != std::wstring::npos || Name_.find(L"Pad") != std::wstring::npos;
        const auto Device = Virtual ? Symbol::Display : Tablet ? Symbol::Tablet : Symbol::Phone;
        Style::SessionMark(Bar, {Px(10), 0, Px(28), H}, Px(16)).Draw(Device, Colors_.Muted,
            Colors_.Contrast ? Colors_.Text : Colors_.Accent);
        const bool Notice = !Active || State_.StatusText.starts_with(L"手机端异常");
        const auto& Title = Notice && !State_.StatusText.empty() ? State_.StatusText : Name_;
        Bar.RenderText(Owner_, Small_, Title.c_str(), {Px(36), 0, Control.left - Px(Space + 8), H},
            Colors_.Text, Line);
        if (Space)
        {
            Bar.RenderText(Owner_, Small_, Status.c_str(),
                {Control.left - Px(Space + 6), 0, Control.left - Px(6), H}, Colors_.Muted, Line | DT_RIGHT);
        }
        for (const auto& Item : Buttons_)
        {
            if (Item.Id > Action::Close)
                break;
            auto R = Item.Box;
            const bool Hot = Hover == Item.Id || Press == Item.Id ||
                (Item.Id == Action::Control && IsWindowVisible(Main_.Window));
            const bool Danger = Hot && Item.Id == Action::Close && !Colors_.Contrast;
            const auto Ink = Colors_.RowInk(Hot, Danger ? RGB(255, 255, 255) : Colors_.Text);
            if (Hot)
            {
                InflateRect(&R, -Px(3), -Px(4));
                if (Danger)
                {
                    Bar.FillRoundRect(R, static_cast<float>(Px(5)), RGB(196, 43, 28), 255);
                }
                else
                {
                    Style::HighlightRow(Bar, R, static_cast<float>(Px(5)), Colors_, Press == Item.Id);
                }
            }
            const float X = (Item.Box.left + Item.Box.right) * .5f;
            const float Y = H * .5f;
            const float S = Px(9) * .5f;
            const auto Stroke = [&](float A, float B, float C, float D)
            { Bar.StrokeLine(X + A, Y + B, X + C, Y + D, Px(10) * .1f, Ink); };
            if (Item.Id == Action::Control)
            {
                const int Left = Item.Box.left;
                Style::SessionMark(Bar, {Left + Px(9), 0, Left + Px(27), H}, Px(16))
                    .Draw(Symbol::Controls, Ink, Colors_.Contrast ? Ink : Colors_.Accent);
                if (Width_ >= Px(FullControlWidth))
                {
                    Bar.RenderText(Owner_, Small_, L"控制中心", {Left + Px(32), 0, Item.Box.right, H}, Ink,
                        Line);
                }
            }
            else if (Item.Id == Action::Minimize)
                Stroke(-S, 0, S, 0);
            else if (Item.Id == Action::Close)
            {
                Stroke(-S, -S, S, S);
                Stroke(-S, S, S, -S);
            }
            else
            {
                const float Offset = IsZoomed(Owner_) ? static_cast<float>(Px(2)) : 0;
                Stroke(-S, -S + Offset, S - Offset, -S + Offset);
                Stroke(S - Offset, -S + Offset, S - Offset, S);
                Stroke(S - Offset, S, -S, S);
                Stroke(-S, S, -S, -S + Offset);
                if (Offset)
                {
                    Stroke(-S + Offset, -S, S, -S);
                    Stroke(S, -S, S, S - Offset);
                }
            }
        }
    }

    auto PhoneChrome::DrawDock(Canvas& Bar) const -> void
    {
        const int H = Px(Dock);
        for (const auto& Item : Buttons_)
        {
            if (Item.Id < Action::Back)
                continue;
            RECT Box{Item.Box.left, 0, Item.Box.right, H};
            const bool Highlighted = State_.Connected && (Item.Id == Hover || Item.Id == Press);
            const auto Ink = Colors_.RowInk(Highlighted, State_.Connected ? Colors_.Text : Colors_.Disabled);
            const auto Accent = State_.Connected && !Colors_.Contrast ? Colors_.Accent : Ink;
            if (Highlighted)
            {
                RECT Hot = Box;
                InflateRect(&Hot, -Px(2), -Px(5));
                Style::HighlightRow(Bar, Hot, static_cast<float>(Px(5)), Colors_, Item.Id == Press);
            }
            const float X = (Box.left + Box.right) * .5f;
            const float Y = H * .5f;
            const float S = Px(10) * .5f;
            const auto Stroke = [&](float A, float B, float C, float D)
            { Bar.StrokeLine(X + A * S, Y + B * S, X + C * S, Y + D * S, Px(10) * .11f, Ink); };
            switch (Item.Id)
            {
            case Action::Back:
                Stroke(.5f, -1, -.5f, 0);
                Stroke(-.5f, 0, .5f, 1);
                break;
            case Action::Home:
                if (State_.VirtualDisplayActive)
                {
                    Style::SessionMark(Bar, Box, Px(16)).Draw(Symbol::Apps, Ink, Accent);
                }
                else
                {
                    for (int I = 0; I < 24; ++I)
                    {
                        const float A = I * .2617994f, B = (I + 1) * .2617994f;
                        Stroke(1.1f * cosf(A), 1.1f * sinf(A), 1.1f * cosf(B), 1.1f * sinf(B));
                    }
                }
                break;
            case Action::Recents:
                for (float I : {-1.f, 0.f, 1.f})
                    Stroke(I, -1, I, 1);
                break;
            case Action::Down:
                Bar.FillRoundRect({Box.left - Px(6), Px(12), Box.left - Px(6) + 1, H - Px(12)}, 0,
                    Colors_.Edge, Colors_.Contrast ? 255 : 155);
                [[fallthrough]];
            case Action::Up:
                Stroke(-1.35f, -.5f, -.85f, -.5f);
                Stroke(-.85f, -.5f, -.2f, -1.15f);
                Stroke(-.2f, -1.15f, -.2f, 1.15f);
                Stroke(-.2f, 1.15f, -.85f, .5f);
                Stroke(-.85f, .5f, -1.35f, .5f);
                Stroke(-1.35f, .5f, -1.35f, -.5f);
                Bar.StrokeLine(X + .45f * S, Y, X + 1.45f * S, Y, Px(10) * .11f, Accent);
                if (Item.Id == Action::Up)
                {
                    Bar.StrokeLine(X + .95f * S, Y - .5f * S, X + .95f * S, Y + .5f * S,
                        Px(10) * .11f, Accent);
                }
                break;
            case Action::Paste:
                Style::SessionMark(Bar, Box, Px(16)).Draw(Symbol::Clipboard, Ink, Accent);
                break;
            default:
                break;
            }
        }
    }

    auto PhoneChrome::Rows(Action Parent) const -> std::vector<Row>
    {
        const auto& T = State_;
        const bool V = T.VirtualDisplayActive;
        const bool Limited = !V && Quality_ == MirrorQuality::Native &&
            T.MirrorSourceEdge > std::max(T.VideoWidth, T.VideoHeight) + 7;
        if (Parent == Action::Quality)
        {
            if (V)
            {
                return {{Action::Landscape, L"横屏", L"1920 × 1080", Symbol::None, Preset_ == 0},
                    {Action::Wide, L"宽屏", L"2160 × 1344", Symbol::None, Preset_ == 1},
                    {Action::Portrait, L"竖屏", L"1080 × 2160", Symbol::None, Preset_ == 2}};
            }
            return {{Action::Auto, L"自动", L"跟随窗口", Symbol::None, Quality_ == MirrorQuality::Automatic},
                {Action::Native, L"原画", Limited ? L"已降载，点击重试" : L"原始分辨率", Symbol::None,
                    Quality_ == MirrorQuality::Native && !Limited},
                {Action::High, L"2K 高帧", L"流畅优先", Symbol::None, Quality_ == MirrorQuality::HighFps}};
        }
        if (Parent == Action::Rate)
        {
            std::vector<Row> List;
            for (auto [Id, Fps] : {std::pair{Action::Fps144, 144}, {Action::Fps120, 120}, {Action::Fps90, 90},
                     {Action::Fps60, 60}})
            {
                List.push_back({Id, std::to_wstring(Fps) + L" 帧/秒", L"", Symbol::None, T.TargetFpsSetting == Fps});
            }
            return List;
        }
        const auto Size = std::to_wstring(T.VideoWidth) + L" × " + std::to_wstring(T.VideoHeight);
        if (Parent == Action::Stats)
        {
            wchar_t Mbps[32]{};
            std::swprintf(Mbps, std::size(Mbps), L"%.1f Mbps", T.BitrateMbps);
            std::vector<Row> Details{{Action::None, L"接收帧率", Rate(T.Fps)}, {Action::None, L"呈现帧率", Rate(T.PresentFps)},
                {Action::None, L"往返延迟", T.RttMs < 0 ? L"—" : std::to_wstring(T.RttMs) + L" ms"},
                {Action::None, L"实时码率", Mbps}, {Action::None, L"视频尺寸", Size, Symbol::None, false, true},
                {Action::None, L"视频编码", T.IsHevc ? L"H.265" : L"H.264"},
                {Action::None, L"连接方式", T.UsbFastPath ? L"USB" : T.UdpActive ? L"局域网 UDP" : L"局域网 TCP"}};
            if (T.UdpActive)
            {
                Details.push_back({Action::None, L"纠错恢复", std::to_wstring(T.UdpRepairs) + L" 包"});
                Details.push_back({Action::None, L"视频缺帧", std::to_wstring(T.UdpLosses) + L" 帧"});
            }
            return Details;
        }
        std::vector<Row> List;
        if (!V && (T.CanDim || T.CanScreenOff || T.Dim || T.ScreenOff))
        {
            List.push_back({Action::Normal, L"正常亮屏", L"", Symbol::None, !T.ScreenOff && !T.Dim});
            if (T.CanDim || T.Dim)
            {
                List.push_back({Action::Dim, L"最低亮度", L"保持亮屏", Symbol::None, T.Dim && !T.ScreenOff});
            }
            if (T.CanScreenOff || T.ScreenOff)
            {
                List.push_back({Action::Off, L"真息屏", L"可能降帧", Symbol::None, T.ScreenOff});
            }
        }
        const auto Mode = Limited ? L"原画 · 已降载" : Quality_ == MirrorQuality::Automatic ? L"自动"
            : Quality_ == MirrorQuality::Native                ? L"原画"
                                                               : L"2K 高帧";
        List.push_back(
            {Action::Quality, V ? L"虚拟屏尺寸" : L"画质", V ? Size : Mode, Symbol::Picture, false, !List.empty()});
        List.push_back({Action::Rate, L"目标帧率", std::to_wstring(T.TargetFpsSetting) + L" 帧/秒", Symbol::Rate});
        List.push_back({Action::Audio, L"声音", T.AudioEnabled ? L"播放中" : L"已静音",
            T.AudioEnabled ? Symbol::Audio : Symbol::Muted});
        List.push_back({Action::Virtual, V ? L"返回主屏" : L"切换到虚拟屏", L"",
            V ? Symbol::Phone : Symbol::Display, false, true});
        if (V)
            List.push_back({Action::Apps, L"启动应用", L"", Symbol::Apps});
        List.push_back({Action::Refresh, L"刷新画面", L"", Symbol::Refresh});
        List.push_back({Action::Stats, L"连接详情", Rate(T.PresentFps >= 0 ? T.PresentFps : T.Fps), Symbol::Info,
            false, true});
        return List;
    }

    auto PhoneChrome::Bounds(const Panel& Menu, int Index) const -> RECT
    {
        int Y = Px(5);
        for (int I = 0; I <= Index; ++I)
        {
            if (Menu.Rows[I].Group)
                Y += Px(8);
            if (I != Index)
                Y += Px(36);
        }
        return {Px(6), Y, Px(246), Y + Px(34)};
    }

    auto PhoneChrome::IndexAt(const Panel& Menu, POINT Point) const -> int
    {
        for (int I = 0; I < static_cast<int>(Menu.Rows.size()); ++I)
        {
            auto Box = Bounds(Menu, I);
            if (PtInRect(&Box, Point))
                return I;
        }
        return -1;
    }

    auto PhoneChrome::DrawPanel(const Panel& Menu, HDC Dc) const -> void
    {
        RECT Client{};
        GetClientRect(Menu.Window, &Client);
        Canvas Surface(Dc, Client.right, Client.bottom, Style::MenuBackground(Colors_, Menu.Acrylic));
        for (int I = 0; I < static_cast<int>(Menu.Rows.size()); ++I)
        {
            const auto& Entry = Menu.Rows[I];
            auto Box = Bounds(Menu, I);
            if (Entry.Group)
            {
                const int Y = Box.top - Px(5);
                Style::MenuDivider(Surface, Px(5), Y, Colors_);
            }
            const bool Highlighted = I == Menu.Hot && Entry.Id != Action::None;
            const auto Ink = Colors_.RowInk(Highlighted, Colors_.Text);
            const auto Muted = Style::MenuSecondary(Colors_, Highlighted);
            if (Highlighted)
            {
                Style::HighlightRow(Surface, Box, static_cast<float>(Px(4)), Colors_, Menu.Pressed == I);
            }
            if (Entry.Icon != Symbol::None)
            {
                const RECT Mark{Px(16), Box.top, Px(32), Box.bottom};
                Style::SessionMark(Surface, Mark, Px(16)).Draw(Entry.Icon, Muted,
                    Colors_.Contrast ? Ink : Colors_.Accent);
            }
            if (Entry.Checked)
            {
                Surface.FillCircle(Px(24) * 1.f, (Box.top + Box.bottom) * .5f, Px(4) * .5f, Muted);
            }
            if (HasChildren(Entry.Id))
            {
                const RECT Arrow{Px(224), Box.top, Px(242), Box.bottom};
                Style::SessionMark(Surface, Arrow, Px(16)).Draw(Symbol::Chevron, Muted, Muted);
            }
            Box.left = Px(Entry.Id == Action::None ? 16 : 42);
            Box.right = Px(HasChildren(Entry.Id) ? 222 : 235);
            Surface.RenderText(Owner_, Text_, Entry.Label.c_str(), Box, Ink, Line);
            Surface.RenderText(Owner_, Small_, Entry.Value.c_str(), Box, Muted, Line | DT_RIGHT);
        }
        Surface.BlitTo(Dc, 0, 0);
    }

    auto PhoneChrome::Anchor() const -> POINT
    {
        POINT At{std::max<int>(Buttons_[3].Box.right, std::min(Width_, Px(258))), Px(Top)};
        ClientToScreen(Owner_, &At);
        return At;
    }

    auto PhoneChrome::ApplyPanelTheme(Panel& Menu) const
        -> void
    {
        Menu.Acrylic = Style::ApplyWin11PopupMaterial(Menu.Window, Dark_ && !Colors_.Contrast, Transparent_,
            Colors_.Contrast ? DWMWA_COLOR_DEFAULT : Colors_.Edge);
    }

    auto PhoneChrome::Show(Panel& Menu, POINT At) -> void
    {
        if (!Menu.Window)
        {
            static const auto Class = []
            {
                WNDCLASSW Wc{};
                Wc.hInstance = GetModuleHandleW(nullptr);
                Wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
                Wc.lpszClassName = PopupClass;
                Wc.lpfnWndProc = PopupProc;
                Wc.style = CS_DROPSHADOW;
                return RegisterClassW(&Wc);
            }();
            if (!Class)
                return;
            Menu.Window = CreateWindowExW(Style::MenuExtendedStyle, PopupClass, L"控制中心",
                Style::MenuWindowStyle, At.x, At.y, 1, 1, Owner_, nullptr, GetModuleHandleW(nullptr), &Menu);
            if (!Menu.Window)
                return;
        }
        ApplyPanelTheme(Menu);
        MONITORINFO Monitor{sizeof(Monitor)};
        GetMonitorInfoW(MonitorFromPoint(At, MONITOR_DEFAULTTONEAREST), &Monitor);
        const auto& Work = Monitor.rcWork;
        const int W = Px(252);
        const int H = Bounds(Menu, static_cast<int>(Menu.Rows.size()) - 1).bottom + Px(5);
        int Left = At.x - W;
        if (&Menu == &Sub_)
        {
            RECT Main{};
            GetWindowRect(Main_.Window, &Main);
            Left = Main.right + Px(2) + W <= Work.right ? Main.right + Px(2) : Main.left - Px(2) - W;
        }
        Left = std::clamp<int>(Left, Work.left, std::max(Work.left, Work.right - W));
        const int Y = std::clamp<int>(At.y, Work.top, std::max(Work.top, Work.bottom - H));
        Menu.Hot = Menu.Pressed = -1;
        SetWindowPos(Menu.Window, HWND_TOP, Left, Y, W, H, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        InvalidateRect(Menu.Window, nullptr, FALSE);
    }

    auto PhoneChrome::Hide() -> void
    {
        for (auto* Menu : {&Sub_, &Main_})
        {
            if (Menu->Window && IsWindowVisible(Menu->Window))
                ShowWindow(Menu->Window, SW_HIDE);
        }
        InSub_ = false;
        Parent_ = Action::None;
        if (Owner_)
            InvalidateRect(Owner_, nullptr, FALSE);
    }

    auto PhoneChrome::ToggleMenu(MirrorQuality Quality, int Preset) -> void
    {
        if (IsWindowVisible(Main_.Window) || !State_.Connected)
        {
            Hide();
            return;
        }
        Quality_ = Quality;
        Preset_ = Preset;
        Main_.Rows = Rows(Action::Control);
        Show(Main_, Anchor());
        InvalidateRect(Owner_, nullptr, FALSE);
    }

    auto PhoneChrome::Update() -> void
    {
        if (!IsWindowVisible(Main_.Window))
            return;
        auto Fresh = Rows(Action::Control);
        if (!State_.Connected || Fresh.size() != Main_.Rows.size() ||
            !std::equal(Fresh.begin(), Fresh.end(), Main_.Rows.begin(),
                [](const Row& A, const Row& B) { return A.Id == B.Id; }))
        {
            Hide();
            return;
        }
        Main_.Rows = std::move(Fresh);
        InvalidateRect(Main_.Window, nullptr, FALSE);
        if (IsWindowVisible(Sub_.Window))
        {
            Sub_.Rows = Rows(Parent_);
            InvalidateRect(Sub_.Window, nullptr, FALSE);
        }
    }

    auto PhoneChrome::Select(Panel& Menu, int Index) -> void
    {
        if (Index < 0 || Menu.Hot == Index)
            return;
        Menu.Hot = Index;
        InvalidateRect(Menu.Window, nullptr, FALSE);
        if (&Menu == &Sub_)
            return;
        InSub_ = false;
        const auto Id = Menu.Rows[Index].Id;
        Parent_ = HasChildren(Id) ? Id : Action::None;
        if (Parent_ == Action::None)
        {
            if (Sub_.Window)
                ShowWindow(Sub_.Window, SW_HIDE);
            return;
        }
        Sub_.Rows = Rows(Id);
        POINT At{0, Bounds(Menu, Index).top - Px(5)};
        ClientToScreen(Menu.Window, &At);
        Show(Sub_, At);
    }

    auto PhoneChrome::Run(Panel& Menu, int Index) -> void
    {
        if (Index < 0)
            return;
        const auto& Entry = Menu.Rows[Index];
        const auto Id = Entry.Id;
        if (HasChildren(Id))
        {
            Select(Menu, Index);
            InSub_ = true;
            Select(Sub_, 0);
            return;
        }
        if (Id == Action::None)
            return;
        const bool Send = !Entry.Checked && State_.Connected;
        Hide();
        if (Send && Invoke)
            Invoke(Id);
    }

    auto PhoneChrome::MenuCommand(Action Id) -> bool
    {
        if (!Visible() || Id == Action::None)
            return false;
        for (auto* Menu : {&Main_, &Sub_})
        {
            if (!IsWindowVisible(Menu->Window))
                continue;
            for (int Index = 0; Index < static_cast<int>(Menu->Rows.size()); ++Index)
            {
                if (Menu->Rows[Index].Id == Id)
                {
                    Run(*Menu, Index);
                    return true;
                }
            }
        }
        return false;
    }

    auto PhoneChrome::MenuKey(WPARAM Key) -> bool
    {
        if (!IsWindowVisible(Main_.Window))
            return false;
        auto& Menu = InSub_ ? Sub_ : Main_;
        const int Count = static_cast<int>(Menu.Rows.size());
        if (Key == VK_ESCAPE || Key == VK_LEFT)
        {
            if (!InSub_)
                Hide();
            else
            {
                InSub_ = false;
                ShowWindow(Sub_.Window, SW_HIDE);
                Main_.Hot = -1;
                InvalidateRect(Main_.Window, nullptr, FALSE);
            }
        }
        else if (Key == VK_DOWN || Key == VK_UP)
        {
            Select(Menu,
                (std::max(Menu.Hot, Key == VK_UP ? 0 : -1) + Count + (Key == VK_DOWN ? 1 : -1)) % Count);
        }
        else if (Menu.Hot >= 0 &&
            (Key == VK_RETURN || (Key == VK_RIGHT && HasChildren(Menu.Rows[Menu.Hot].Id))))
        {
            Run(Menu, Menu.Hot);
        }
        return true;
    }

    LRESULT CALLBACK PhoneChrome::PopupProc(HWND Window, UINT Msg, WPARAM W, LPARAM L)
    {
        if (Msg == WM_NCCREATE)
        {
            const auto* Cs = reinterpret_cast<CREATESTRUCTW*>(L);
            SetWindowLongPtrW(Window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(Cs->lpCreateParams));
        }
        auto* Menu = reinterpret_cast<Panel*>(GetWindowLongPtrW(Window, GWLP_USERDATA));
        if (!Menu)
            return DefWindowProcW(Window, Msg, W, L);
        auto& Chrome = *Menu->Chrome;
        if (const auto Result = Style::MenuFrame(Window, Msg, W, L, Menu->Acrylic))
        {
            return *Result;
        }
        switch (Msg)
        {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT Ps{};
            Chrome.DrawPanel(*Menu, BeginPaint(Window, &Ps));
            EndPaint(Window, &Ps);
            return 0;
        }
        case WM_PRINTCLIENT:
            Chrome.DrawPanel(*Menu, reinterpret_cast<HDC>(W));
            return 0;
        case WM_MOUSEMOVE:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP: {
            const int Index = Chrome.IndexAt(*Menu, {GET_X_LPARAM(L), GET_Y_LPARAM(L)});
            if (Msg == WM_LBUTTONUP)
            {
                const int Down = std::exchange(Menu->Pressed, -1);
                if (GetCapture() == Window)
                    ReleaseCapture();
                if (Down == Index)
                    Chrome.Run(*Menu, Index);
                InvalidateRect(Window, nullptr, FALSE);
            }
            else
            {
                Chrome.Select(*Menu, Index);
                if (Msg == WM_LBUTTONDOWN)
                {
                    SetCapture(Window);
                    Menu->Pressed = Index;
                    InvalidateRect(Window, nullptr, FALSE);
                }
            }
            return 0;
        }
        case WM_CAPTURECHANGED:
            Menu->Pressed = -1;
            return 0;
        case WM_NCDESTROY:
            Menu->Window = nullptr;
            break;
        }
        return DefWindowProcW(Window, Msg, W, L);
    }
} // namespace lr::phone::detail
