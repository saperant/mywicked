cmake_minimum_required(VERSION 3.24)
project(mywicked VERSION 0.1.0 LANGUAGES CXX)

# Packagers (vcpkg, Conan) turn these off; they default to on only for a top-level build.
option(MW_BUILD_EXAMPLES "Build the example programs" ${PROJECT_IS_TOP_LEVEL})
option(MW_BUILD_TESTS "Build the tests" ${PROJECT_IS_TOP_LEVEL})

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(EMSCRIPTEN)
  # Views report errors by throwing; native wasm exceptions keep that cheap.
  add_compile_options(-fwasm-exceptions)
  add_link_options(-fwasm-exceptions)
endif()

# ---- Optimizations (size + speed) ---------------------------------------------
# LTO for optimized build types (Release, MinSizeRel, RelWithDebInfo).
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL ON)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO ON)

# Native: strip release binaries automatically (smaller on disk / flash).
if(NOT EMSCRIPTEN AND CMAKE_BUILD_TYPE MATCHES "Release|MinSizeRel")
  set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} -s")
  set(CMAKE_CXX_FLAGS_MINSIZEREL "${CMAKE_CXX_FLAGS_MINSIZEREL} -s")
  set(CMAKE_EXE_LINKER_FLAGS_RELEASE "${CMAKE_EXE_LINKER_FLAGS_RELEASE} -s")
  set(CMAKE_EXE_LINKER_FLAGS_MINSIZEREL "${CMAKE_EXE_LINKER_FLAGS_MINSIZEREL} -s")
endif()

