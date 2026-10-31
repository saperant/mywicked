cmake_minimum_required(VERSION 3.24)
project(mywicked LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(FetchContent)
set(HTTPLIB_USE_OPENSSL_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_ZLIB_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_BROTLI_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
FetchContent_Declare(httplib
  URL https://github.com/yhirose/cpp-httplib/archive/refs/tags/v0.18.3.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(httplib)
find_package(Threads REQUIRED)

add_library(mywicked src/html.cpp src/ui.cpp src/app.cpp)
target_include_directories(mywicked PUBLIC include)
target_link_libraries(mywicked PRIVATE httplib::httplib PUBLIC Threads::Threads)
target_compile_options(mywicked PRIVATE -Wall -Wextra -Wpedantic)

add_executable(demo examples/demo.cpp)
target_link_libraries(demo PRIVATE mywicked)

enable_testing()
add_executable(mw_tests tests/tests.cpp)
target_link_libraries(mw_tests PRIVATE mywicked)
add_test(NAME mw_tests COMMAND mw_tests)
