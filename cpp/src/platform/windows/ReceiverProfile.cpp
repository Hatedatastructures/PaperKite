#include <platform/windows/detail/ReceiverProfile.hpp>

#include <platform/windows/Credentials.hpp>
#include <platform/windows/System.hpp>
#include <platform/windows/detail/WorkspacePreferences.hpp>

#include <windows.h>
#include <aclapi.h>
#include <objbase.h>
#include <sddl.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <system_error>

namespace lr::windows
{
    namespace
    {
        constexpr std::array Files{L"identity.bin", L"trust.bin", L"internet.bin", L"receiver-interface.bin",
            L"internet.recovered.bin", L"receiver-interface.recovered.bin"};
        // 旧版的权限和登录不能迁移为机器授权，现有 Machine 内仍要验证这些路径。
        constexpr std::array AuthorizationFiles{L"unattended.bin", L"secure-desktop.bin", L"trusted-lan-direct.bin",
            L"account.bin", L"account-signed-out.bin", L"account-lan.bin", L"account-lan-signed-out.bin",
            L"account.unreadable.bin", L"account-lan.unreadable.bin", L"pair-receipts.bin", L"support-key.bin"};
        constexpr std::array RuntimeFiles{L"gst-registry.bin", L"running.lock", L"diagnostics.log"};

        enum class PathKind { File, LegacyDirectory, StorageDirectory };

        auto AdministrativeSid(PSID Sid) -> bool
        {
            return Sid && (IsWellKnownSid(Sid, WinLocalSystemSid) ||
                IsWellKnownSid(Sid, WinBuiltinAdministratorsSid));
        }

        auto ListedPath(const std::filesystem::path& Path) -> bool
        {
            if (GetFileAttributesW(Path.c_str()) != INVALID_FILE_ATTRIBUTES)
            {
                return true;
            }
            const auto Error = GetLastError();
            if (Error != ERROR_FILE_NOT_FOUND && Error != ERROR_PATH_NOT_FOUND)
            {
                throw std::system_error(static_cast<int>(Error), std::system_category(),
                    "checking receiver profile path");
            }
            return false;
        }

        auto CheckProfilePath(const std::filesystem::path& Path, PathKind Kind)
            -> std::unique_ptr<void, decltype(&CloseHandle)>
        {
            // 查询同一句柄的文件类型、链接数和权限。元数据读取不要求读取受占用的文件内容。
            const bool Directory = Kind != PathKind::File;
            const auto Opened = CreateFileW(Path.c_str(), FILE_READ_ATTRIBUTES | READ_CONTROL,
                FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                FILE_FLAG_OPEN_REPARSE_POINT | (Directory ? FILE_FLAG_BACKUP_SEMANTICS : 0), nullptr);
            if (Opened == INVALID_HANDLE_VALUE)
            {
                throw std::system_error(static_cast<int>(GetLastError()), std::system_category(),
                    "opening receiver profile path");
            }
            std::unique_ptr<void, decltype(&CloseHandle)> File(Opened, CloseHandle);
            BY_HANDLE_FILE_INFORMATION Info{};
            if (!GetFileInformationByHandle(File.get(), &Info) ||
                (Info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE)) ||
                ((Info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) != Directory ||
                (!Directory && Info.nNumberOfLinks != 1))
            {
                throw std::runtime_error("invalid receiver profile path");
            }
            PSID Owner = nullptr;
            PACL Acl = nullptr;
            PSECURITY_DESCRIPTOR Raw = nullptr;
            const auto Status = GetSecurityInfo(File.get(), SE_FILE_OBJECT,
                OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &Owner, nullptr, &Acl, nullptr,
                &Raw);
            const std::unique_ptr<void, decltype(&LocalFree)> Descriptor(Raw, LocalFree);
            if (Status != ERROR_SUCCESS || !AdministrativeSid(Owner) || !Acl || !IsValidAcl(Acl))
            {
                throw std::runtime_error("unprotected receiver profile");
            }
            bool InheritsFiles = false;
            for (DWORD Index = 0; Index < Acl->AceCount; ++Index)
            {
                void* RawAce = nullptr;
                if (!GetAce(Acl, Index, &RawAce))
                {
                    throw std::runtime_error("invalid receiver profile ACL");
                }
                const auto& Header = *static_cast<const ACE_HEADER*>(RawAce);
                if (Header.AceType == ACCESS_DENIED_ACE_TYPE)
                {
                    continue;
                }
                if (Header.AceType != ACCESS_ALLOWED_ACE_TYPE ||
                    !AdministrativeSid(&static_cast<ACCESS_ALLOWED_ACE*>(RawAce)->SidStart))
                {
                    throw std::runtime_error("receiver profile grants nonadministrative access");
                }
                InheritsFiles |= (Header.AceFlags & OBJECT_INHERIT_ACE) != 0;
            }
            if (Kind == PathKind::StorageDirectory && !InheritsFiles)
            {
                throw std::runtime_error("receiver profile does not protect new files");
            }
            return File;
        }

