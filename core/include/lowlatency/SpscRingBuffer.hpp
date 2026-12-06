#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <optional>
#include <utility>

namespace lowlatency {

// Single producer, single consumer lock-free ring buffer.
template <typename T, std::size_t Capacity>
    requires (Capacity > 0 && (Capacity & (Capacity - 1)) == 0)
class SpscRingBuffer {
public:
    using value_type = T;
    static constexpr std::size_t capacity = Capacity;

    SpscRingBuffer() noexcept = default;
    ~SpscRingBuffer() = default;
    SpscRingBuffer(const SpscRingBuffer&) = delete;
    SpscRingBuffer& operator=(const SpscRingBuffer&) = delete;
    SpscRingBuffer(SpscRingBuffer&&) = delete;
    SpscRingBuffer& operator=(SpscRingBuffer&&) = delete;

    bool try_push(T&& value) noexcept {
        const std::size_t write = write_pos_.load(std::memory_order_relaxed);
        const std::size_t read = read_pos_.load(std::memory_order_acquire);
        if (write - read >= Capacity) {
            return false;
        }
        slots_[write & (Capacity - 1)].emplace(std::move(value));
        write_pos_.store(write + 1, std::memory_order_release);
        return true;
    }

    bool try_push(const T& value) noexcept {
        const std::size_t write = write_pos_.load(std::memory_order_relaxed);
        const std::size_t read = read_pos_.load(std::memory_order_acquire);
        if (write - read >= Capacity) {
            return false;
        }
        slots_[write & (Capacity - 1)].emplace(value);
        write_pos_.store(write + 1, std::memory_order_release);
        return true;
    }

    bool try_pop(T& out) noexcept {
        const std::size_t read = read_pos_.load(std::memory_order_relaxed);
        const std::size_t write = write_pos_.load(std::memory_order_acquire);
        if (read == write) {
            return false;
        }
        auto& slot = slots_[read & (Capacity - 1)];
        out = std::move(*slot);
        slot.reset();
        read_pos_.store(read + 1, std::memory_order_release);
        return true;
    }

    std::size_t size() const noexcept {
        const std::size_t write = write_pos_.load(std::memory_order_acquire);
        const std::size_t read = read_pos_.load(std::memory_order_acquire);
        return write >= read ? write - read : 0;
    }

    bool empty() const noexcept { return size() == 0; }
    bool full() const noexcept { return size() >= Capacity; }

private:
    alignas(64) std::atomic<std::size_t> write_pos_{0};
    alignas(64) std::atomic<std::size_t> read_pos_{0};
    alignas(64) std::array<std::optional<T>, Capacity> slots_{};
};

}  // namespace lowlatency
