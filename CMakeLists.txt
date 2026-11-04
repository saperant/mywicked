cmake_minimum_required(VERSION 3.24)
project(mywicked LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(EMSCRIPTEN)
  # Views report errors by throwing; native wasm exceptions keep that cheap.
  add_compile_options(-fwasm-exceptions)
  add_link_options(-fwasm-exceptions)
endif()

# Layers 0-2, no I/O: shared by every host.
add_library(mw_core src/html.cpp src/ui.cpp src/page.cpp)
target_include_directories(mw_core PUBLIC include)
target_compile_options(mw_core PRIVATE -Wall -Wextra -Wpedantic)

if(EMSCRIPTEN)
  add_library(mw_wasm src/wasm.cpp)
  target_link_libraries(mw_wasm PUBLIC mw_core)
  target_link_options(mw_wasm PUBLIC -lembind)
  target_compile_options(mw_wasm PRIVATE -Wall -Wextra)

  add_executable(demo_wasm examples/demo_wasm.cpp)
  target_link_libraries(demo_wasm PRIVATE mw_wasm)
  target_link_options(demo_wasm PRIVATE
    -sMODULARIZE=1 -sEXPORT_ES6=1 -sEXPORT_NAME=createDemo
    -sENVIRONMENT=web -sALLOW_MEMORY_GROWTH=1)
  set_target_properties(demo_wasm PROPERTIES SUFFIX ".js" RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/web)
  add_custom_command(TARGET demo_wasm POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy
      ${CMAKE_SOURCE_DIR}/web/mw.js ${CMAKE_SOURCE_DIR}/web/index.html ${CMAKE_BINARY_DIR}/web/)
else()
  include(FetchContent)
  set(HTTPLIB_USE_OPENSSL_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
  set(HTTPLIB_USE_ZLIB_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
  set(HTTPLIB_USE_BROTLI_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(httplib
    URL https://github.com/yhirose/cpp-httplib/archive/refs/tags/v0.18.3.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  FetchContent_MakeAvailable(httplib)
  find_package(Threads REQUIRED)

  add_library(mw_server src/app.cpp)
  target_link_libraries(mw_server PUBLIC mw_core Threads::Threads PRIVATE httplib::httplib)
  target_compile_options(mw_server PRIVATE -Wall -Wextra -Wpedantic)

  if(PROJECT_IS_TOP_LEVEL)
    add_executable(demo examples/demo_server.cpp)
    target_link_libraries(demo PRIVATE mw_server)
  endif()
endif()

# Core tests; under Emscripten they run in node via CMAKE_CROSSCOMPILING_EMULATOR.
# Examples and tests only when mywicked is built on its own, not when embedded.
if(PROJECT_IS_TOP_LEVEL)
  enable_testing()
  add_executable(mw_tests tests/tests.cpp)
  target_link_libraries(mw_tests PRIVATE mw_core)
  add_test(NAME mw_tests COMMAND mw_tests)
endif()
