# mywicked_add_wasm_module(<target> <name> SOURCES <files>...
#                          [INCLUDE_DIRECTORIES <dirs>...] [COMPILE_DEFINITIONS <defs>...]
#                          [LINK_OPTIONS <options>...])
#
# Builds <files> as a WebAssembly canvas module (see mw/canvas_view.hpp) with
# Emscripten, in a nested build that runs as part of the normal one, and compiles
# the result into <target>, a native program that links mywicked::server. The
# server then serves it at /_mw/wasm/<name>.js and /_mw/wasm/<name>.wasm, so
# pages use it with ui.wasm_canvas(key, "<name>", ...). One build, one binary.
#
# Emscripten is found from MW_EMSCRIPTEN_TOOLCHAIN (path to Emscripten.cmake), then
# the EMSDK environment variable, then emcc on PATH. Without it the module is
# skipped with a message: <target> still builds and its canvases stay blank.
# MW_WASM_MODULES=OFF skips every module.
#
# Sets <name>_WASM_BUILT in the caller's scope (TRUE or FALSE), and defines
# MW_WASM_MODULE_<NAME>=1 on <target> when the module is built.

include_guard(GLOBAL)
include(ExternalProject)

option(MW_WASM_MODULES "Build WebAssembly canvas modules (needs Emscripten)" ON)
set(MW_EMSCRIPTEN_TOOLCHAIN "" CACHE FILEPATH "Emscripten's Emscripten.cmake; empty = from EMSDK or emcc on PATH")

set(_MW_WASM_HELPER_DIR "${CMAKE_CURRENT_LIST_DIR}")
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/../src/canvas_view.cpp")
  # mywicked's own source tree
  set(_MW_WASM_RUNTIME "${CMAKE_CURRENT_LIST_DIR}/../src/canvas_view.cpp")
  set(_MW_WASM_INCLUDE "${CMAKE_CURRENT_LIST_DIR}/../include")
else()
  # installed package: see install() in CMakeLists.txt
  set(_MW_WASM_RUNTIME "${CMAKE_CURRENT_LIST_DIR}/wasm_module/canvas_view.cpp")
  set(_MW_WASM_INCLUDE "${CMAKE_CURRENT_LIST_DIR}/wasm_module/include")
endif()
cmake_path(NORMAL_PATH _MW_WASM_RUNTIME)
cmake_path(NORMAL_PATH _MW_WASM_INCLUDE)

function(_mw_find_emscripten_toolchain out)
  set(candidates "${MW_EMSCRIPTEN_TOOLCHAIN}")
  if(DEFINED ENV{EMSDK})
    list(APPEND candidates "$ENV{EMSDK}/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake")
  endif()
  find_program(MW_EMCC emcc)
  if(MW_EMCC)
    get_filename_component(emcc_real "${MW_EMCC}" REALPATH)
    get_filename_component(emcc_dir "${emcc_real}" DIRECTORY)
    list(APPEND candidates "${emcc_dir}/cmake/Modules/Platform/Emscripten.cmake")
  endif()
  foreach(c IN LISTS candidates)
    if(c AND EXISTS "${c}")
      set(${out} "${c}" PARENT_SCOPE)
      return()
    endif()
  endforeach()
  set(${out} "" PARENT_SCOPE)
endfunction()

