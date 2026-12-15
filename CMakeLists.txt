cmake_minimum_required(VERSION 3.21)

project(CppKit VERSION 0.9.0 LANGUAGES CXX DESCRIPTION "C++ Development Kit")

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT WIN32)
  message(FATAL_ERROR "CppKit supports Linux and Windows only.")
endif()

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(cmake/CppKitHelpers.cmake)

find_package(Threads REQUIRED)

option(CPPKIT_BUILD_TESTS "Build CppKit tests" ${PROJECT_IS_TOP_LEVEL})
option(CPPKIT_BUILD_EXAMPLES "Build CppKit examples" ${PROJECT_IS_TOP_LEVEL})
option(CPPKIT_BUILD_BENCHMARKS "Build CppKit benchmarks" OFF)
option(CPPKIT_BUILD_FUZZERS "Build libFuzzer targets (Clang only)" OFF)
option(CPPKIT_COVERAGE "Instrument for gcov/gcovr coverage" OFF)
set(CPPKIT_SANITIZE "" CACHE STRING "Comma-separated sanitizers, e.g. address,undefined")
option(CPPKIT_WITH_TLS "Enable optional TLS support" OFF)
set(CPPKIT_TLS_BACKEND "auto" CACHE STRING "TLS backend: auto or openssl")

# Net poller backend. epoll is the default on Linux; select is the portable
# backend and can be selected to validate the platform abstraction.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(_cppkit_default_poller "epoll")
else()
  set(_cppkit_default_poller "select")
endif()
set(CPPKIT_NET_POLLER "${_cppkit_default_poller}" CACHE STRING
  "Net poller backend: epoll or select")
if(NOT CPPKIT_NET_POLLER STREQUAL "epoll" AND NOT CPPKIT_NET_POLLER STREQUAL "select")
  message(FATAL_ERROR "CPPKIT_NET_POLLER must be 'epoll' or 'select'")
endif()
if(WIN32 AND CPPKIT_NET_POLLER STREQUAL "epoll")
  message(FATAL_ERROR "The epoll poller is only available on Linux")
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(CPPKIT_SANITIZE)
  if(MSVC)
    if(NOT CPPKIT_SANITIZE STREQUAL "address")
      message(FATAL_ERROR "MSVC only supports CPPKIT_SANITIZE=address")
    endif()
    # cl links the ASan runtime; link.exe does not accept /fsanitize.
    add_compile_options(/fsanitize=address)
  else()
    string(REPLACE "," ";" CPPKIT_SANITIZERS "${CPPKIT_SANITIZE}")
    string(REPLACE ";" "," CPPKIT_SANITIZE_FLAGS "${CPPKIT_SANITIZERS}")
    add_compile_options(-fsanitize=${CPPKIT_SANITIZE_FLAGS} -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=${CPPKIT_SANITIZE_FLAGS})
  endif()
endif()

if(CPPKIT_COVERAGE)
  if(MSVC)
    message(FATAL_ERROR "CPPKIT_COVERAGE requires GCC or Clang")
  endif()
  if(CPPKIT_BUILD_FUZZERS)
    message(FATAL_ERROR "CPPKIT_COVERAGE and CPPKIT_BUILD_FUZZERS are mutually exclusive")
  endif()
  add_compile_options(--coverage -O0 -g)
  add_link_options(--coverage)
endif()

if(CPPKIT_BUILD_FUZZERS)
  if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "CPPKIT_BUILD_FUZZERS requires Clang")
  endif()
  # Instrument the library and targets for coverage-guided fuzzing. The fuzz
  # executables add -fsanitize=fuzzer at link time.
  add_compile_options(-fsanitize=fuzzer-no-link,address,undefined
                      -fno-omit-frame-pointer -g)
  add_link_options(-fsanitize=address,undefined)
endif()

if(MSVC)
  add_compile_options(/utf-8)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
endif()

