if(NOT COMMAND cppkit_add_example)
  include("${CMAKE_CURRENT_LIST_DIR}/../cmake/CppKitHelpers.cmake")
endif()

cppkit_add_example(thread_pool_example
  SOURCES thread_pool.cpp
  LIBS CppKit::cppkit)

cppkit_add_example(logging_example
  SOURCES log/logging.cpp
  LIBS CppKit::cppkit)

cppkit_add_example(config_example
  SOURCES config/config.cpp
  LIBS CppKit::cppkit)

cppkit_add_example(echo_server
  SOURCES net/echo_server.cpp
  LIBS CppKit::cppkit)

cppkit_add_example(echo_client
  SOURCES net/echo_client.cpp
  LIBS CppKit::cppkit)

cppkit_add_example(timer_example
  SOURCES net/timer.cpp
  LIBS CppKit::cppkit)

cppkit_add_example(coro_echo_server
  SOURCES coro/coro_echo_server.cpp
  LIBS CppKit::cppkit)

cppkit_add_example(coro_echo_client
  SOURCES coro/coro_echo_client.cpp
  LIBS CppKit::cppkit)

cppkit_add_example(http_server_example
  SOURCES http/http_server.cpp
  LIBS CppKit::cppkit)

cppkit_add_example(http_client_example
  SOURCES http/http_client.cpp
  LIBS CppKit::cppkit)

cppkit_add_example(ws_echo_server_example
  SOURCES http/ws_echo_server.cpp
  LIBS CppKit::cppkit)

cppkit_add_example(ws_client_example
  SOURCES http/ws_client.cpp
  LIBS CppKit::cppkit)