# Layers 0-2, no I/O: shared by every host.
add_library(mw_core src/html.cpp src/ui.cpp src/page.cpp)
add_library(mywicked::core ALIAS mw_core)
target_include_directories(mw_core PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
target_compile_options(mw_core PRIVATE -Wall -Wextra -Wpedantic)
set_target_properties(mw_core PROPERTIES PUBLIC_HEADER "include/mw/mw.hpp;include/mw/html.hpp;include/mw/ui.hpp;include/mw/page.hpp")

if(EMSCRIPTEN)
  add_library(mw_wasm src/wasm.cpp)
  add_library(mywicked::wasm ALIAS mw_wasm)
  target_link_libraries(mw_wasm PUBLIC mw_core)
  target_link_options(mw_wasm PUBLIC -lembind)
  target_compile_options(mw_wasm PRIVATE -Wall -Wextra)

  add_executable(demo_wasm examples/demo_wasm.cpp)
  target_link_libraries(demo_wasm PRIVATE mw_wasm)
  target_link_options(demo_wasm PRIVATE
    -sMODULARIZE=1 -sEXPORT_ES6=1 -sEXPORT_NAME=createDemo
    -sENVIRONMENT=web -sALLOW_MEMORY_GROWTH=1
    # Size optimizations: strip dead code, minify, optimize WASM
    -sASSERTIONS=0 -sSAFE_HEAP=0
    --closure 0
    -sEXPORTED_FUNCTIONS=['_main']
    -flto)
  set_target_properties(demo_wasm PROPERTIES SUFFIX ".js" RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/web)
  add_custom_command(TARGET demo_wasm POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy
      ${CMAKE_SOURCE_DIR}/web/mw.js ${CMAKE_SOURCE_DIR}/web/index.html ${CMAKE_BINARY_DIR}/web/)
else()
  include(FetchContent)
  set(HTTPLIB_USE_OPENSSL_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
  set(HTTPLIB_USE_ZLIB_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
  set(HTTPLIB_USE_BROTLI_IF_AVAILABLE OFF CACHE BOOL "" FORCE)

  # Prefer a vcpkg/system httplib when available (find_package mode), else fetch.
  find_package(httplib CONFIG QUIET)
  if(NOT httplib_FOUND)
    FetchContent_Declare(httplib
      URL https://github.com/yhirose/cpp-httplib/archive/refs/tags/v0.18.3.tar.gz
      DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(httplib)
  endif()
  find_package(Threads REQUIRED)

  # mywicked_add_wasm_module(): WebAssembly canvas modules compiled into a server.
  include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/MywickedWasm.cmake)

  add_library(mw_server src/app.cpp)
  add_library(mywicked::server ALIAS mw_server)

  # htmx is compiled into the server library so pages work out of the box, offline too.
  option(MW_EMBED_HTMX "Compile the vendored htmx into mw_server and serve it at /_mw/htmx.min.js" ON)
  if(MW_EMBED_HTMX)
    set(MW_HTMX_JS ${CMAKE_CURRENT_SOURCE_DIR}/third_party/htmx/htmx-2.0.4.min.js)
    set(MW_HTMX_CPP ${CMAKE_CURRENT_BINARY_DIR}/generated/htmx_bundle.cpp)
    add_custom_command(OUTPUT ${MW_HTMX_CPP}
      COMMAND ${CMAKE_COMMAND} -DINPUT=${MW_HTMX_JS} -DOUTPUT=${MW_HTMX_CPP} -DSYMBOL=embedded_htmx
              -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_file.cmake
      DEPENDS ${MW_HTMX_JS} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_file.cmake
      COMMENT "Embedding htmx 2.0.4")
    target_sources(mw_server PRIVATE ${MW_HTMX_CPP})
    target_compile_definitions(mw_server PRIVATE MW_EMBED_HTMX=1)
  endif()
  target_link_libraries(mw_server PUBLIC mw_core Threads::Threads PRIVATE httplib::httplib)
  target_compile_options(mw_server PRIVATE -Wall -Wextra -Wpedantic)
  set_target_properties(mw_server PROPERTIES PUBLIC_HEADER "include/mw/app.hpp")

  if(MW_BUILD_EXAMPLES)
    add_executable(demo examples/demo_server.cpp)
    target_link_libraries(demo PRIVATE mw_server)

    # Reference embedded app: toaster web UI.
    add_executable(toaster examples/toaster.cpp)
    target_link_libraries(toaster PRIVATE mw_server)

    # Embedding in an existing main loop: Application::start() + invalidate().
    add_executable(embed examples/embed.cpp)
    target_link_libraries(embed PRIVATE mw_server)

    # A server page with a WebAssembly 3D canvas, both built here and shipped as one
    # binary. Without Emscripten the module is skipped and the canvas stays blank.
    add_executable(scene3d examples/scene3d.cpp)
    target_link_libraries(scene3d PRIVATE mw_server)
    mywicked_add_wasm_module(scene3d scene3d SOURCES examples/scene3d_view.cpp)
  endif()
endif()

# Core tests; under Emscripten they run in node via CMAKE_CROSSCOMPILING_EMULATOR.
# Examples and tests only when mywicked is built on its own, not when embedded.
if(MW_BUILD_TESTS)
  enable_testing()
  add_executable(mw_tests tests/tests.cpp)
  target_link_libraries(mw_tests PRIVATE mw_core)
  add_test(NAME mw_tests COMMAND mw_tests)

  # The WebAssembly canvas view runtime (Emscripten only; runs in node).
  if(EMSCRIPTEN)
    add_executable(mw_canvas_view_tests tests/canvas_view_tests.cpp src/canvas_view.cpp)
    target_include_directories(mw_canvas_view_tests PRIVATE include)
    add_test(NAME mw_canvas_view_tests COMMAND mw_canvas_view_tests)
  endif()

  # HTTP-level tests: a real server on a free port (native only).
  if(TARGET mw_server)
    add_executable(mw_server_tests tests/server_tests.cpp)
    target_link_libraries(mw_server_tests PRIVATE mw_server httplib::httplib)
    add_test(NAME mw_server_tests COMMAND mw_server_tests)
    set_tests_properties(mw_server_tests PROPERTIES TIMEOUT 60)
    if(MW_EMBED_HTMX)
      target_compile_definitions(mw_server_tests PRIVATE MW_EMBED_HTMX=1)
    endif()
  endif()

  # Browser-level tests for web/mw.js (needs Node.js).
  find_program(NODE_EXECUTABLE node)
  if(NODE_EXECUTABLE)
    add_test(NAME mw_js_tests
      COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/mw_js_test.mjs)
  endif()
endif()

# ---- Install / package (find_package(mywicked)) --------------------------------

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(MYWICKED_INSTALL_TARGETS mw_core)
if(NOT EMSCRIPTEN AND TARGET mw_server)
  list(APPEND MYWICKED_INSTALL_TARGETS mw_server)
endif()
if(EMSCRIPTEN AND TARGET mw_wasm)
  list(APPEND MYWICKED_INSTALL_TARGETS mw_wasm)
endif()

install(TARGETS ${MYWICKED_INSTALL_TARGETS}
  EXPORT mywickedTargets
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  PUBLIC_HEADER DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/mw)

install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

install(EXPORT mywickedTargets
  NAMESPACE mywicked::
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/mywicked)

configure_package_config_file(
  cmake/mywickedConfig.cmake.in
  ${CMAKE_CURRENT_BINARY_DIR}/mywickedConfig.cmake
  INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/mywicked)

write_basic_package_version_file(
  ${CMAKE_CURRENT_BINARY_DIR}/mywickedConfigVersion.cmake
  VERSION ${PROJECT_VERSION}
  COMPATIBILITY SameMajorVersion)

# mywicked_add_wasm_module() for packages: the helper, the nested project and its runtime.
install(FILES cmake/MywickedWasm.cmake cmake/embed_wasm.cmake
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/mywicked)
install(FILES cmake/wasm_module/CMakeLists.txt src/canvas_view.cpp
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/mywicked/wasm_module)
install(FILES include/mw/canvas_view.hpp
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/mywicked/wasm_module/include/mw)

install(FILES
  ${CMAKE_CURRENT_BINARY_DIR}/mywickedConfig.cmake
  ${CMAKE_CURRENT_BINARY_DIR}/mywickedConfigVersion.cmake
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/mywicked)
