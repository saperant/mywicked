# Nested Emscripten build of one WebAssembly canvas module; driven by
# mywicked_add_wasm_module() (cmake/MywickedWasm.cmake), not meant to be used directly.
cmake_minimum_required(VERSION 3.24)
project(mw_wasm_module LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(${MW_MODULE_NAME} ${MW_RUNTIME_SOURCE} ${MW_MODULE_SOURCES})
target_include_directories(${MW_MODULE_NAME} PRIVATE ${MW_INCLUDE_DIR} ${MW_MODULE_INCLUDE_DIRECTORIES})
target_compile_definitions(${MW_MODULE_NAME} PRIVATE ${MW_MODULE_COMPILE_DEFINITIONS})
target_compile_options(${MW_MODULE_NAME} PRIVATE -fwasm-exceptions)
target_link_options(${MW_MODULE_NAME} PRIVATE
  -fwasm-exceptions
  # An ES module the page imports; it finds <name>.wasm next to itself.
  -sMODULARIZE=1 -sEXPORT_ES6=1 -sEXPORT_NAME=createMwCanvasModule -sENVIRONMENT=web
  -sALLOW_MEMORY_GROWTH=1 -sMAX_WEBGL_VERSION=2
  # No eval or new Function, so the default CSP (no 'unsafe-eval') allows it.
  -sDYNAMIC_EXECUTION=0
  "-sEXPORTED_FUNCTIONS=['_mw_canvas_create','_mw_canvas_params','_mw_canvas_frame','_mw_canvas_destroy']"
  "-sEXPORTED_RUNTIME_METHODS=['ccall']"
  ${MW_MODULE_LINK_OPTIONS})
set_target_properties(${MW_MODULE_NAME} PROPERTIES SUFFIX ".js")