        auto CheckMachineDirectory(const std::filesystem::path& Profile)
            -> void
        {
            if (!Profile.is_absolute() || Profile.lexically_normal() != Profile ||
                Profile.filename() != L"Machine" || Profile.parent_path().filename() != L"ReceiverData")
            {
                throw std::runtime_error("invalid machine receiver directory");
            }
            CheckProfilePath(Profile.parent_path(), PathKind::StorageDirectory);
            CheckProfilePath(Profile, PathKind::StorageDirectory);
        }

        auto IsSid(std::wstring_view Name) -> bool
        {
            if (!Name.starts_with(L"S-1-") || Name.size() > 184 ||
                Name.find_first_not_of(L"S-0123456789") != Name.npos)
            {
                return false;
            }
            PSID Raw = nullptr;
            const bool Parsed = ConvertStringSidToSidW(std::wstring(Name).c_str(), &Raw) != FALSE;
            if (Raw)
            {
                LocalFree(Raw);
            }
            return Parsed;
        }

        auto LegacyProfile(const std::filesystem::path& Root)
            -> std::optional<std::filesystem::path>
        {
            const auto Selection = Root / L"migration-source.txt";
            if (ListedPath(Selection))
            {
                const auto Selected = CheckProfilePath(Selection, PathKind::File);
                if (std::filesystem::file_size(Selection) > 186)
                {
                    throw std::runtime_error("invalid receiver migration selection");
                }
                std::ifstream Input(Selection);
                std::string Name;
                std::string Extra;
                if (!(Input >> Name) || Input >> Extra || !IsSid(Wide(Name)))
                {
                    throw std::runtime_error("invalid receiver migration SID");
                }
                const auto User = Root / Wide(Name);
                CheckProfilePath(User, PathKind::LegacyDirectory);
                CheckProfilePath(User / L"LanRemote", PathKind::LegacyDirectory);
                CheckProfilePath(User / L"LanRemote" / L"identity.bin", PathKind::File);
                return User / L"LanRemote";
            }
            std::optional<std::filesystem::path> Legacy;
            for (const auto& Entry : std::filesystem::directory_iterator(Root))
            {
                if (!IsSid(Entry.path().filename().native()))
                {
                    continue;
                }
                CheckProfilePath(Entry.path(), PathKind::LegacyDirectory);
                const auto Candidate = Entry.path() / L"LanRemote";
                if (!ListedPath(Candidate))
                {
                    continue;
                }
                CheckProfilePath(Candidate, PathKind::LegacyDirectory);
                if (!ListedPath(Candidate / L"identity.bin"))
                {
                    const auto Exists = [&](const wchar_t* Name) { return ListedPath(Candidate / Name); };
                    if (std::ranges::any_of(Files, Exists) || std::ranges::any_of(AuthorizationFiles, Exists))
                    {
                        throw std::runtime_error("legacy receiver identity missing from existing profile");
                    }
                    continue;
                }
                if (Legacy)
                {
                    throw std::runtime_error("multiple legacy receiver identities require selection");
                }
                Legacy = Candidate;
            }
            return Legacy;
        }

        auto ValidateProfile(const std::filesystem::path& Profile) -> void
        {
            const auto Directory = CheckProfilePath(Profile, PathKind::StorageDirectory);
            const auto Identity = CheckProfilePath(Profile / L"identity.bin", PathKind::File);
            for (const auto* Name : Files)
            {
                CheckReceiverFile(Profile / Name);
            }
            for (const auto* Name : AuthorizationFiles)
            {
                CheckReceiverFile(Profile / Name);
            }
            for (const auto* Name : RuntimeFiles)
            {
                CheckReceiverFile(Profile / Name);
            }
            // 设备身份和信任必须可读。网络与网卡的内容错误由 ReceiverPreferences 独立处理。
            (void)IdentityStore(Profile).LoadOrCreate("LanRemote Device");
            (void)TrustStore(Profile / L"trust.bin").Load();
        }

