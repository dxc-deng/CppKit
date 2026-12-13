#pragma once

#include <cstddef>

namespace cppkit::coro {

// Optional process-wide allocator for coroutine frames. Set it before creating
// coroutines; allocations may happen on any thread. The allocate function must
// return storage suitably aligned for the coroutine frame.
struct FrameAllocator {
  void* (*allocate)(std::size_t) = nullptr;
  void (*deallocate)(void*, std::size_t) = nullptr;
};

void set_frame_allocator(FrameAllocator allocator);
FrameAllocator get_frame_allocator();

namespace detail {

void* allocate_frame(std::size_t size);
void deallocate_frame(void* pointer, std::size_t size) noexcept;

}  // namespace detail
}  // namespace cppkit::coro
