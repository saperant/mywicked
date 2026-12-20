# Consumes an installed mywicked package, the way a user's project would.
# Used by `conan create` and by the vcpkg check in CI.
cmake_minimum_required(VERSION 3.24)
project(mywicked_test_package CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(mywicked CONFIG REQUIRED)
add_executable(test_package main.cpp)
target_link_libraries(test_package PRIVATE mywicked::server)
