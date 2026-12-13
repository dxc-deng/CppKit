if(NOT COMMAND cppkit_set_warnings)
  include("${CMAKE_CURRENT_LIST_DIR}/../cmake/CppKitHelpers.cmake")
endif()

add_executable(cppkit_benchmarks cppkit_benchmarks.cpp)
target_compile_features(cppkit_benchmarks PRIVATE cxx_std_23)
target_link_libraries(cppkit_benchmarks PRIVATE CppKit::cppkit)
cppkit_set_warnings(cppkit_benchmarks)
