#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>

#include <cwchar>
#else
#include <pthread.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace cppkit::detail {

inline std::uint64_t current_thread_id() noexcept {
#ifdef _WIN32
  return static_cast<std::uint64_t>(::GetCurrentThreadId());
#else
  return static_cast<std::uint64_t>(::syscall(SYS_gettid));
#endif
}

inline long current_process_id() noexcept {
#ifdef _WIN32
  return static_cast<long>(::GetCurrentProcessId());
#else
  return static_cast<long>(::getpid());
#endif
}

inline std::string current_thread_name() {
#ifdef _WIN32
  PWSTR description = nullptr;
  const HRESULT result = ::GetThreadDescription(::GetCurrentThread(), &description);
  if (FAILED(result) || description == nullptr) {
    return {};
  }

  const auto length = static_cast<int>(::wcslen(description));
  std::string name;
  if (length > 0) {
    const int bytes =
        ::WideCharToMultiByte(CP_UTF8, 0, description, length, nullptr, 0, nullptr, nullptr);
    if (bytes > 0) {
      name.resize(static_cast<std::size_t>(bytes));
      (void)::WideCharToMultiByte(CP_UTF8, 0, description, length, name.data(), bytes, nullptr,
                                  nullptr);
    }
  }
  ::LocalFree(description);
  return name;
#else
  char buffer[32] = {};
  if (::pthread_getname_np(::pthread_self(), buffer, sizeof(buffer)) != 0) {
    return {};
  }
  return std::string(buffer);
#endif
}

inline void set_current_thread_name(std::string_view name) noexcept {
#ifdef _WIN32
  if (name.empty()) {
    return;
  }
  const auto length = static_cast<int>(name.size());
  const int wide_length = ::MultiByteToWideChar(CP_UTF8, 0, name.data(), length, nullptr, 0);
  if (wide_length <= 0) {
    return;
  }
  std::wstring wide(static_cast<std::size_t>(wide_length), L'\0');
  (void)::MultiByteToWideChar(CP_UTF8, 0, name.data(), length, wide.data(), wide_length);
  (void)::SetThreadDescription(::GetCurrentThread(), wide.c_str());
#else
  const std::string truncated(name.substr(0, 15));
  (void)::pthread_setname_np(::pthread_self(), truncated.c_str());
#endif
}

}  // namespace cppkit::detail