function(mywicked_add_wasm_module target name)
  cmake_parse_arguments(PARSE_ARGV 2 arg "" "" "SOURCES;INCLUDE_DIRECTORIES;COMPILE_DEFINITIONS;LINK_OPTIONS")
  if(NOT arg_SOURCES)
    message(FATAL_ERROR "mywicked_add_wasm_module(${target} ${name}): SOURCES is required")
  endif()
  if(NOT name MATCHES "^[A-Za-z0-9_-]+$")
    message(FATAL_ERROR "mywicked_add_wasm_module: module name '${name}' may use only letters, digits, - and _")
  endif()
  set(${name}_WASM_BUILT FALSE PARENT_SCOPE)

  if(NOT MW_WASM_MODULES)
    message(STATUS "mywicked: MW_WASM_MODULES is off; skipping WebAssembly module '${name}'")
    return()
  endif()
  if(EMSCRIPTEN)
    message(STATUS "mywicked: this build is already Emscripten; WebAssembly module '${name}' goes with a native server build")
    return()
  endif()
  _mw_find_emscripten_toolchain(toolchain)
  if(NOT toolchain)
    message(STATUS "mywicked: Emscripten not found (set EMSDK or MW_EMSCRIPTEN_TOOLCHAIN); "
                   "skipping WebAssembly module '${name}', its canvases stay blank")
    return()
  endif()

  set(sources "")
  foreach(s IN LISTS arg_SOURCES)
    cmake_path(ABSOLUTE_PATH s BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE OUTPUT_VARIABLE abs)
    list(APPEND sources "${abs}")
  endforeach()
  set(includes "")
  foreach(d IN LISTS arg_INCLUDE_DIRECTORIES)
    cmake_path(ABSOLUTE_PATH d BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE OUTPUT_VARIABLE abs)
    list(APPEND includes "${abs}")
  endforeach()
  # Lists cross into the nested build with | in place of ;
  list(JOIN sources "|" sources_arg)
  list(JOIN includes "|" includes_arg)
  list(JOIN arg_COMPILE_DEFINITIONS "|" defs_arg)
  list(JOIN arg_LINK_OPTIONS "|" link_arg)

  set(bin "${CMAKE_CURRENT_BINARY_DIR}/mw_wasm/${name}")
  set(js "${bin}/${name}.js")
  set(wasm "${bin}/${name}.wasm")
  ExternalProject_Add(mw_wasm_${name}
    SOURCE_DIR "${_MW_WASM_HELPER_DIR}/wasm_module"
    BINARY_DIR "${bin}"
    LIST_SEPARATOR "|"
    CMAKE_ARGS
      "-DCMAKE_TOOLCHAIN_FILE=${toolchain}"
      -DCMAKE_BUILD_TYPE=MinSizeRel
      "-DMW_MODULE_NAME=${name}"
      "-DMW_MODULE_SOURCES=${sources_arg}"
      "-DMW_MODULE_INCLUDE_DIRECTORIES=${includes_arg}"
      "-DMW_MODULE_COMPILE_DEFINITIONS=${defs_arg}"
      "-DMW_MODULE_LINK_OPTIONS=${link_arg}"
      "-DMW_RUNTIME_SOURCE=${_MW_WASM_RUNTIME}"
      "-DMW_INCLUDE_DIR=${_MW_WASM_INCLUDE}"
    INSTALL_COMMAND ""
    BUILD_ALWAYS ON  # the nested build decides what is out of date
    BUILD_BYPRODUCTS "${js}" "${wasm}"
    USES_TERMINAL_BUILD ON)

  set(gen "${CMAKE_CURRENT_BINARY_DIR}/generated/mw_wasm_${name}.cpp")
  add_custom_command(OUTPUT "${gen}"
    COMMAND "${CMAKE_COMMAND}" "-DNAME=${name}" "-DJS=${js}" "-DWASM=${wasm}" "-DOUTPUT=${gen}"
            -P "${_MW_WASM_HELPER_DIR}/embed_wasm.cmake"
    DEPENDS "${js}" "${wasm}" mw_wasm_${name} "${_MW_WASM_HELPER_DIR}/embed_wasm.cmake"
    COMMENT "Embedding WebAssembly module ${name}")
  target_sources(${target} PRIVATE "${gen}")
  add_dependencies(${target} mw_wasm_${name})
  string(TOUPPER "${name}" upper)
  string(MAKE_C_IDENTIFIER "${upper}" upper)
  target_compile_definitions(${target} PRIVATE MW_WASM_MODULE_${upper}=1)
  set(${name}_WASM_BUILT TRUE PARENT_SCOPE)
  message(STATUS "mywicked: WebAssembly module '${name}' builds with ${target}")
endfunction()
