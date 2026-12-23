#include <platform/windows/ReceiverFiles.hpp>
#include <windows.h>

#include <atomic>
#include <charconv>
#include <chrono>
#include <thread>

namespace lr::windows
{
    using namespace std::chrono_literals;

    auto ReceiverFiles::Enable(bool Allowed) -> void
    {
        std::scoped_lock Lock(Mutex_);
        if (!Allowed || Clock::now() >= Until_)
        {
            if (State_ != Result::Committed) State_ = Result::Declined;
            Queue_.clear();
        }
        Until_ = Allowed ? Clock::now() + 6s : Clock::time_point{};
    }

    auto ReceiverFiles::Enabled() const -> bool
    {
        std::scoped_lock Lock(Mutex_);
        return Clock::now() < Until_;
    }

    auto ReceiverFiles::Offer(std::uint64_t Size) -> std::uint64_t
    {
        static std::atomic<std::uint64_t> Next{GetTickCount64() * 1000};
        std::scoped_lock Lock(Mutex_);
        if (Clock::now() >= Until_ || Id_) return 0;
        State_ = Result::Waiting;
        Size_ = Size;
        Submitted_ = Offset_ = 0;
        Id_ = ++Next;
        return Id_;
    }

    auto ReceiverFiles::Poll(std::uint64_t Id) -> Result
    {
        std::scoped_lock Lock(Mutex_);
        if (!Id || Id_ != Id || (Clock::now() >= Until_ && State_ != Result::Committed)) return Result::Declined;
        return State_;
    }

    auto ReceiverFiles::Push(std::uint64_t Id, Bytes& Chunk) -> Result
    {
        std::scoped_lock Lock(Mutex_);
        if (!Id || Id_ != Id || State_ != Result::Accepted || Clock::now() >= Until_ ||
            Chunk.empty() || Chunk.size() > 32768 || Chunk.size() > Size_ - Submitted_) return Result::Declined;
        if (Queue_.size() >= 16) return Result::Full;
        Submitted_ += Chunk.size();
        Queue_.push_back(std::move(Chunk));
        return Result::Accepted;
    }

    auto ReceiverFiles::Close(std::uint64_t Id) -> void
    {
        std::scoped_lock Lock(Mutex_);
        if (Id_ != Id) return;
        Id_ = 0;
        State_ = Result::Declined;
        Queue_.clear();
    }

    auto ReceiverFiles::Handle(std::string_view Command) -> std::string
    {
        const auto Split = Command.find(' ');
        if (Split == Command.npos) return "ERR";
        const auto Action = Command.substr(0, Split);
        const auto End = Command.data() + Command.size();
        std::uint64_t Id{}, At{};
        const auto First = std::from_chars(Command.data() + Split + 1, End, Id);
        if (First.ec != std::errc{} || First.ptr == End || *First.ptr != ' ') return "ERR";
        const auto Last = std::from_chars(First.ptr + 1, End, At);
        if (Last.ec != std::errc{} || Last.ptr != End || !Id) return "ERR";
        std::scoped_lock Lock(Mutex_);
        if (Id != Id_ || Clock::now() >= Until_) return "ERR";
        if (Action == "CANCEL" && State_ != Result::Committed)
        {
            State_ = Result::Declined;
            Queue_.clear();
            return "OK";
        }
        if (Action == "ACCEPT" && State_ == Result::Waiting && At == Size_)
        {
            State_ = Result::Accepted;
            return "OK";
        }
        if (State_ != Result::Accepted) return "ERR";
        if (Action == "DONE" && At == Size_ && At == Offset_ && Queue_.empty())
        {
            State_ = Result::Committed;
            return "OK";
        }
        if (Action != "READ" || At != Offset_) return "ERR";
        if (Queue_.empty()) return At == Size_ ? "END" : "WAIT";
        const auto& Part = Queue_.front();
        auto Reply = std::string("D") + std::string(reinterpret_cast<const char*>(Part.data()), Part.size());
        Offset_ += Part.size();
        Queue_.pop_front();
        return Reply;
    }

    auto ReceiverFiles::Receive(const FileProgress& Offer, const std::filesystem::path& Path,
        const Exchange& Call, std::stop_token Stop) -> bool
    {
        if (Offer.Phase != FilePhase::Incoming || !Offer.Id || !Call || !Path.is_absolute()) return false;
        const auto Key = std::to_string(Offer.Id) + " ";
        const auto Temp = Path.parent_path() / (L".paperkite-" + std::to_wstring(Offer.Id) + L".partial");
        HANDLE File = CreateFileW(Temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        bool Owned = File != INVALID_HANDLE_VALUE;
        bool Done = false;
        try
        {
            if (Owned && !Stop.stop_requested() && !std::filesystem::exists(Path) &&
                Call("ACCEPT " + Key + std::to_string(Offer.Total)) == "OK")
            {
                std::uint64_t At = 0;
                auto Until = Clock::now() + 10s;
                while (!Stop.stop_requested() && Clock::now() < Until)
                {
                    const auto Part = Call("READ " + Key + std::to_string(At));
                    if (!Part || Part->empty()) break;
                    if (*Part == "WAIT")
                    {
                        std::this_thread::sleep_for(2ms);
                        continue;
                    }
                    if (*Part == "END" && At == Offer.Total)
                    {
                        CloseHandle(File);
                        File = INVALID_HANDLE_VALUE;
                        if (!Stop.stop_requested() && MoveFileExW(Temp.c_str(), Path.c_str(), MOVEFILE_WRITE_THROUGH))
                        {
                            Owned = false;
                            Done = Call("DONE " + Key + std::to_string(At)) == "OK";
                        }
                        break;
                    }
                    const auto N = Part->size() - 1;
                    if ((*Part)[0] != 'D' || !N || N > 32768 || N > Offer.Total - At) break;
                    DWORD Written = 0;
                    if (!WriteFile(File, Part->data() + 1, static_cast<DWORD>(N), &Written, nullptr) || Written != N) break;
                    At += Written;
                    Until = Clock::now() + 10s;
                }
            }
        }
        catch (...) { Done = false; }
        if (File != INVALID_HANDLE_VALUE) CloseHandle(File);
        if (Owned) DeleteFileW(Temp.c_str());
        if (!Done) (void)Call("CANCEL " + Key + "0");
        return Done;
    }
}
