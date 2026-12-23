#include "Runtime/State.hpp"

#include <platform/windows/Credentials.hpp>

#include <windows.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lr::windows
{
    namespace
    {
        constexpr auto LanReadFailure = "the saved LAN account is unavailable";
        constexpr auto LanWriteFailure = "the LAN account could not be saved";
        constexpr auto SignOutFailure = "account sign-out could not clear the saved token";

        enum class AccountScope
        {
            Hub,
            Lan
        };

        [[nodiscard]] auto LocalAccountFailure(std::string_view Status) -> bool
        {
            return Status == LanReadFailure || Status == LanWriteFailure || Status == SignOutFailure;
        }

        using AccountHandle = std::unique_ptr<void, decltype(&CloseHandle)>;

        /** @brief 显式登录写入期间逐层固定配置目录，不经过目录联接或其他重解析点。 */
        [[nodiscard]] auto GuardAccountDirectory(const std::filesystem::path& Folder)
            -> std::vector<AccountHandle>
        {
            std::vector<AccountHandle> Handles;
            const auto Absolute = std::filesystem::absolute(Folder);
            auto Current = Absolute.root_path();
            for (const auto& Part : Absolute.relative_path())
            {
                Current /= Part;
                const auto Raw = CreateFileW(Current.c_str(), FILE_READ_ATTRIBUTES,
                    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
                if (Raw == INVALID_HANDLE_VALUE)
                {
                    throw std::runtime_error("cannot open account directory");
                }
                AccountHandle Handle(Raw, CloseHandle);
                BY_HANDLE_FILE_INFORMATION Info{};
                constexpr auto Flags = FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_DEVICE |
                    FILE_ATTRIBUTE_REPARSE_POINT;
                if (!GetFileInformationByHandle(Handle.get(), &Info) ||
                    (Info.dwFileAttributes & Flags) != FILE_ATTRIBUTE_DIRECTORY)
                {
                    throw std::runtime_error("invalid account directory");
                }
                Handles.push_back(std::move(Handle));
            }
            return Handles;
        }

        /** @brief 只允许把已经确认损坏的同一个文件移到未占用的备份名，运行时不从备份恢复。 */
        auto PreserveAccountRecord(HANDLE Source, std::filesystem::path Backup) -> void
        {
            Backup.replace_extension(L".unreadable.bin");
            const auto& Name = Backup.native();
            if (Name.size() > 32767)
            {
                throw std::runtime_error("account backup path is too long");
            }
            const auto Length = Name.size() * sizeof(wchar_t);
            const auto Size = sizeof(FILE_RENAME_INFO) + Length;
            const auto Storage = std::make_unique<std::byte[]>(Size);
            auto* Rename = reinterpret_cast<FILE_RENAME_INFO*>(Storage.get());
            Rename->ReplaceIfExists = FALSE;
            Rename->RootDirectory = nullptr;
            Rename->FileNameLength = static_cast<DWORD>(Length);
            std::memcpy(Rename->FileName, Name.c_str(), Length + sizeof(wchar_t));
            if (!SetFileInformationByHandle(Source, FileRenameInfo, Rename, static_cast<DWORD>(Size)))
            {
                throw std::runtime_error("cannot preserve the unreadable account record");
            }
        }

        [[nodiscard]] auto ValidAccountEndpoint(std::string_view Address, std::string_view Port) -> bool
        {
            unsigned Value = 0;
            const auto End = Port.data() + Port.size();
            const auto Parsed = std::from_chars(Port.data(), End, Value);
            return IPv4::Parse(Address) && Parsed.ec == std::errc{} && Parsed.ptr == End &&
                Value > 0 && Value <= 65535;
        }

        /** @brief 两种凭据各自保留退出标记，局域网登录不能重新启用旧的服务令牌。 */
        class AccountCache
        {
        public:
            AccountCache(const std::filesystem::path& Directory, AccountScope Scope)
                : Scope_(Scope),
                  File_(std::filesystem::absolute(Directory) /
                      (Scope == AccountScope::Lan ? L"account-lan.bin" : L"account.bin")),
                  Marker_(File_.parent_path() / (Scope == AccountScope::Lan
                      ? L"account-lan-signed-out.bin" : L"account-signed-out.bin"))
            {
            }

            [[nodiscard]] auto Load() const -> std::vector<std::string>
            {
                if (SignedOut())
                {
                    return {};
                }
                return ReadRecord();
            }

            /** @brief 只在新凭据落盘后清除标记。自动恢复、令牌轮换和退出不更换损坏原件。 */
            auto Save(const Bytes& Data, bool ExplicitLogin) const -> void
            {
                const bool Clear = String(Data) == "signed-out";
                [[maybe_unused]] const auto Guard = ExplicitLogin && !Clear
                    ? GuardAccountDirectory(File_.parent_path()) : std::vector<AccountHandle>{};
                const bool Blocked = SignedOut();
                if (Clear && Blocked)
                {
                    return;
                }
                try
                {
                    if (ExplicitLogin && !Clear)
                    {
                        PrepareLogin();
                    }
                    else
                    {
                        (void)ReadRecord();
                    }
                    SaveUserSettings(File_, Data);
                    if (Blocked)
                    {
                        std::filesystem::remove(Marker_);
                    }
                }
                catch (const std::exception&)
                {
                    // 局域网切换账号写入失败也必须屏蔽旧授权。服务令牌轮换仍由原重试逻辑接管。
                    if (!Blocked && (Clear || Scope_ == AccountScope::Lan))
                    {
                        SaveUserSettings(Marker_, ToBytes("signed-out"));
                    }
                    if (!Clear)
                    {
                        throw;
                    }
                }
            }

        private:
            /** @brief 保持原件不可被写入或调换，按错误类别决定是否允许新登录替换。 */
            auto PrepareLogin() const -> void
            {
                const auto Raw = CreateFileW(File_.c_str(), GENERIC_READ | DELETE, FILE_SHARE_READ,
                    nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
                if (Raw == INVALID_HANDLE_VALUE)
                {
                    if (GetLastError() == ERROR_FILE_NOT_FOUND)
                    {
                        return;
                    }
                    throw std::runtime_error("cannot open account record for replacement");
                }
                const AccountHandle File(Raw, CloseHandle);
                BY_HANDLE_FILE_INFORMATION Info{};
                constexpr auto Invalid = FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_DEVICE |
                    FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_READONLY;
                if (!GetFileInformationByHandle(File.get(), &Info) ||
                    (Info.dwFileAttributes & Invalid) || Info.nNumberOfLinks != 1)
                {
                    throw std::runtime_error("invalid account record path");
                }
                if (Info.nFileSizeLow || Info.nFileSizeHigh)
                {
                    try
                    {
                        (void)ReadRecord();
                        return;
                    }
                    catch (const ProtectedDataError& Failure)
                    {
                        if (Failure.Kind != ProtectedDataError::Record::Settings ||
                            Failure.Code != ERROR_INVALID_DATA)
                        {
                            throw;
                        }
                    }
                    catch (const ProtocolError&)
                    {
                        // 原件能解密，但不符合账号记录格式。退出标记已经在此步骤之前单独校验。
                    }
                }
                PreserveAccountRecord(File.get(), File_);
            }

            [[nodiscard]] auto SignedOut() const -> bool
            {
                const auto Marker = LoadUserSettings(Marker_);
                if (Marker.empty() && !std::filesystem::exists(Marker_))
                {
                    return false;
                }
                if (String(Marker) != "signed-out")
                {
                    throw ProtocolError("the saved account profile is invalid");
                }
                return true;
            }

            [[nodiscard]] auto ReadRecord() const -> std::vector<std::string>
            {
                const auto Data = LoadUserSettings(File_);
                if ((Data.empty() && !std::filesystem::exists(File_)) || String(Data) == "signed-out")
                {
                    return {};
                }
                auto Fields = HubFields(String(Data));
                const bool Valid = Scope_ == AccountScope::Lan
                    ? Fields.size() == 3 && Fields[0] == "LRLANACCT1" && ValidAccountName(Fields[1]) &&
                        Unhex(Fields[2])
                    : Fields.size() == 6 && Fields[0] == "LRACCOUNT1" && ValidAccountName(Fields[4]) &&
                        ValidAccountEndpoint(Fields[1], Fields[2]) && Unhex(Fields[3]) && Unhex(Fields[5]);
                if (!Valid)
                {
                    throw ProtocolError("the saved account profile is invalid");
                }
                return Fields;
            }

            AccountScope Scope_;
            std::filesystem::path File_;
            std::filesystem::path Marker_;
        };
    } // namespace

    auto DesktopService::State::AccountCommand(std::string Command, bool Directory)
        -> asio::awaitable<std::vector<std::string>>
    {
        if (AccountRequest)
        {
            throw ProtocolError("another account operation is in progress");
        }
        auto Link = std::make_shared<HubLink>(Io.get_executor(), Client);
        AccountRequest = Link;

        struct FinishGuard
        {
            DesktopService::State& Owner;
            std::shared_ptr<HubLink> Link;

            ~FinishGuard()
            {
                Link->Close();
                if (Owner.AccountRequest == Link)
                {
                    Owner.AccountRequest.reset();
                }
            }
        } Finish{*this, Link};

        const auto Generation = AccountGeneration;
        co_await OpenWorkspaceHub(Link);
        if (Generation != AccountGeneration || Closing)
        {
            throw ProtocolError("account settings changed");
        }
        co_await Link->Write(std::move(Command), runtime::WireWait);
        std::vector<std::string> Replies;
        const auto Deadline = Clock::now() + runtime::WireWait;
        while (Replies.size() < 33 && Clock::now() < Deadline)
        {
            auto Frame = co_await Link->Read(
                std::chrono::ceil<std::chrono::milliseconds>(Deadline - Clock::now()));
            if (Generation != AccountGeneration || Closing)
            {
                throw ProtocolError("account settings changed");
            }
            Replies.push_back(std::move(Frame));
            if (!Directory || Replies.back() == "END" || Replies.back().starts_with("ERR "))
            {
                co_return Replies;
            }
        }
        throw ProtocolError("invalid account device directory");
    }

    auto DesktopService::State::PersistAccount(bool ExplicitLogin)
        -> void
    {
        if (!PendingAccountSave_)
        {
            return;
        }
        const bool SigningOut = String(*PendingAccountSave_) == "signed-out";
        const auto Failure = SigningOut ? SignOutFailure
                                        : "the latest account credentials could not be saved";
        bool Saved = true;
        // 退出时两侧都要尝试。旧的重试不能注销之后显式登录的局域网账号。
        if (SigningOut && !AccountLanSecret_)
        {
            try
            {
                SaveAccountLanCache({}, std::nullopt);
            }
            catch (const std::exception&)
            {
                Saved = false;
            }
        }
        try
        {
            AccountCache(DiagnosticPath.parent_path(), AccountScope::Hub).Save(
                *PendingAccountSave_, ExplicitLogin);
        }
        catch (const std::exception&)
        {
            Saved = false;
        }
        if (!Saved)
        {
            Account.Status = Failure;
            Update();
            return;
        }
        PendingAccountSave_.reset();
        if (Account.Status == Failure)
        {
            Account.Status.clear();
            Update();
        }
    }

    auto DesktopService::State::AcceptAccount(std::string User, HubAuth Auth, bool ExplicitLogin)
        -> void
    {
        std::ostringstream Output;
        Output << "LRACCOUNT1 " << HubAddress().Ip.Str() << ' ' << HubAddress().Port << ' '
               << Hex(*Options.Internet.HubCertificate) << ' ' << User << ' ' << Hex(Auth.Refresh);
        PendingAccountSave_ = ToBytes(Output.str());
        AccountAuth = Auth;
        Account.User = std::move(User);
        RestoreAccount = false;
        PersistAccount(ExplicitLogin);
    }

    auto DesktopService::State::SavedAccount() const
        -> std::pair<std::string, std::optional<Digest>>
    {
        const auto Fields = AccountCache(DiagnosticPath.parent_path(), AccountScope::Hub).Load();
        if (Fields.empty())
        {
            return {};
        }
        if (Fields[1] != HubAddress().Ip.Str() || Fields[2] != std::to_string(HubAddress().Port) ||
            Unhex(Fields[3]) != Options.Internet.HubCertificate)
        {
            return {};
        }
        if (!AccountLanUser_.empty() && Fields[4] != AccountLanUser_)
        {
            throw ProtocolError("the saved service and LAN accounts differ");
        }
        return {Fields[4], Unhex(Fields[5])};
    }

    auto DesktopService::State::RefreshAccount(std::string User, Digest Refresh,
        std::uint64_t Generation)
        -> asio::awaitable<void>
    {
        auto Replies = co_await AccountCommand("REFRESH-RETRY " + Hex(Refresh));
        if (Generation != AccountGeneration || Closing)
        {
            co_return;
        }
        if (Replies.front() == "ERR protocol" || Replies.front() == "ERR denied")
        {
            Replies = co_await AccountCommand("REFRESH " + Hex(Refresh));
            if (Generation != AccountGeneration || Closing)
            {
                co_return;
            }
        }
        if (Replies.front() == "ERR denied")
        {
            // 两次刷新均未获准，取消过期会话并允许重新登录。网络中断仍走原有的退避重试。
            ClearAccount();
            throw ProtocolError("saved account sign-in expired");
        }
        AcceptAccount(std::move(User), DecodeHubAuth(Replies.front()));
    }

    auto DesktopService::State::ReadAccountDirectory(std::uint64_t Generation)
        -> asio::awaitable<void>
    {
        if (!AccountAuth)
        {
            co_return;
        }
        auto Replies = co_await AccountCommand("DIR " + Hex(AccountAuth->Access), true);
        if (Generation != AccountGeneration || Closing)
        {
            co_return;
        }
        CheckHubReply(Replies.back(), "END");
        std::vector<AccountDevice> Devices;
        for (auto It = Replies.begin(); It != Replies.end() - 1; ++It)
        {
            auto Device = DecodeHubDevice(*It);
            if (std::ranges::find(Devices, Device.Fingerprint, &AccountDevice::Fingerprint) !=
                Devices.end())
            {
                throw ProtocolError("duplicate account device identity");
            }
            Devices.push_back(std::move(Device));
        }
        Account.Devices = std::move(Devices);
    }

    auto DesktopService::State::MaintainAccount()
        -> asio::awaitable<void>
    {
        while (!Closing)
        {
            const auto Generation = AccountGeneration;
            PersistAccount();
            if (UsingHub() && !Account.Busy && !AccountRequest)
            {
                try
                {
                    if (RestoreAccount && !PendingAccountSave_)
                    {
                        const auto [User, Refresh] = SavedAccount();
                        if (Refresh)
                        {
                            Account.Busy = true;
                            Update();
                            co_await RefreshAccount(User, *Refresh, Generation);
                            if (Generation != AccountGeneration || Closing)
                            {
                                continue;
                            }
                            Account.Busy = false;
                        }
                        else
                        {
                            RestoreAccount = false;
                            if (!LocalAccountFailure(Account.Status))
                            {
                                Account.Status.clear();
                            }
                            Update();
                        }
                    }
                    if (AccountAuth && Clock::now() >= AccountAuth->RenewAt)
                    {
                        co_await RefreshAccount(Account.User, AccountAuth->Refresh, Generation);
                        if (Generation != AccountGeneration || Closing)
                        {
                            continue;
                        }
                    }
                    if (AccountAuth)
                    {
                        StartAccountReceiver();
                        co_await ReadAccountDirectory(Generation);
                        if (Generation != AccountGeneration || Closing)
                        {
                            continue;
                        }
                        if (!PendingAccountSave_ && !LocalAccountFailure(Account.Status))
                        {
                            Account.Status.clear();
                        }
                        Update();
                    }
                }
                catch (const std::exception& Error)
                {
                    if (Generation == AccountGeneration && !Closing)
                    {
                        Account.Busy = false;
                        if (Account.Status != SignOutFailure)
                        {
                            Account.Status = Error.what();
                        }
                        for (auto& Device : Account.Devices)
                        {
                            Device.Online = false;
                        }
                        Update();
                    }
                }
            }
            if (Closing || Generation != AccountGeneration)
            {
                continue;
            }
            const bool Retrying =
                PendingAccountSave_ || (UsingHub() && (AccountAuth || RestoreAccount));
            AccountTimer.expires_after(
                Retrying ? std::chrono::seconds(8) : std::chrono::seconds(60));
            boost::system::error_code Ignored;
            co_await AccountTimer.async_wait(asio::redirect_error(asio::use_awaitable, Ignored));
        }
    }

    auto DesktopService::State::ChangeAccount(std::uint64_t Generation, std::string User,
        std::string Command, std::optional<Digest> Remove, std::optional<Digest> LanSecret)
        -> asio::awaitable<void>
    {
        while (AccountRequest && Generation == AccountGeneration && !Closing)
        {
            co_await runtime::Pause(std::chrono::milliseconds(20));
        }
        if (Generation != AccountGeneration || Closing)
        {
            co_return;
        }
        const bool SigningIn = !User.empty();
        try
        {
            if (SigningIn)
            {
                auto Replies = co_await AccountCommand(std::move(Command));
                const auto Auth = DecodeHubAuth(Replies.front());
                auto Label = Name;
                if (Label.size() > 48)
                {
                    std::size_t End = 48;
                    while (End && (static_cast<unsigned char>(Label[End]) & 0xc0u) == 0x80u)
                    {
                        --End;
                    }
                    Label.resize(End);
                    Label = CleanName(Label);
                }
                auto Bound =
                    co_await AccountCommand("BIND " + Hex(Auth.Access) + ' ' + WireHex(Label));
                CheckHubReply(Bound.front(), "OK");
                if (Generation != AccountGeneration || Closing)
                {
                    co_return;
                }
                Account.Status.clear();
                Account.Devices.clear();
                if (LanSecret)
                {
                    static_cast<void>(ApplyAccountLanCredentials(User, *LanSecret, true));
                }
                AcceptAccount(std::move(User), Auth, true);
            }
            else if (!Command.empty())
            {
                const auto Reply = co_await AccountCommand(std::move(Command));
                CheckHubReply(Reply.front(), "OK");
            }
        }
        catch (const std::exception& Error)
        {
            if (Generation == AccountGeneration && Account.Status != SignOutFailure)
            {
                Account.Status = Error.what();
            }
        }
        if (Generation != AccountGeneration || Closing)
        {
            co_return;
        }
        if (Remove && *Remove == DeviceIdentity.Fingerprint && Account.Status.empty())
        {
            ClearAccount();
        }
        else if (Remove && Account.Status.empty())
        {
            std::erase_if(Account.Devices,
                [&](const auto& Device) { return Device.Fingerprint == *Remove; });
            if (Active && Active->Info.Origin == ConnectionOrigin::Account &&
                Active->Peer == *Remove)
            {
                CloseSession();
            }
        }
        Account.Busy = false;
        Update();
        AccountTimer.cancel();
    }

    auto DesktopService::State::LoadAccountLanCache()
        -> void
    {
        try
        {
            const auto Fields = AccountCache(DiagnosticPath.parent_path(), AccountScope::Lan).Load();
            if (Fields.empty())
            {
                return;
            }
            const auto Secret = Unhex(Fields[2]).value();
            const auto Tag = runtime::DeriveAccountLanTag(Secret);
            {
                std::scoped_lock AccountGuard(AccountLanMutex_);
                AccountLanUser_ = Fields[1];
                AccountLanSecret_ = Secret;
            }
            if (Account.User.empty())
            {
                Account.User = Fields[1];
            }
            Account.LanTag = Tag;
            if (!UsingHub())
            {
                Account.Online = true;
            }
        }
        catch (const std::exception&)
        {
            Account.Status = LanReadFailure;
        }
    }

    auto DesktopService::State::SaveAccountLanCache(std::string_view User,
        std::optional<Digest> Secret, bool ExplicitLogin)
        -> void
    {
        const auto Data = Secret && !User.empty()
            ? ToBytes("LRLANACCT1 " + std::string(User) + ' ' + Hex(*Secret))
            : ToBytes("signed-out");
        AccountCache(DiagnosticPath.parent_path(), AccountScope::Lan).Save(Data, ExplicitLogin);
    }

    auto DesktopService::State::ApplyAccountLanCredentials(std::string User,
        std::optional<Digest> Secret, bool ExplicitLogin)
        -> bool
    {
        bool Saved = false;
        try
        {
            SaveAccountLanCache(User, Secret, ExplicitLogin);
            Saved = true;
            if (LocalAccountFailure(Account.Status) && !PendingAccountSave_)
            {
                Account.Status.clear();
            }
        }
        catch (const std::exception&)
        {
            Account.Status = Secret ? LanWriteFailure : SignOutFailure;
            Secret.reset();
        }
        {
            std::scoped_lock AccountGuard(AccountLanMutex_);
            AccountLanUser_ = Secret ? User : std::string{};
            AccountLanSecret_ = Secret;
        }
        if (Secret)
        {
            Account.User = std::move(User);
            Account.LanTag = runtime::DeriveAccountLanTag(*Secret);
            if (!UsingHub())
            {
                Account.Online = true;
            }
        }
        else
        {
            Account.LanTag.reset();
            if (!AccountAuth)
            {
                Account.User.clear();
                Account.Online = false;
            }
        }
        return Saved;
    }

    auto DesktopService::State::IsCachedAccountPeer(const Digest& PeerFp) const
        -> bool
    {
        return std::ranges::find(Account.Devices, PeerFp, &AccountDevice::Fingerprint) !=
            Account.Devices.end();
    }

    auto DesktopService::State::ClearAccount()
        -> void
    {
        RestoreAccount = false;
        AccountAuth.reset();
        {
            std::scoped_lock AccountGuard(AccountLanMutex_);
            AccountLanUser_.clear();
            AccountLanSecret_.reset();
        }
        Account.User.clear();
        Account.LanTag.reset();
        Account.Devices.clear();
        if (AccountReceiver)
        {
            AccountReceiver->Close();
            AccountReceiver.reset();
        }
        Account.Online = false;
        if (Active && Active->Info.Origin == ConnectionOrigin::Account)
        {
            CloseSession();
        }
        PendingAccountSave_ = ToBytes("signed-out");
        PersistAccount();
        AccountTimer.cancel();
    }
} // namespace lr::windows
