#include <cppkit/coro/FrameAllocator.h>

#include <mutex>
#include <new>

namespace cppkit::coro {
namespace {

std::mutex g_mutex;
FrameAllocator g_allocator{};

}  // namespace

void set_frame_allocator(FrameAllocator allocator) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_allocator = allocator;
}

FrameAllocator get_frame_allocator() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_allocator;
}

namespace detail {

void* allocate_frame(std::size_t size) {
  FrameAllocator allocator;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    allocator = g_allocator;
  }
  if (allocator.allocate != nullptr) {
    return allocator.allocate(size);
  }
  return ::operator new(size);
}

void deallocate_frame(void* pointer, std::size_t size) noexcept {
  if (pointer == nullptr) {
    return;
  }
  FrameAllocator allocator;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    allocator = g_allocator;
  }
  if (allocator.deallocate != nullptr) {
    allocator.deallocate(pointer, size);
    return;
  }
  ::operator delete(pointer);
}

}  // namespace detail
}  // namespace cppkit::coro