set(CPPKIT_GENERATED_INCLUDE_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${CPPKIT_GENERATED_INCLUDE_DIR}/cppkit")
configure_file(
  cmake/CppKitVersion.h.in
  "${CPPKIT_GENERATED_INCLUDE_DIR}/cppkit/Version.h"
  @ONLY)

# One library. Public headers are grouped by component under include/cppkit/.
set(CPPKIT_SOURCES
  src/Error.cpp
  src/ThreadPool.cpp

  src/config/Config.cpp
  src/config/ConfigStore.cpp

  src/log/AsyncSink.cpp
  src/log/CallbackSink.cpp
  src/log/ConsoleSink.cpp
  src/log/FileSink.cpp
  src/log/Formatter.cpp
  src/log/LogConfig.cpp
  src/log/LogLevel.cpp
  src/log/LogRegistry.cpp
  src/log/Logger.cpp
  src/log/RotatingFileSink.cpp
  src/log/Sink.cpp

  src/coro/Cancel.cpp
  src/coro/FrameAllocator.cpp
  src/coro/Task.cpp
  src/coro/ThreadPoolRuntime.cpp

  src/http/HttpClient.cpp
  src/http/HttpParser.cpp
  src/http/HttpResponseStream.cpp
  src/http/HttpSerializer.cpp
  src/http/HttpHealth.cpp
  src/http/HttpQuery.cpp
  src/http/HttpServer.cpp
  src/http/HttpTypes.cpp
  src/http/Multipart.cpp
  src/http/WebSocketClient.cpp
  src/http/WebSocketFrame.cpp
  src/http/WebSocketHandshake.cpp
  src/http/WebSocketServer.cpp

  src/net/Acceptor.cpp
  src/net/Buffer.cpp
  src/net/Channel.cpp
  src/net/Connector.cpp
  src/net/CoroClient.cpp
  src/net/CoroConnection.cpp
  src/net/CoroServer.cpp
  src/net/EventLoop.cpp
  src/net/EventLoopThread.cpp
  src/net/EventLoopThreadPool.cpp
  src/net/InetAddress.cpp
  src/net/Poller.cpp
  src/net/SelectPoller.cpp
  src/net/Socket.cpp
  src/net/Prometheus.cpp
  src/net/SocketsOps.cpp
  src/net/TcpClient.cpp
  src/net/TcpConnection.cpp
  src/net/TcpServer.cpp
  src/net/Stream.cpp
  src/net/TimerId.cpp
  src/net/TimerQueue.cpp
  src/net/UdpSocket.cpp
  src/net/UnixAddress.cpp
  src/net/UnixSocket.cpp
)

# epoll is Linux-only; the portable select backend covers Windows.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  list(APPEND CPPKIT_SOURCES src/net/EPollPoller.cpp)
endif()

add_library(cppkit ${CPPKIT_SOURCES})
add_library(CppKit::cppkit ALIAS cppkit)

if(CPPKIT_NET_POLLER STREQUAL "select")
  target_compile_definitions(cppkit PUBLIC CPPKIT_NET_POLLER_SELECT=1)
endif()

target_compile_features(cppkit PUBLIC cxx_std_23)
target_include_directories(cppkit PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<BUILD_INTERFACE:${CPPKIT_GENERATED_INCLUDE_DIR}>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(cppkit PUBLIC Threads::Threads)
if(WIN32)
  target_link_libraries(cppkit PUBLIC ws2_32)
  target_compile_definitions(cppkit PUBLIC
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _WIN32_WINNT=0x0A00)
endif()
set_target_properties(cppkit PROPERTIES
  POSITION_INDEPENDENT_CODE ON
  EXPORT_NAME cppkit)
if(WIN32)
  set_target_properties(cppkit PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
endif()
if(BUILD_SHARED_LIBS)
  set_target_properties(cppkit PROPERTIES
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR})
endif()
cppkit_set_warnings(cppkit)

install(TARGETS cppkit
  EXPORT CppKitTargets
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

if(CPPKIT_WITH_TLS)
  if(CPPKIT_TLS_BACKEND STREQUAL "schannel")
    message(FATAL_ERROR "The Schannel backend is not implemented yet; use CPPKIT_TLS_BACKEND=openssl")
  endif()
  if(NOT CPPKIT_TLS_BACKEND STREQUAL "auto" AND NOT CPPKIT_TLS_BACKEND STREQUAL "openssl")
    message(FATAL_ERROR "CPPKIT_TLS_BACKEND must be 'auto' or 'openssl'")
  endif()
  find_package(OpenSSL REQUIRED)
  add_library(cppkit_tls src/tls/Tls.cpp src/tls/Http.cpp src/tls/ServerFilter.cpp)
  add_library(CppKit::tls ALIAS cppkit_tls)
  target_compile_features(cppkit_tls PUBLIC cxx_std_23)
  target_link_libraries(cppkit_tls PUBLIC CppKit::cppkit OpenSSL::SSL OpenSSL::Crypto)
  cppkit_set_warnings(cppkit_tls)
  set_target_properties(cppkit_tls PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    EXPORT_NAME tls)
  if(BUILD_SHARED_LIBS)
    set_target_properties(cppkit_tls PROPERTIES
      VERSION ${PROJECT_VERSION}
      SOVERSION ${PROJECT_VERSION_MAJOR})
  endif()
  install(TARGETS cppkit_tls
    EXPORT CppKitTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES
  "${CPPKIT_GENERATED_INCLUDE_DIR}/cppkit/Version.h"
  DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/cppkit)
install(FILES README.md README.zh-CN.md LICENSE TODO.md
  docs/error-model.md docs/testing.md docs/containers.md docs/config.md
  docs/net-application.md
  DESTINATION ${CMAKE_INSTALL_DOCDIR})

install(EXPORT CppKitTargets
  FILE CppKitTargets.cmake
  NAMESPACE CppKit::
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/CppKit)

configure_package_config_file(
  cmake/CppKitConfig.cmake.in
  ${CMAKE_CURRENT_BINARY_DIR}/CppKitConfig.cmake
  INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/CppKit)
write_basic_package_version_file(
  ${CMAKE_CURRENT_BINARY_DIR}/CppKitConfigVersion.cmake
  VERSION ${PROJECT_VERSION}
  COMPATIBILITY SameMajorVersion)
install(FILES
  ${CMAKE_CURRENT_BINARY_DIR}/CppKitConfig.cmake
  ${CMAKE_CURRENT_BINARY_DIR}/CppKitConfigVersion.cmake
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/CppKit)

if(CPPKIT_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

if(CPPKIT_BUILD_EXAMPLES)
  add_subdirectory(examples)
endif()

if(CPPKIT_BUILD_BENCHMARKS)
  add_subdirectory(benchmarks)
endif()

if(CPPKIT_BUILD_FUZZERS)
  add_subdirectory(fuzz)
endif()