        auto CopyProfile(const std::filesystem::path& From, const std::filesystem::path& To) -> void
        {
            for (const auto* Name : Files)
            {
                const auto Source = From / Name;
                if (ListedPath(Source))
                {
                    const auto Checked = CheckProfilePath(Source, PathKind::File);
                    if (std::filesystem::file_size(Source) > 512 * 1024)
                    {
                        if (Source.filename() == L"identity.bin" || Source.filename() == L"trust.bin")
                        {
                            throw std::runtime_error("receiver migration asset is too large");
                        }
                        // 超限原件保留在旧目录。新目录的加密空值要求重新确认，不能按新机缺项自动接收。
                        SaveUserSettings(To / Name, {});
                    }
                    else
                    {
                        std::filesystem::copy_file(Source, To / Name);
                    }
                    CheckProfilePath(To / Name, PathKind::File);
                }
            }

            // 旧 Direct 仅授权普通桌面，迁移后由本机管理员重新授权。
            const TrustStore Store(To / L"trust.bin");
            auto Peers = Store.Load();
            for (auto& Peer : Peers)
            {
                Peer.Direct = false;
            }
            if (!Peers.empty())
            {
                Store.Save(Peers);
            }
        }
    }

    auto CheckReceiverFile(const std::filesystem::path& Path)
        -> void
    {
        if (ListedPath(Path))
        {
            CheckProfilePath(Path, PathKind::File);
        }
    }

    auto CheckReceiverPreferencePaths(const std::filesystem::path& Original)
        -> void
    {
        if (Original.filename() != L"internet.bin" && Original.filename() != L"receiver-interface.bin")
        {
            throw std::runtime_error("invalid receiver preference name");
        }
        CheckMachineDirectory(Original.parent_path());
        CheckReceiverFile(Original);
        CheckReceiverFile(PreferenceFile::RecoveryPath(Original));
    }

    auto CheckReceiverSettingUpdate(const std::filesystem::path& Path)
        -> void
    {
        const auto Name = Path.filename();
        const bool Account = Name == L"account-lan.bin";
        if (!Account && Name != L"unattended.bin" && Name != L"secure-desktop.bin" &&
            Name != L"trusted-lan-direct.bin")
        {
            throw std::runtime_error("invalid receiver setting name");
        }
        CheckMachineDirectory(Path.parent_path());
        if (Account)
        {
            // AccountCache 在写入时校验明文，原件被锁时仍可通过独立退出标记撤销授权。
            CheckReceiverFile(Path);
            CheckReceiverFile(Path.parent_path() / L"account-lan-signed-out.bin");
            // 损坏原件的备份只校验文件保护，不参与授权恢复。
            CheckReceiverFile(Path.parent_path() / L"account-lan.unreadable.bin");
            return;
        }
        if (!ListedPath(Path))
        {
            return;
        }
        const auto Checked = CheckProfilePath(Path, PathKind::File);
        const auto Text = String(LoadUserSettings(Path));
        if (Text != "enabled" && Text != "disabled")
        {
            throw std::runtime_error("refusing to replace invalid receiver authorization data");
        }
    }

    auto PrepareReceiverProfile(const std::filesystem::path& Root) -> std::filesystem::path
    {
        const auto Directory = CheckProfilePath(Root, PathKind::StorageDirectory);
        const auto Machine = Root / L"Machine";
        if (ListedPath(Machine))
        {
            ValidateProfile(Machine);
            return Machine;
        }
        const auto Legacy = LegacyProfile(Root);
        GUID Id{};
        wchar_t Name[40]{};
        if (FAILED(CoCreateGuid(&Id)) || !StringFromGUID2(Id, Name, static_cast<int>(std::size(Name))))
        {
            throw std::runtime_error("cannot allocate receiver migration directory");
        }
        const auto Stage = Root / (std::wstring(L".machine-") + Name);
        if (!CreateDirectoryW(Stage.c_str(), nullptr))
        {
            throw std::runtime_error("cannot create receiver migration directory");
        }
        try
        {
            CheckProfilePath(Stage, PathKind::StorageDirectory);
            if (Legacy)
            {
                CopyProfile(*Legacy, Stage);
            }
            else
            {
                (void)IdentityStore(Stage).LoadOrCreate("LanRemote Device");
            }
            ValidateProfile(Stage);
            if (!MoveFileExW(Stage.c_str(), Machine.c_str(), MOVEFILE_WRITE_THROUGH))
            {
                throw std::system_error(static_cast<int>(GetLastError()), std::system_category(),
                    "publishing machine receiver identity");
            }
        }
        catch (...)
        {
            for (const auto* File : Files)
            {
                DeleteFileW((Stage / File).c_str());
            }
            RemoveDirectoryW(Stage.c_str());
            throw;
        }
        return Machine;
    }
}
