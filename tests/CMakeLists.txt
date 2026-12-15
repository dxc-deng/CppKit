if(NOT COMMAND cppkit_add_test)
  include("${CMAKE_CURRENT_LIST_DIR}/../cmake/CppKitHelpers.cmake")
endif()

cppkit_add_test(cppkit_core_tests
  SOURCES test_error.cpp
  LIBS CppKit::cppkit)

cppkit_add_test(cppkit_config_tests
  SOURCES
    config/test_config.cpp
    config/test_config_store.cpp
  LIBS CppKit::cppkit)

cppkit_add_test(cppkit_container_tests
  SOURCES
    container/test_small_vector.cpp
    container/test_ring_buffer.cpp
    container/test_intrusive_list.cpp
    container/test_slot_map.cpp
    container/test_small_flat_map.cpp
    container/test_spsc_queue.cpp
    container/test_mpmc_queue.cpp
    container/test_lru_cache.cpp
    container/test_segmented_vector.cpp
    container/test_dynamic_bitset.cpp
  LIBS CppKit::cppkit)

cppkit_add_test(cppkit_thread_pool_tests
  SOURCES test_thread_pool.cpp
  LIBS CppKit::cppkit)

cppkit_add_test(cppkit_log_tests
  SOURCES
    log/test_logger.cpp
    log/test_formatter.cpp
    log/test_sinks.cpp
    log/test_async_sink.cpp
    log/test_log_error.cpp
  LIBS CppKit::cppkit)

cppkit_add_test(cppkit_coro_tests
  SOURCES
    coro/test_coro_core.cpp
    coro/test_coro_cancel.cpp
    coro/test_coro_cancel_stress.cpp
    coro/test_coro_primitives.cpp
    coro/test_coro_combinators.cpp
    coro/test_coro_generator.cpp
    coro/test_coro_async_generator.cpp
    coro/test_coro_select.cpp
    coro/test_coro_strand.cpp
    coro/test_coro_error.cpp
  LIBS CppKit::cppkit)

cppkit_add_test(cppkit_net_tests
  SOURCES
    net/test_buffer.cpp
    net/test_connection_churn.cpp
    net/test_error_model.cpp
    net/test_coro.cpp
    net/test_coro_cancel.cpp
    net/test_event_loop.cpp
    net/test_inet_address.cpp
    net/test_reconnect.cpp
    net/test_server_lifecycle.cpp
    net/test_server_metrics.cpp
    net/test_server_ops.cpp
    net/test_tcp_echo.cpp
    net/test_timeouts.cpp
    net/test_stream.cpp
    net/test_udp.cpp
    net/test_unix_socket.cpp
  LIBS CppKit::cppkit)

if(CPPKIT_WITH_TLS)
  cppkit_add_test(cppkit_tls_tests
    SOURCES tls/test_tls.cpp
    LIBS CppKit::tls)
  target_compile_definitions(cppkit_tls_tests PRIVATE
    CPPKIT_TLS_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tls")
endif()

cppkit_add_test(cppkit_http_tests
  SOURCES
    http/test_error_model.cpp
    http/test_http_app.cpp
    http/test_http_client.cpp
    http/test_http_headers.cpp
    http/test_http_parser.cpp
    http/test_http_serializer.cpp
    http/test_http_server.cpp
    http/test_websocket.cpp
  LIBS CppKit::cppkit)
