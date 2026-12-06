#pragma once

#include <array>
#include <cstddef>
#include <new>
#include <type_traits>
#include <utility>

namespace lowlatency {

// Thread-confined pool of preallocated objects with RAII handles.
template <typename T, std::size_t Capacity>
    requires (Capacity > 0)
class ObjectPool {
public:
    class Handle {
    public:
        Handle() noexcept = default;

        Handle(Handle&& other) noexcept : pool_(other.pool_), index_(other.index_) {
            other.pool_ = nullptr;
            other.index_ = 0;
        }

        Handle& operator=(Handle&& other) noexcept {
            if (this != &other) {
                reset();
                pool_ = other.pool_;
                index_ = other.index_;
                other.pool_ = nullptr;
                other.index_ = 0;
            }
            return *this;
        }

        ~Handle() { reset(); }
        Handle(const Handle&) = delete;
        Handle& operator=(const Handle&) = delete;

        T& operator*() noexcept { return *reinterpret_cast<T*>(pool_->storage_.data() + index_ * sizeof(T)); }
        T* operator->() noexcept { return &(**this); }
        explicit operator bool() const noexcept { return pool_ != nullptr; }

        void reset() noexcept {
            if (pool_ != nullptr) {
                pool_->release(index_);
                pool_ = nullptr;
                index_ = 0;
            }
        }

    private:
        friend class ObjectPool;
        Handle(ObjectPool* pool, std::size_t index) noexcept : pool_(pool), index_(index) {}
        ObjectPool* pool_ = nullptr;
        std::size_t index_ = 0;
    };

    ObjectPool() noexcept {
        for (std::size_t i = 0; i < Capacity; ++i) {
            free_stack_[i] = Capacity - 1 - i;
            occupied_[i] = false;
        }
    }

    ~ObjectPool() = default;
    ObjectPool(const ObjectPool&) = delete;
    ObjectPool& operator=(const ObjectPool&) = delete;

    template <typename... Args>
    Handle acquire(Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>) {
        if (free_count_ == 0) {
            return Handle();
        }
        const std::size_t index = free_stack_[--free_count_];
        T* location = reinterpret_cast<T*>(storage_.data() + index * sizeof(T));
        ::new (static_cast<void*>(location)) T(std::forward<Args>(args)...);
        occupied_[index] = true;
        return Handle(this, index);
    }

    std::size_t available() const noexcept { return free_count_; }
    static constexpr std::size_t capacity = Capacity;

private:
    void release(std::size_t index) noexcept {
        if (!occupied_[index]) {
            return;
        }
        T* location = reinterpret_cast<T*>(storage_.data() + index * sizeof(T));
        location->~T();
        occupied_[index] = false;
        free_stack_[free_count_++] = index;
    }

    alignas(T) std::array<std::byte, sizeof(T) * Capacity> storage_{};
    std::array<std::size_t, Capacity> free_stack_{};
    std::size_t free_count_ = Capacity;
    std::array<bool, Capacity> occupied_{};
};

}  // namespace lowlatency
