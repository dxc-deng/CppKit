cmake_minimum_required(VERSION 3.21)

project(CppKitPackageConsumer LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(CppKit CONFIG REQUIRED)

add_executable(cppkit_package_consumer main.cpp)
target_link_libraries(cppkit_package_consumer PRIVATE CppKit::cppkit)
