#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace lr::media::detail
{
    /** @brief 离散输入的有界待确认队列。首发的非阻塞写与登记串行，重传使用批次副本。 */
    template <std::size_t PacketSize>
    class InputRetries
    {
    public:
        using Clock = std::chrono::steady_clock;
        using Packet = std::array<std::uint8_t, PacketSize>;
        static constexpr std::size_t Capacity = 64;

        struct Submission
        {
            bool Sent = false;
            bool Wake = false;
        };

        struct Batch
        {
            std::array<Packet, Capacity> Packets;
            std::size_t Count = 0;
            Clock::time_point Next = Clock::time_point::max();
        };

        /** @brief Write 必须是非阻塞发送，不得重入队列。失败时保留原有待确认项。 */
        [[nodiscard]] auto Send(std::uint32_t Seq, const Packet& Bytes, auto&& Write) -> Submission
        {
            std::scoped_lock Guard(Mutex_);
            if (!Write(Bytes))
            {
                return {};
            }
            if (Count_ == Capacity)
            {
                PopFront();
            }
            const auto Deadline = Clock::now() + std::chrono::milliseconds(15);
            Contiguous_ = !Count_ || (Contiguous_ && Seq == At(Count_ - 1).Seq + 1u);
            At(Count_++) = {Seq, Bytes, Deadline, 0};
            const bool Earlier = Deadline < Wake_;
            Wake_ = std::min(Wake_, Deadline);
            return {true, Earlier};
        }

        auto Clear() -> void
        {
            std::scoped_lock Guard(Mutex_);
            Count_ = 0;
            Wake_ = Clock::time_point::max();
        }

        /** @brief 连续序号的队首确认只前移游标，乱序或重复序号仍按原发送顺序删除所有匹配项。 */
        auto Acknowledge(std::uint32_t Seq)
            -> void
        {
            std::scoped_lock Guard(Mutex_);
            if (!Count_) return;
            if (Contiguous_)
            {
                const std::uint32_t Offset = Seq - At(0).Seq;
                if (Offset >= Count_) return;
                if (!Offset)
                {
                    PopFront();
                    return;
                }
            }
            Compact([Seq](const Entry& Item) { return Item.Seq == Seq; });
        }

        auto Collect(Clock::time_point Now, bool Ready, Batch& Due) -> void
        {
            std::scoped_lock Guard(Mutex_);
            Due.Count = 0;
            Wake_ = Clock::time_point::max();
            if (!Ready)
            {
                Count_ = 0;
            }
            Compact([&](Entry& Item)
            {
                if (Now >= Item.Deadline)
                {
                    if (Item.Retries == 12)
                    {
                        return true;
                    }
                    Due.Packets[Due.Count++] = Item.Bytes;
                    Item.Deadline = Now + std::chrono::milliseconds(++Item.Retries <= 4 ? 15 : 25);
                }
                Wake_ = std::min(Wake_, Item.Deadline);
                return false;
            });
            Due.Next = Wake_;
        }

    private:
        struct Entry
        {
            std::uint32_t Seq;
            Packet Bytes;
            Clock::time_point Deadline;
            unsigned Retries;
        };

        [[nodiscard]] auto At(std::size_t I) noexcept
            -> Entry&
        {
            return Pending_[(First_ + I) % Capacity];
        }

        auto PopFront() noexcept
            -> void
        {
            First_ = (First_ + 1) % Capacity;
            --Count_;
        }

        /** @brief 仅在出现空洞后移动后续条目，同时恢复连续序号标记。 */
        auto Compact(auto Remove)
            -> void
        {
            std::size_t Kept = 0;
            Contiguous_ = true;
            for (std::size_t I = 0; I < Count_; ++I)
            {
                auto& Item = At(I);
                if (Remove(Item)) continue;
                if (Kept && At(Kept - 1).Seq + 1u != Item.Seq) Contiguous_ = false;
                if (Kept != I) At(Kept) = Item;
                ++Kept;
            }
            Count_ = Kept;
        }

        std::mutex Mutex_;
        std::array<Entry, Capacity> Pending_;
        std::size_t First_ = 0;
        std::size_t Count_ = 0;
        bool Contiguous_ = true;
        Clock::time_point Wake_ = Clock::time_point::max();
    };
} // namespace lr::media::detail
